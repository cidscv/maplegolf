#include "netplay.h"

#include <SDL3/SDL.h>
#include <enet/enet.h>

// The frames of controllers kept, from the game's next onwards: more than any
// player can be ahead, which is twice the input delay at most
#define RING_FRAMES 256
#define CHANNEL_COUNT 1
// How long a join waits for the host to answer
#define CONNECT_TIMEOUT_MS 10000
// How long each wait for the network lasts, between asking whether to stop
#define WAIT_SLICE_MS 50
// How long a disconnection may take to be heard
#define DISCONNECT_TIMEOUT_MS 1000
// The checks of the games' states that the host keeps open at once, and
// those that the game's thread may note before the platform's sends them
#define CHECK_SLOTS 16
#define PENDING_CHECK_MAX 8

typedef struct RingFrame {
    long frame; // The frame that the slot now holds, or -1
    uint8_t received; // A bit for each player whose controller has come
    NetPad pads[NET_PLAYER_MAX];
} RingFrame;

static bool f_IsActive;
static bool f_IsHost;
static int f_PlayerIndex;
static int f_PlayerCount;
static int f_InputDelay;
static ENetHost *f_Host;
// A guest's connection to the host, or for the host, each guest's, by player
static ENetPeer *f_Peers[NET_PLAYER_MAX];
static bool f_HasLeft[NET_PLAYER_MAX];
static long f_NextLocalFrame; // The local player's next frame to send

// The game's thread reads the ring while the platform's fills it
static SDL_Mutex *f_Lock;
static RingFrame f_Ring[RING_FRAMES];

typedef struct StateCheck {
    long frame; // -1 for none
    uint8_t received;
    uint8_t count;
    uint64_t hashes[NET_PLAYER_MAX][NET_STATE_HASH_MAX];
} StateCheck;

static uint32_t f_RomChecksum;
static uint32_t f_BuildChecksum;
static uint8_t *f_Save; // NET_SAVE_SIZE_MAX bytes
// Why the session couldn't start, for the player; empty if it could, or if
// the player stopped it
static char f_Problem[160];
static uint32_t f_SaveSize;
// The host's checks, the platform's thread's alone
static StateCheck f_Checks[CHECK_SLOTS];
// The local player's checks that the game's thread noted, under f_Lock
static StateCheck f_PendingChecks[PENDING_CHECK_MAX];
static int f_PendingCheckCount;
static bool f_HasDesynced;
static long f_DesyncFrame;
static int f_DesyncPlayer;
static uint16_t f_DesyncDifferences;

// --- The ring of controllers ---

static void ClearRing(void) {
    int i;

    for (i = 0; i < RING_FRAMES; i++) {
        f_Ring[i].frame = -1;
        f_Ring[i].received = 0;
    }
}

// Before the input delay's first frames, nobody has sent anything, and every
// controller rests
static bool IsBeforeInputs(long frame) {
    return frame < f_InputDelay;
}

static void StorePad(long frame, int playerIndex, const NetPad *pad) {
    RingFrame *slot = &f_Ring[frame % RING_FRAMES];

    SDL_LockMutex(f_Lock);
    if (slot->frame != frame) {
        slot->frame = frame;
        slot->received = 0;
    }

    slot->pads[playerIndex] = *pad;
    slot->received |= (uint8_t)(1u << playerIndex);
    SDL_UnlockMutex(f_Lock);
}

static bool HasPad(long frame, int playerIndex) {
    const RingFrame *slot = &f_Ring[frame % RING_FRAMES];
    bool hasPad;

    if (IsBeforeInputs(frame)) {
        return true;
    }

    SDL_LockMutex(f_Lock);
    hasPad = slot->frame == frame && (slot->received & (1u << playerIndex));
    SDL_UnlockMutex(f_Lock);
    return hasPad;
}

