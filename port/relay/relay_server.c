/*
 * The relay server, which carries online games' messages between players
 * who can't reach each other straight, as behind their routers. It keeps
 * rooms: a host's game makes one, and gets its code, and the other players'
 * games join it by the code. It passes each guest's messages to the host,
 * and the host's to the guest they're for, without reading them, as
 * relay_protocol.h describes. It keeps nothing on disk, and logs no
 * addresses.
 *
 *     mariogolf64-relay [--port N] [--max-rooms N]
 *
 * It runs until it's interrupted or terminated.
 */

#include <enet/enet.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "relay_protocol.h"

#define DEFAULT_ROOM_MAX 256
#define ROOM_MAX_LIMIT 4096
// Each room's host and guests, at most
#define PEERS_PER_ROOM (1 + RELAY_GUEST_MAX)
#define CHANNEL_COUNT 1
// How long a game may be connected without making or joining a room
#define IDLE_TIMEOUT_MS 15000
#define SERVICE_WAIT_MS 100
#define CLOSE_TIMEOUT_MS 1000

typedef struct Room {
    bool isOpen;
    char code[RELAY_CODE_LENGTH + 1];
    ENetPeer *host;
    ENetPeer *guests[RELAY_GUEST_MAX + 1]; // By place, from 1
} Room;

typedef struct PeerState {
    int room; // -1 for none
    int place; // 0 for the host, or the guest's place
    enet_uint32 connectedAt;
} PeerState;

static volatile sig_atomic_t f_ShouldStop;
static ENetHost *f_Host;
static Room *f_Rooms;
static int f_RoomMax;
static int f_OpenRooms;
static PeerState *f_PeerStates;
static FILE *f_Random;

static void Log(const char *format, ...) {
    char when[32];
    time_t now = time(NULL);
    va_list arguments;

    strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", gmtime(&now));
    printf("%s ", when);
    va_start(arguments, format);
    vprintf(format, arguments);
    va_end(arguments);
    putchar('\n');
    fflush(stdout);
}

static void Stop(int signal) {
    (void)signal;
    f_ShouldStop = 1;
}

static PeerState *StateOf(const ENetPeer *peer) {
    return &f_PeerStates[peer - f_Host->peers];
}

static void Send(ENetPeer *peer, const RelayMessage *message) {
    uint8_t bytes[RELAY_MESSAGE_SIZE_MAX];
    const size_t size = EncodeRelayMessage(message, bytes);
    ENetPacket *packet;

    if (size == 0) {
        return;
    }

    packet = enet_packet_create(bytes, size, ENET_PACKET_FLAG_RELIABLE);
    if (packet != NULL && enet_peer_send(peer, 0, packet) != 0) {
        enet_packet_destroy(packet);
    }
}

static void Refuse(ENetPeer *peer, RelayRefusal reason) {
    RelayMessage message = {.type = RELAY_MESSAGE_REFUSED};

    message.as.refused.reason = (uint8_t)reason;
    Send(peer, &message);
    enet_peer_disconnect_later(peer, 0);
}

// A random number below a limit. Codes come from the system's randomness,
// so that nobody can tell the next room's from the last.
static unsigned RandomBelow(unsigned limit) {
    unsigned value = 0;

    if (f_Random == NULL || fread(&value, sizeof(value), 1, f_Random) != 1) {
        value = (unsigned)rand();
    }

    return value % limit;
}

static int FindRoom(const char *code) {
    int i;

    for (i = 0; i < f_RoomMax; i++) {
        if (f_Rooms[i].isOpen && strcmp(f_Rooms[i].code, code) == 0) {
            return i;
        }
    }

    return -1;
}

static void MakeCode(char *code) {
    const unsigned letterCount = (unsigned)strlen(RELAY_CODE_LETTERS);

    do {
        int i;

        for (i = 0; i < RELAY_CODE_LENGTH; i++) {
            code[i] = RELAY_CODE_LETTERS[RandomBelow(letterCount)];
        }

        code[RELAY_CODE_LENGTH] = '\0';
    } while (FindRoom(code) >= 0);
}

static void OpenRoom(ENetPeer *peer, const RelayMessage *message) {
    RelayMessage created = {.type = RELAY_MESSAGE_CREATED};
    PeerState *state = StateOf(peer);
    int i;

    if (message->as.create.magic != RELAY_MAGIC) {
        Refuse(peer, RELAY_REFUSAL_MALFORMED);
        return;
    }

    if (message->as.create.version != RELAY_PROTOCOL_VERSION) {
        Refuse(peer, RELAY_REFUSAL_VERSION);
        return;
    }

    for (i = 0; i < f_RoomMax && f_Rooms[i].isOpen; i++) {
    }

    if (i == f_RoomMax) {
        Log("Refused a room: all %d are open", f_RoomMax);
        Refuse(peer, RELAY_REFUSAL_SERVER_FULL);
        return;
    }

    // The code is made before the room opens, so as not to be taken for
    // one already open
    memset(&f_Rooms[i], 0, sizeof(f_Rooms[i]));
    MakeCode(f_Rooms[i].code);
    f_Rooms[i].isOpen = true;
    f_Rooms[i].host = peer;
    state->room = i;
    state->place = 0;
    f_OpenRooms++;
    memcpy(created.as.created.code, f_Rooms[i].code, sizeof(created.as.created.code));
    Send(peer, &created);
    Log("Opened room %s (%d open)", f_Rooms[i].code, f_OpenRooms);
}

