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
// How long a game may answer nothing before it's gone, at the least and the
// most, as ENet judges by its round trip
#define PEER_TIMEOUT_MIN_MS 5000
#define PEER_TIMEOUT_MAX_MS 10000
// How long a room without a host stays, for its games to come back; and,
// of that, how long the host's place waits for a host coming back
#define ROOM_HOLD_MS 60000
#define HOST_RESERVE_MS 20000
// The tokens that a room remembers, of the games that have been in it
#define MEMBER_MAX 16
#define SERVICE_WAIT_MS 100
#define CLOSE_TIMEOUT_MS 1000

typedef struct Room {
    bool isOpen;
    char code[RELAY_CODE_LENGTH + 1];
    ENetPeer *host; // NULL while the room is held for a host to come
    ENetPeer *guests[RELAY_GUEST_MAX + 1]; // By place, from 1
    bool isWaiting[RELAY_GUEST_MAX + 1]; // A guest in, waiting for a host
    uint64_t members[MEMBER_MAX]; // The tokens of games that have been in it
    int memberCount;
    enet_uint32 heldSince; // When the host's place emptied
    uint64_t reservedToken; // While held, the host coming back's, or 0
} Room;

typedef struct PeerState {
    int room; // -1 for none
    int place; // 0 for the host, or the guest's place
    enet_uint32 connectedAt;
    uint64_t token; // In a room, the game's, to come back with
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

// A token, which nobody can guess, and never 0
static uint64_t MakeToken(void) {
    uint64_t token = 0;

    while (token == 0) {
        if (f_Random == NULL || fread(&token, sizeof(token), 1, f_Random) != 1) {
            token = ((uint64_t)rand() << 32) ^ (uint64_t)rand() ^ (uint64_t)time(NULL);
        }
    }

    return token;
}

static void RememberMember(Room *room, uint64_t token) {
    room->members[room->memberCount % MEMBER_MAX] = token;
    room->memberCount++;
}

static bool IsMember(const Room *room, uint64_t token) {
    const int count = (room->memberCount < MEMBER_MAX) ? room->memberCount : MEMBER_MAX;

    for (int i = 0; token != 0 && i < count; i++) {
        if (room->members[i] == token) {
            return true;
        }
    }

    return false;
}

// Whether a game's greeting is this relay's, or else refuses it
static bool IsGreeting(ENetPeer *peer, uint32_t magic, uint8_t version) {
    if (magic != RELAY_MAGIC) {
        Refuse(peer, RELAY_REFUSAL_MALFORMED);
        return false;
    }

    if (version != RELAY_PROTOCOL_VERSION) {
        Refuse(peer, RELAY_REFUSAL_VERSION);
        return false;
    }

    return true;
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
    }
    while (FindRoom(code) >= 0);
}