bool GetNetplayPad(long frame, int playerIndex, NetPad *pad) {
    const RingFrame *slot;
    bool hasPad;

    SDL_zerop(pad);
    if (!f_IsActive || frame < 0 || playerIndex < 0 || playerIndex >= f_PlayerCount) {
        return false;
    }

    if (IsBeforeInputs(frame)) {
        return true;
    }

    slot = &f_Ring[frame % RING_FRAMES];
    SDL_LockMutex(f_Lock);
    hasPad = slot->frame == frame && (slot->received & (1u << playerIndex));
    if (hasPad) {
        *pad = slot->pads[playerIndex];
    }

    SDL_UnlockMutex(f_Lock);
    return hasPad;
}

// --- Messages ---

static void Send(ENetPeer *peer, const NetMessage *message) {
    // Big enough for a save; only the platform's thread sends
    static uint8_t bytes[NET_SAVE_MESSAGE_SIZE_MAX];
    const size_t length = EncodeNetMessage(message, bytes);
    ENetPacket *packet;

    if (length == 0) {
        return;
    }

    packet = enet_packet_create(bytes, length, ENET_PACKET_FLAG_RELIABLE);
    if (packet != NULL && enet_peer_send(peer, 0, packet) != 0) {
        enet_packet_destroy(packet);
    }
}

static void Refuse(ENetPeer *peer, NetRefusal reason) {
    NetMessage message = {.type = NET_MESSAGE_REFUSE, .as.refuse.reason = (uint8_t)reason};

    Send(peer, &message);
    enet_peer_disconnect_later(peer, 0);
}

static bool Receive(const ENetPacket *packet, NetMessage *message) {
    return DecodeNetMessage(packet->data, packet->dataLength, message);
}

static int FindPeerPlayer(const ENetPeer *peer) {
    int i;

    for (i = 0; i < NET_PLAYER_MAX; i++) {
        if (f_Peers[i] == peer) {
            return i;
        }
    }

    return -1;
}

// The host passes a player's message on to every guest but theirs
static void ForwardToGuests(const NetMessage *message, int fromPlayer) {
    int i;

    for (i = 1; i < f_PlayerCount; i++) {
        if (i != fromPlayer && f_Peers[i] != NULL) {
            Send(f_Peers[i], message);
        }
    }
}

static void SendLocalInput(long frame, const NetPad *pad) {
    NetMessage message = {.type = NET_MESSAGE_INPUT};

    message.as.input.playerIndex = (uint8_t)f_PlayerIndex;
    message.as.input.frame = (uint32_t)frame;
    message.as.input.pad = *pad;
    if (f_IsHost) {
        ForwardToGuests(&message, f_PlayerIndex);
    }
    else if (f_Peers[0] != NULL) {
        Send(f_Peers[0], &message);
    }
}

static void NotePlayerLeft(int playerIndex) {
    if (playerIndex >= 0 && !f_HasLeft[playerIndex]) {
        SDL_Log("Online: player %d left", playerIndex + 1);
        f_HasLeft[playerIndex] = true;
        f_Peers[playerIndex] = NULL;
    }
}

static void HandleInput(const NetMessage *message, int fromPlayer) {
    const int playerIndex = message->as.input.playerIndex;

    // A guest may speak only for itself, and the host for anyone
    if (playerIndex >= f_PlayerCount || playerIndex == f_PlayerIndex ||
        (f_IsHost && playerIndex != fromPlayer)) {
        return;
    }

    StorePad((long)message->as.input.frame, playerIndex, &message->as.input.pad);
    if (f_IsHost) {
        ForwardToGuests(message, fromPlayer);
    }
}

// --- Checks of the games' states ---

static void NoteDesync(long frame, int playerIndex, uint16_t differences) {
    if (!f_HasDesynced) {
        f_HasDesynced = true;
        f_DesyncFrame = frame;
        f_DesyncPlayer = playerIndex;
        f_DesyncDifferences = differences;
        SDL_Log(
            "Online: player %d's game went its own way by frame %ld",
            playerIndex + 1,
            frame
        );
    }
}