static void JoinRoom(ENetPeer *peer, const RelayMessage *message) {
    RelayMessage reply = {.type = RELAY_MESSAGE_JOINED};
    PeerState *state = StateOf(peer);
    Room *room;
    int roomIndex;
    int place;

    if (message->as.join.magic != RELAY_MAGIC) {
        Refuse(peer, RELAY_REFUSAL_MALFORMED);
        return;
    }

    if (message->as.join.version != RELAY_PROTOCOL_VERSION) {
        Refuse(peer, RELAY_REFUSAL_VERSION);
        return;
    }

    roomIndex = FindRoom(message->as.join.code);
    if (roomIndex < 0) {
        Refuse(peer, RELAY_REFUSAL_NO_ROOM);
        return;
    }

    room = &f_Rooms[roomIndex];
    for (place = 1; place <= RELAY_GUEST_MAX && room->guests[place] != NULL; place++) {
    }

    if (place > RELAY_GUEST_MAX) {
        Refuse(peer, RELAY_REFUSAL_ROOM_FULL);
        return;
    }

    room->guests[place] = peer;
    state->room = roomIndex;
    state->place = place;
    Send(peer, &reply);

    reply.type = RELAY_MESSAGE_GUEST_JOINED;
    reply.as.guest.place = (uint8_t)place;
    Send(room->host, &reply);
}

// Lets every guest go, and frees the room
static void CloseRoom(int roomIndex) {
    Room *room = &f_Rooms[roomIndex];
    int place;

    for (place = 1; place <= RELAY_GUEST_MAX; place++) {
        if (room->guests[place] != NULL) {
            StateOf(room->guests[place])->room = -1;
            enet_peer_disconnect_later(room->guests[place], RELAY_GOODBYE_ROOM_CLOSED);
        }
    }

    room->isOpen = false;
    f_OpenRooms--;
    Log("Closed room %s (%d open)", room->code, f_OpenRooms);
}

// Passes a guest's DATA to the host, or the host's to a guest, marking it
// with the guest's place, or 0 for the guest. Gives whether the packet
// went, and is no longer this one's to destroy.
static bool Forward(ENetPeer *from, ENetPacket *packet, const RelayMessage *message) {
    const PeerState *state = StateOf(from);
    Room *room = &f_Rooms[state->room];
    ENetPeer *to;

    if (state->place == 0) {
        const int place = message->as.data.place;

        if (place < 1 || place > RELAY_GUEST_MAX || room->guests[place] == NULL) {
            return false;
        }

        to = room->guests[place];
        packet->data[1] = 0;
    }
    else {
        to = room->host;
        packet->data[1] = (uint8_t)state->place;
    }

    return enet_peer_send(to, 0, packet) == 0;
}

static void Kick(ENetPeer *host, int place) {
    Room *room = &f_Rooms[StateOf(host)->room];

    if (place >= 1 && place <= RELAY_GUEST_MAX && room->guests[place] != NULL) {
        StateOf(room->guests[place])->room = -1;
        enet_peer_disconnect_later(room->guests[place], RELAY_GOODBYE_ROOM_CLOSED);
        room->guests[place] = NULL;
    }
}

static void Receive(ENetPeer *peer, ENetPacket *packet) {
    const PeerState *state = StateOf(peer);
    RelayMessage message;
    bool isSent = false;

    if (!DecodeRelayMessage(packet->data, packet->dataLength, &message)) {
        if (state->room < 0) {
            Refuse(peer, RELAY_REFUSAL_MALFORMED);
        }
    }
    else if (state->room < 0) {
        if (message.type == RELAY_MESSAGE_CREATE) {
            OpenRoom(peer, &message);
        }
        else if (message.type == RELAY_MESSAGE_JOIN) {
            JoinRoom(peer, &message);
        }
        else {
            Refuse(peer, RELAY_REFUSAL_MALFORMED);
        }
    }
    else if (message.type == RELAY_MESSAGE_DATA) {
        isSent = Forward(peer, packet, &message);
    }
    else if (message.type == RELAY_MESSAGE_KICK && state->place == 0) {
        Kick(peer, message.as.guest.place);
    }

    if (!isSent) {
        enet_packet_destroy(packet);
    }
}

static void Disconnect(ENetPeer *peer) {
    PeerState *state = StateOf(peer);

    if (state->room >= 0) {
        Room *room = &f_Rooms[state->room];

        if (state->place == 0) {
            CloseRoom(state->room);
        }
        else {
            RelayMessage left = {.type = RELAY_MESSAGE_GUEST_LEFT};

            room->guests[state->place] = NULL;
            left.as.guest.place = (uint8_t)state->place;
            Send(room->host, &left);
        }
    }

    state->room = -1;
}