static void OpenRoom(ENetPeer *peer, const RelayMessage *message) {
    RelayMessage created = {.type = RELAY_MESSAGE_CREATED};
    PeerState *state = StateOf(peer);
    int i;

    if (!IsGreeting(peer, message->as.create.magic, message->as.create.version)) {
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
    state->token = MakeToken();
    RememberMember(&f_Rooms[i], state->token);
    f_OpenRooms++;
    memcpy(created.as.created.code, f_Rooms[i].code, sizeof(created.as.created.code));
    created.as.created.token = state->token;
    Send(peer, &created);
    Log("Opened room %s (%d open)", f_Rooms[i].code, f_OpenRooms);
}

// Tells a guest it's in, and the host of it
static void AdmitGuest(Room *room, int place) {
    RelayMessage reply = {.type = RELAY_MESSAGE_JOINED};

    room->isWaiting[place] = false;
    reply.as.joined.token = StateOf(room->guests[place])->token;
    Send(room->guests[place], &reply);
    reply.type = RELAY_MESSAGE_GUEST_JOINED;
    reply.as.guest.place = (uint8_t)place;
    Send(room->host, &reply);
}

// Puts a game in a room's first free place, with its token, or a new one;
// while the room has no host, the game waits for one
static void AddGuest(int roomIndex, ENetPeer *peer, uint64_t token) {
    Room *room = &f_Rooms[roomIndex];
    PeerState *state = StateOf(peer);
    int place;

    for (place = 1; place <= RELAY_GUEST_MAX && room->guests[place] != NULL; place++) {
    }

    if (place > RELAY_GUEST_MAX) {
        Refuse(peer, RELAY_REFUSAL_ROOM_FULL);
        return;
    }

    room->guests[place] = peer;
    state->room = roomIndex;
    state->place = place;
    state->token = (token != 0) ? token : MakeToken();
    if (!IsMember(room, state->token)) {
        RememberMember(room, state->token);
    }

    if (room->host != NULL) {
        AdmitGuest(room, place);
    }
    else {
        RelayMessage waiting = {.type = RELAY_MESSAGE_WAITING};

        room->isWaiting[place] = true;
        Send(peer, &waiting);
    }
}

// Makes a game the room's host, which may have waited in it as a guest, and
// lets in the guests that waited for one
static void TakeHostPlace(int roomIndex, ENetPeer *peer, uint64_t token) {
    Room *room = &f_Rooms[roomIndex];
    PeerState *state = StateOf(peer);
    RelayMessage created = {.type = RELAY_MESSAGE_CREATED};
    int place;

    if (state->room == roomIndex && state->place > 0) {
        room->guests[state->place] = NULL;
        room->isWaiting[state->place] = false;
    }

    room->host = peer;
    room->heldSince = 0;
    room->reservedToken = 0;
    state->room = roomIndex;
    state->place = 0;
    state->token = token;
    memcpy(created.as.created.code, room->code, sizeof(created.as.created.code));
    created.as.created.token = token;
    Send(peer, &created);
    Log("Room %s has a host again", room->code);
    for (place = 1; place <= RELAY_GUEST_MAX; place++) {
        if (room->guests[place] != NULL && room->isWaiting[place]) {
            AdmitGuest(room, place);
        }
    }
}

// While a room has no host, and its place isn't kept for one coming back,
// the first game waiting in the room takes it
static void PromoteWaitingGuest(int roomIndex) {
    Room *room = &f_Rooms[roomIndex];

    if (room->host != NULL || room->reservedToken != 0) {
        return;
    }

    for (int place = 1; place <= RELAY_GUEST_MAX; place++) {
        if (room->guests[place] != NULL && room->isWaiting[place]) {
            ENetPeer *peer = room->guests[place];

            TakeHostPlace(roomIndex, peer, StateOf(peer)->token);
            return;
        }
    }
}

static void JoinRoom(ENetPeer *peer, const RelayMessage *message) {
    int roomIndex;

    if (!IsGreeting(peer, message->as.join.magic, message->as.join.version)) {
        return;
    }

    roomIndex = FindRoom(message->as.join.code);
    if (roomIndex < 0) {
        Refuse(peer, RELAY_REFUSAL_NO_ROOM);
        return;
    }

    AddGuest(roomIndex, peer, 0);
}

// A game that was in a room comes back to it: as its host, if the host's
// place is empty and its to take, or else as a guest
static void ReturnToRoom(ENetPeer *peer, const RelayMessage *message) {
    const uint64_t token = message->as.returning.token;
    Room *room;
    int roomIndex;

    if (!IsGreeting(peer, message->as.returning.magic, message->as.returning.version)) {
        return;
    }

    roomIndex = FindRoom(message->as.returning.code);
    if (roomIndex < 0) {
        Refuse(peer, RELAY_REFUSAL_NO_ROOM);
        return;
    }

    room = &f_Rooms[roomIndex];
    if (!IsMember(room, token)) {
        AddGuest(roomIndex, peer, 0);
    }
    else if (room->host == NULL && (room->reservedToken == 0 || room->reservedToken == token)) {
        TakeHostPlace(roomIndex, peer, token);
    }
    else {
        AddGuest(roomIndex, peer, token);
    }
}

// The host's game has gone: lets its guests go, to come back, and holds the
// room, with the host's place kept for it if it's coming back
static void HoldRoom(int roomIndex, bool isHostReturning, uint64_t hostToken) {
    Room *room = &f_Rooms[roomIndex];

    room->host = NULL;
    room->heldSince = enet_time_get();
    room->reservedToken = isHostReturning ? hostToken : 0;
    for (int place = 1; place <= RELAY_GUEST_MAX; place++) {
        if (room->guests[place] != NULL && !room->isWaiting[place]) {
            StateOf(room->guests[place])->room = -1;
            enet_peer_disconnect_later(room->guests[place], RELAY_GOODBYE_ROOM_HELD);
            room->guests[place] = NULL;
        }
    }

    Log("Holding room %s%s", room->code, isHostReturning ? " for its host" : "");
    PromoteWaitingGuest(roomIndex);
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

// Passes a guest's DATA to the host, and if it's for everyone, to the
// other guests too, marked with the guest's place; or the host's to a
// guest, marked 0. Gives whether the packet went, and is no longer this
// one's to destroy.
static bool Forward(ENetPeer *from, ENetPacket *packet, const RelayMessage *message) {
    const PeerState *state = StateOf(from);
    Room *room = &f_Rooms[state->room];

    // Nothing goes between games until the room has its host
    if (room->host == NULL || (state->place > 0 && room->isWaiting[state->place])) {
        return false;
    }

    if (state->place == 0) {
        const int place = message->as.data.place;

        if (place < 1 || place > RELAY_GUEST_MAX || room->guests[place] == NULL) {
            return false;
        }

        packet->data[1] = 0;
        return enet_peer_send(room->guests[place], 0, packet) == 0;
    }

    // Each send holds the one packet, which ENet frees after the last
    packet->data[1] = (uint8_t)state->place;
    (void)enet_peer_send(room->host, 0, packet);
    if (message->as.data.place == RELAY_PLACE_EVERYONE) {
        for (int place = 1; place <= RELAY_GUEST_MAX; place++) {
            if (place != state->place && room->guests[place] != NULL) {
                (void)enet_peer_send(room->guests[place], 0, packet);
            }
        }
    }

    return packet->referenceCount > 0;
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
        else if (message.type == RELAY_MESSAGE_RETURN) {
            ReturnToRoom(peer, &message);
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

static void Disconnect(ENetPeer *peer, enet_uint32 goodbye) {
    PeerState *state = StateOf(peer);

    if (state->room >= 0) {
        Room *room = &f_Rooms[state->room];

        if (state->place == 0) {
            HoldRoom(state->room, goodbye == RELAY_GOODBYE_RETURNING, state->token);
        }
        else if (room->isWaiting[state->place]) {
            room->guests[state->place] = NULL;
            room->isWaiting[state->place] = false;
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

// Gives the host's place of a room held too long for its host to anyone,
// and closes a room that nobody has hosted for longer
static void SweepHeldRooms(void) {
    const enet_uint32 now = enet_time_get();

    for (int i = 0; i < f_RoomMax; i++) {
        Room *room = &f_Rooms[i];

        if (!room->isOpen || room->host != NULL) {
            continue;
        }

        if (now - room->heldSince > ROOM_HOLD_MS) {
            CloseRoom(i);
        }
        else if (room->reservedToken != 0 && now - room->heldSince > HOST_RESERVE_MS) {
            room->reservedToken = 0;
            PromoteWaitingGuest(i);
        }
    }
}

// Lets go of games that connect and never make or join a room
static void DropIdlePeers(void) {
    const enet_uint32 now = enet_time_get();
    size_t i;

    for (i = 0; i < f_Host->peerCount; i++) {
        ENetPeer *peer = &f_Host->peers[i];

        if (peer->state == ENET_PEER_STATE_CONNECTED &&
            f_PeerStates[i].room < 0 &&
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
                    // A game that answers nothing for 5 to 10 seconds is
                    // gone, and its room hears so, rather than in ENet's
                    // half a minute
                    enet_peer_timeout(event.peer, 0, PEER_TIMEOUT_MIN_MS, PEER_TIMEOUT_MAX_MS);
                    StateOf(event.peer)->room = -1;
                    StateOf(event.peer)->connectedAt = enet_time_get();
                    break;
                case ENET_EVENT_TYPE_RECEIVE:
                    Receive(event.peer, event.packet);
                    break;
                case ENET_EVENT_TYPE_DISCONNECT:
                    Disconnect(event.peer, event.data);
                    break;
                case ENET_EVENT_TYPE_NONE:
                    break;
            }
        }

        if (enet_time_get() - lastSweep > 1000) {
            lastSweep = enet_time_get();
            DropIdlePeers();
            SweepHeldRooms();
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
        if (strcmp(argv[i], "--port") == 0 &&
            i + 1 < argc &&
            ReadNumber(argv[i + 1], 1, 65535, &number)) {
            address.port = (enet_uint16)number;
            i++;
        }
        else if (strcmp(argv[i], "--max-rooms") == 0 &&
            i + 1 < argc &&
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