// Once every player's hashes for a frame have come, the host compares each
// with its own, and tells everyone if any differ
static void CompareStates(const StateCheck *check) {
    int playerIndex;

    for (playerIndex = 1; playerIndex < f_PlayerCount; playerIndex++) {
        uint16_t differences = 0;
        int i;

        for (i = 0; i < check->count; i++) {
            if (check->hashes[playerIndex][i] != check->hashes[0][i]) {
                differences |= (uint16_t)(1u << i);
            }
        }

        if (differences != 0) {
            NetMessage message = {.type = NET_MESSAGE_DESYNC};

            message.as.desync.frame = (uint32_t)check->frame;
            message.as.desync.playerIndex = (uint8_t)playerIndex;
            message.as.desync.differences = differences;
            ForwardToGuests(&message, 0);
            NoteDesync(check->frame, playerIndex, differences);
            return;
        }
    }
}

static void RecordState(long frame, int playerIndex, const uint64_t *hashes, int count) {
    StateCheck *check = &f_Checks[(frame / NETPLAY_CHECK_FRAMES) % CHECK_SLOTS];
    const uint8_t everyone = (uint8_t)((1u << f_PlayerCount) - 1);

    if (check->frame != frame) {
        check->frame = frame;
        check->received = 0;
        check->count = (uint8_t)count;
    }

    // Hashes of another shape come from another build, which the hello
    // should have stopped
    if (count != check->count || (check->received & (1u << playerIndex))) {
        return;
    }

    SDL_memcpy(check->hashes[playerIndex], hashes, (size_t)count * sizeof(hashes[0]));
    check->received |= (uint8_t)(1u << playerIndex);
    if (check->received == everyone) {
        CompareStates(check);
    }
}

void NoteNetplayState(long frame, const uint64_t *hashes, int count) {
    StateCheck *check;

    if (!f_IsActive || frame % NETPLAY_CHECK_FRAMES != 0 || count < 1 ||
        count > NET_STATE_HASH_MAX) {
        return;
    }

    SDL_LockMutex(f_Lock);
    if (f_PendingCheckCount < PENDING_CHECK_MAX) {
        check = &f_PendingChecks[f_PendingCheckCount++];
        check->frame = frame;
        check->count = (uint8_t)count;
        SDL_memcpy(check->hashes[0], hashes, (size_t)count * sizeof(hashes[0]));
    }

    SDL_UnlockMutex(f_Lock);
}

// Sends the local player's checks, or for the host, records them
static void SendPendingChecks(void) {
    StateCheck checks[PENDING_CHECK_MAX];
    int count;
    int i;

    SDL_LockMutex(f_Lock);
    count = f_PendingCheckCount;
    SDL_memcpy(checks, f_PendingChecks, (size_t)count * sizeof(checks[0]));
    f_PendingCheckCount = 0;
    SDL_UnlockMutex(f_Lock);
    for (i = 0; i < count; i++) {
        if (f_IsHost) {
            RecordState(checks[i].frame, f_PlayerIndex, checks[i].hashes[0], checks[i].count);
        }
        else if (f_Peers[0] != NULL) {
            NetMessage message = {.type = NET_MESSAGE_STATE};

            message.as.state.playerIndex = (uint8_t)f_PlayerIndex;
            message.as.state.frame = (uint32_t)checks[i].frame;
            message.as.state.count = checks[i].count;
            SDL_memcpy(
                message.as.state.hashes,
                checks[i].hashes[0],
                (size_t)checks[i].count * sizeof(checks[i].hashes[0][0])
            );
            Send(f_Peers[0], &message);
        }
    }
}

const char *GetNetplayProblem(void) {
    return (f_Problem[0] != '\0') ? f_Problem : NULL;
}

bool GetNetplayDesync(long *frame, int *playerIndex, uint16_t *differences) {
    if (f_HasDesynced) {
        *frame = f_DesyncFrame;
        *playerIndex = f_DesyncPlayer;
        *differences = f_DesyncDifferences;
    }

    return f_HasDesynced;
}