// Lets go of games that connect and never make or join a room
static void DropIdlePeers(void) {
    const enet_uint32 now = enet_time_get();
    size_t i;

    for (i = 0; i < f_Host->peerCount; i++) {
        ENetPeer *peer = &f_Host->peers[i];

        if (peer->state == ENET_PEER_STATE_CONNECTED && f_PeerStates[i].room < 0 &&
            now - f_PeerStates[i].connectedAt > IDLE_TIMEOUT_MS) {
            f_PeerStates[i].connectedAt = now;
            enet_peer_disconnect(peer, RELAY_GOODBYE_IDLE);
        }
    }
}

static void Serve(void) {
    enet_uint32 lastSweep = enet_time_get();

    while (!f_ShouldStop) {
        ENetEvent event;

        if (enet_host_service(f_Host, &event, SERVICE_WAIT_MS) > 0) {
            switch (event.type) {
                case ENET_EVENT_TYPE_CONNECT:
                    StateOf(event.peer)->room = -1;
                    StateOf(event.peer)->connectedAt = enet_time_get();
                    break;
                case ENET_EVENT_TYPE_RECEIVE:
                    Receive(event.peer, event.packet);
                    break;
                case ENET_EVENT_TYPE_DISCONNECT:
                    Disconnect(event.peer);
                    break;
                case ENET_EVENT_TYPE_NONE:
                    break;
            }
        }

        if (enet_time_get() - lastSweep > 1000) {
            lastSweep = enet_time_get();
            DropIdlePeers();
        }
    }
}

// Lets every game hear that the relay is going, rather than time out
static void CloseAll(void) {
    const enet_uint32 deadline = enet_time_get() + CLOSE_TIMEOUT_MS;
    size_t i;
    ENetEvent event;

    for (i = 0; i < f_Host->peerCount; i++) {
        if (f_Host->peers[i].state == ENET_PEER_STATE_CONNECTED) {
            enet_peer_disconnect(&f_Host->peers[i], RELAY_GOODBYE_STOPPING);
        }
    }

    while (enet_time_get() < deadline && enet_host_service(f_Host, &event, 50) >= 0) {
        if (event.type == ENET_EVENT_TYPE_RECEIVE) {
            enet_packet_destroy(event.packet);
        }
    }
}

static bool ReadNumber(const char *word, long low, long high, long *value) {
    char *end;
    long number = strtol(word, &end, 10);

    if (end == word || *end != '\0' || number < low || number > high) {
        return false;
    }

    *value = number;
    return true;
}

int main(int argc, char **argv) {
    ENetAddress address = {.host = ENET_HOST_ANY, .port = RELAY_DEFAULT_PORT};
    long roomMax = DEFAULT_ROOM_MAX;
    long number;
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--port") == 0 && i + 1 < argc && ReadNumber(argv[i + 1], 1, 65535, &number)) {
            address.port = (enet_uint16)number;
            i++;
        }
        else if (strcmp(argv[i], "--max-rooms") == 0 && i + 1 < argc &&
            ReadNumber(argv[i + 1], 1, ROOM_MAX_LIMIT, &number)) {
            roomMax = number;
            i++;
        }
        else {
            fprintf(
                stderr,
                "Usage: %s [--port N] [--max-rooms N, at most %d]\n",
                argv[0],
                ROOM_MAX_LIMIT
            );
            return EXIT_FAILURE;
        }
    }

    if (enet_initialize() != 0) {
        fprintf(stderr, "Can't start the network\n");
        return EXIT_FAILURE;
    }

    f_RoomMax = (int)roomMax;
    f_Rooms = calloc((size_t)f_RoomMax, sizeof(f_Rooms[0]));
    f_Host = enet_host_create(&address, (size_t)f_RoomMax * PEERS_PER_ROOM, CHANNEL_COUNT, 0, 0);
    if (f_Rooms == NULL || f_Host == NULL) {
        fprintf(stderr, "Can't listen on port %u; is it in use?\n", address.port);
        return EXIT_FAILURE;
    }

    f_PeerStates = calloc(f_Host->peerCount, sizeof(f_PeerStates[0]));
    if (f_PeerStates == NULL) {
        fprintf(stderr, "Out of memory\n");
        return EXIT_FAILURE;
    }

    // A game's biggest message is the host's save
    f_Host->maximumPacketSize = RELAY_MESSAGE_SIZE_MAX;
    f_Random = fopen("/dev/urandom", "rb");
    srand((unsigned)time(NULL));
    signal(SIGINT, Stop);
    signal(SIGTERM, Stop);

    Log("Relaying on UDP port %u, for up to %d rooms", address.port, f_RoomMax);
    Serve();
    Log("Stopping");
    CloseAll();
    enet_host_destroy(f_Host);
    enet_deinitialize();
    return EXIT_SUCCESS;
}