// Handles what came while the session plays
static void HandleSessionEvent(const ENetEvent *event) {
    NetMessage message;
    const int fromPlayer = FindPeerPlayer(event->peer);

    switch (event->type) {
        case ENET_EVENT_TYPE_CONNECT:
            Refuse(event->peer, NET_REFUSAL_FULL);
            break;
        case ENET_EVENT_TYPE_RECEIVE:
            if (fromPlayer >= 0 && Receive(event->packet, &message)) {
                if (message.type == NET_MESSAGE_INPUT) {
                    HandleInput(&message, fromPlayer);
                }
                else if (message.type == NET_MESSAGE_STATE && f_IsHost &&
                    message.as.state.playerIndex == fromPlayer && fromPlayer < f_PlayerCount) {
                    RecordState(
                        (long)message.as.state.frame,
                        fromPlayer,
                        message.as.state.hashes,
                        message.as.state.count
                    );
                }
                else if (message.type == NET_MESSAGE_DESYNC && !f_IsHost) {
                    NoteDesync(
                        (long)message.as.desync.frame,
                        message.as.desync.playerIndex,
                        message.as.desync.differences
                    );
                }
            }

            enet_packet_destroy(event->packet);
            break;
        case ENET_EVENT_TYPE_DISCONNECT:
            if (f_IsHost) {
                NotePlayerLeft(fromPlayer);
            }
            else if (fromPlayer == 0) {
                SDL_Log("Online: the host left");
                f_Peers[0] = NULL;
                for (int i = 0; i < f_PlayerCount; i++) {
                    if (i != f_PlayerIndex) {
                        f_HasLeft[i] = true;
                    }
                }
            }

            break;
        case ENET_EVENT_TYPE_NONE:
            break;
    }
}

static void Service(int timeoutMs) {
    ENetEvent event;

    if (f_Host == NULL) {
        return;
    }

    if (enet_host_service(f_Host, &event, (enet_uint32)timeoutMs) > 0) {
        do {
            HandleSessionEvent(&event);
        } while (enet_host_check_events(f_Host, &event) > 0);
    }

    enet_host_flush(f_Host);
}

// --- Starting ---

static bool Begin(int playerIndex, int playerCount, int inputDelay) {
    f_PlayerIndex = playerIndex;
    f_PlayerCount = playerCount;
    f_InputDelay = inputDelay;
    f_NextLocalFrame = inputDelay;
    SDL_zeroa(f_HasLeft);
    ClearRing();
    for (int i = 0; i < CHECK_SLOTS; i++) {
        f_Checks[i].frame = -1;
    }

    f_PendingCheckCount = 0;
    f_HasDesynced = false;
    f_IsActive = true;
    SDL_Log(
        "Online: playing as player %d of %d, with %d frames of input delay",
        playerIndex + 1,
        playerCount,
        inputDelay
    );
    return true;
}

// The host waits for each guest's hello, gives it the next number, and
// starts everyone once all have come
static bool AwaitGuests(int playerCount, int inputDelay, bool (*shouldStop)(void)) {
    int joined = 1;
    int i;

    SDL_Log("Online: waiting for %d more players", playerCount - joined);
    while (joined < playerCount) {
        ENetEvent event;
        NetMessage message;
        int playerIndex;

        if (shouldStop()) {
            return false;
        }

        if (enet_host_service(f_Host, &event, WAIT_SLICE_MS) <= 0) {
            continue;
        }

        playerIndex = FindPeerPlayer(event.peer);
        switch (event.type) {
            case ENET_EVENT_TYPE_CONNECT:
                break;
            case ENET_EVENT_TYPE_RECEIVE:
                if (playerIndex >= 0) {
                    // A player says hello only once
                }
                else if (!Receive(event.packet, &message) || message.type != NET_MESSAGE_HELLO ||
                    message.as.hello.magic != NET_MAGIC) {
                    Refuse(event.peer, NET_REFUSAL_MALFORMED);
                }
                else if (message.as.hello.version != NET_PROTOCOL_VERSION) {
                    Refuse(event.peer, NET_REFUSAL_VERSION);
                }
                else if (message.as.hello.buildChecksum != f_BuildChecksum) {
                    SDL_Log("Online: refused a player with another build of the port");
                    Refuse(event.peer, NET_REFUSAL_BUILD);
                }
                else if (message.as.hello.romChecksum != f_RomChecksum) {
                    SDL_Log("Online: refused a player with another ROM");
                    Refuse(event.peer, NET_REFUSAL_ROM);
                }
                else {
                    f_Peers[joined] = event.peer;
                    joined++;
                    SDL_Log("Online: player %d joined", joined);
                }

                enet_packet_destroy(event.packet);
                break;
            case ENET_EVENT_TYPE_DISCONNECT:
                // A player who leaves before the start gives up their place
                if (playerIndex >= 0) {
                    SDL_Log("Online: player %d left before the start", playerIndex + 1);
                    for (i = playerIndex; i + 1 < joined; i++) {
                        f_Peers[i] = f_Peers[i + 1];
                    }

                    joined--;
                    f_Peers[joined] = NULL;
                }

                break;
            case ENET_EVENT_TYPE_NONE:
                break;
        }
    }

    for (i = 1; i < playerCount; i++) {
        NetMessage save = {.type = NET_MESSAGE_SAVE};
        NetMessage start = {.type = NET_MESSAGE_START};

        // The save comes first, and the start after it, in order
        save.as.save.bytes = f_Save;
        save.as.save.size = f_SaveSize;
        Send(f_Peers[i], &save);

        start.as.start.playerIndex = (uint8_t)i;
        start.as.start.playerCount = (uint8_t)playerCount;
        start.as.start.inputDelay = (uint8_t)inputDelay;
        Send(f_Peers[i], &start);
    }

    enet_host_flush(f_Host);
    return Begin(0, playerCount, inputDelay);
}

// Logs why the session can't start, and keeps it for GetNetplayProblem
SDL_PRINTF_VARARG_FUNC(1) static void Fail(SDL_PRINTF_FORMAT_STRING const char *format, ...) {
    va_list arguments;

    va_start(arguments, format);
    (void)SDL_vsnprintf(f_Problem, sizeof(f_Problem), format, arguments);
    va_end(arguments);
    SDL_Log("Online: %s", f_Problem);
}

static bool Host(const NetplayOptions *options, bool (*shouldStop)(void)) {
    ENetAddress address = {.host = ENET_HOST_ANY, .port = options->port};

    if (options->playerCount < 1 || options->playerCount > NET_PLAYER_MAX) {
        Fail("A session has 1 to %d players.", NET_PLAYER_MAX);
        return false;
    }

    if (options->inputDelay < 0 || options->inputDelay > NET_INPUT_DELAY_MAX) {
        Fail("The input delay is 0 to %d frames.", NET_INPUT_DELAY_MAX);
        return false;
    }

    f_Host = enet_host_create(&address, NET_PLAYER_MAX, CHANNEL_COUNT, 0, 0);
    if (f_Host == NULL) {
        Fail("Can't host on port %u. Is another program using it?", options->port);
        return false;
    }

    if (options->saveSize > NET_SAVE_SIZE_MAX) {
        Fail("The save is too big to send.");
        return false;
    }

    f_SaveSize = options->saveSize;
    if (f_SaveSize != 0) {
        SDL_memcpy(f_Save, options->save, f_SaveSize);
    }

    f_IsHost = true;
    SDL_Log("Online: hosting on port %u", options->port);
    return AwaitGuests(options->playerCount, options->inputDelay, shouldStop);
}

// Splits "name:port" into the name and the port, which defaults
static bool ParseAddress(const char *text, uint16_t defaultPort, char *name, size_t nameSize, uint16_t *port) {
    const char *colon = SDL_strrchr(text, ':');
    size_t nameLength = (colon != NULL) ? (size_t)(colon - text) : SDL_strlen(text);

    *port = defaultPort;
    if (colon != NULL) {
        char *end;
        long number = SDL_strtol(colon + 1, &end, 10);

        if (*end != '\0' || number < 1 || number > 65535) {
            return false;
        }

        *port = (uint16_t)number;
    }

    if (nameLength == 0 || nameLength >= nameSize) {
        return false;
    }

    SDL_memcpy(name, text, nameLength);
    name[nameLength] = '\0';
    return true;
}

// A guest waits to connect, says hello, and waits for the start
static bool Join(const NetplayOptions *options, bool (*shouldStop)(void)) {
    char name[256];
    ENetAddress address;
    NetMessage hello = {.type = NET_MESSAGE_HELLO};
    Uint64 deadline;
    bool isConnected = false;
    bool hasSave = false;

    if (!ParseAddress(options->joinAddress, options->port, name, sizeof(name), &address.port)) {
        Fail("Can't read the address %s.", options->joinAddress);
        return false;
    }

    if (enet_address_set_host(&address, name) != 0) {
        Fail("Can't find %s. Check the address.", name);
        return false;
    }

    f_Host = enet_host_create(NULL, 1, CHANNEL_COUNT, 0, 0);
    if (f_Host == NULL) {
        Fail("Can't open a connection.");
        return false;
    }

    f_Peers[0] = enet_host_connect(f_Host, &address, CHANNEL_COUNT, 0);
    if (f_Peers[0] == NULL) {
        Fail("Can't connect to %s.", options->joinAddress);
        return false;
    }

    SDL_Log("Online: joining %s:%u", name, address.port);
    deadline = SDL_GetTicks() + CONNECT_TIMEOUT_MS;
    while (true) {
        ENetEvent event;
        NetMessage message;

        if (shouldStop()) {
            return false;
        }

        if (!isConnected && SDL_GetTicks() > deadline) {
            Fail(
                "%s didn't answer. Check the address, and that the host is waiting with its "
                "port forwarded.",
                options->joinAddress
            );
            return false;
        }

        if (enet_host_service(f_Host, &event, WAIT_SLICE_MS) <= 0) {
            continue;
        }

        switch (event.type) {
            case ENET_EVENT_TYPE_CONNECT:
                isConnected = true;
                hello.as.hello.magic = NET_MAGIC;
                hello.as.hello.version = NET_PROTOCOL_VERSION;
                hello.as.hello.romChecksum = f_RomChecksum;
                hello.as.hello.buildChecksum = f_BuildChecksum;
                Send(f_Peers[0], &hello);
                enet_host_flush(f_Host);
                SDL_Log("Online: connected; waiting for the host to start");
                break;
            case ENET_EVENT_TYPE_RECEIVE: {
                const bool isMessage = Receive(event.packet, &message);

                enet_packet_destroy(event.packet);
                if (!isMessage) {
                    break;
                }

                if (message.type == NET_MESSAGE_REFUSE) {
                    Fail(
                        "The host refused to let this game join, as %s.",
                        DescribeNetRefusal(message.as.refuse.reason)
                    );
                    return false;
                }

                if (message.type == NET_MESSAGE_SAVE) {
                    f_SaveSize = message.as.save.size;
                    if (f_SaveSize != 0) {
                        SDL_memcpy(f_Save, message.as.save.bytes, f_SaveSize);
                    }

                    hasSave = true;
                    break;
                }

                if (message.type == NET_MESSAGE_START && message.as.start.playerIndex > 0 &&
                    hasSave) {
                    return Begin(
                        message.as.start.playerIndex,
                        message.as.start.playerCount,
                        message.as.start.inputDelay
                    );
                }

                break;
            }
            case ENET_EVENT_TYPE_DISCONNECT:
                Fail("The host closed the connection.");
                f_Peers[0] = NULL;
                return false;
            case ENET_EVENT_TYPE_NONE:
                break;
        }
    }
}

bool StartNetplay(const NetplayOptions *options, bool (*shouldStop)(void)) {
    bool isStarted;

    f_Problem[0] = '\0';
    if (enet_initialize() != 0) {
        Fail("Can't start the network.");
        return false;
    }

    f_Lock = SDL_CreateMutex();
    f_Save = SDL_malloc(NET_SAVE_SIZE_MAX);
    if (f_Lock == NULL || f_Save == NULL) {
        SDL_DestroyMutex(f_Lock);
        f_Lock = NULL;
        SDL_free(f_Save);
        f_Save = NULL;
        enet_deinitialize();
        return false;
    }

    f_RomChecksum = options->romChecksum;
    f_BuildChecksum = options->buildChecksum;
    f_SaveSize = 0;

    SDL_zeroa(f_Peers);
    f_IsHost = false;
    isStarted = (options->joinAddress != NULL) ? Join(options, shouldStop) : Host(options, shouldStop);
    if (!isStarted) {
        StopNetplay();
    }

    return isStarted;
}

void StopNetplay(void) {
    int i;

    if (f_Host != NULL) {
        Uint64 deadline = SDL_GetTicks() + DISCONNECT_TIMEOUT_MS;
        bool isAnyConnected = false;

        for (i = 0; i < NET_PLAYER_MAX; i++) {
            if (f_Peers[i] != NULL) {
                enet_peer_disconnect_later(f_Peers[i], 0);
                isAnyConnected = true;
            }
        }

        // Lets the others hear of it, rather than wait to time out
        while (isAnyConnected && SDL_GetTicks() < deadline) {
            ENetEvent event;

            if (enet_host_service(f_Host, &event, WAIT_SLICE_MS) > 0) {
                if (event.type == ENET_EVENT_TYPE_RECEIVE) {
                    enet_packet_destroy(event.packet);
                }
                else if (event.type == ENET_EVENT_TYPE_DISCONNECT) {
                    const int playerIndex = FindPeerPlayer(event.peer);

                    if (playerIndex >= 0) {
                        f_Peers[playerIndex] = NULL;
                    }
                }
            }

            isAnyConnected = false;
            for (i = 0; i < NET_PLAYER_MAX; i++) {
                isAnyConnected = isAnyConnected || f_Peers[i] != NULL;
            }
        }

        enet_host_destroy(f_Host);
        f_Host = NULL;
        enet_deinitialize();
    }

    SDL_zeroa(f_Peers);
    f_IsActive = false;
    SDL_free(f_Save);
    f_Save = NULL;
    f_SaveSize = 0;
    if (f_Lock != NULL) {
        SDL_DestroyMutex(f_Lock);
        f_Lock = NULL;
    }
}

// --- Playing ---

bool IsNetplayActive(void) {
    return f_IsActive;
}

int GetNetplayPlayerIndex(void) {
    return f_PlayerIndex;
}

int GetNetplayPlayerCount(void) {
    return f_PlayerCount;
}

int FindMissingNetplayPlayer(long frame) {
    int i;

    for (i = 0; i < f_PlayerCount; i++) {
        if (!HasPad(frame, i)) {
            return i;
        }
    }

    return -1;
}

NetplayFrame PrepareNetplayFrame(long nextFrame, TakeLocalPad take) {
    int missing;

    while (f_NextLocalFrame <= nextFrame + f_InputDelay) {
        NetPad pad;

        take(f_NextLocalFrame, &pad);
        StorePad(f_NextLocalFrame, f_PlayerIndex, &pad);
        SendLocalInput(f_NextLocalFrame, &pad);
        f_NextLocalFrame++;
    }

    SendPendingChecks();
    Service(0);
    if (f_HasDesynced) {
        return NETPLAY_FRAME_DESYNCED;
    }

    missing = FindMissingNetplayPlayer(nextFrame);
    if (missing < 0) {
        return NETPLAY_FRAME_READY;
    }

    return f_HasLeft[missing] ? NETPLAY_FRAME_LOST : NETPLAY_FRAME_WAITING;
}

const uint8_t *GetNetplaySave(uint32_t *size) {
    *size = f_SaveSize;
    return (f_SaveSize != 0) ? f_Save : NULL;
}

void WaitForNetplay(int timeoutMs) {
    Service(timeoutMs);
}
