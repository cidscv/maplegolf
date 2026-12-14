#include "netplay.h"

#include <SDL3/SDL.h>

#include "net_link.h"

// The frames of controllers kept, from the game's next onwards: more than any
// player can be ahead, which is twice the largest input delay at most, a
// golf mode watcher's among them
#define RING_FRAMES 256
SDL_COMPILE_TIME_ASSERT(ring_frames, RING_FRAMES > 2 * NET_INPUT_DELAY_MAX);
// How often, while waiting, guests tell the host their round trips, and the
// host tells the guests who's there
#define LOBBY_UPDATE_MS 500
// How long a host waits, once it would start, for round trips still unknown
#define ROUND_TRIP_WAIT_MS 2000
// How long a join waits for the host to answer, and a host for the relay
#define CONNECT_TIMEOUT_MS 10000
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
static char f_Names[NET_PLAYER_MAX][NET_NAME_SIZE];
static char f_LocalName[NET_NAME_SIZE];
// Through a relay, the room's code, once known
static char f_RoomCode[RELAY_CODE_LENGTH + 1];
// The host's options of the game's play, and its golfers
static uint32_t f_GameOptions;
static NetGolfer f_Golfers[NET_GOLFER_COUNT];
// The session's input delay, which every player has in the menus, and with
// which the first frames rest
static int f_InputDelay;
// Golf mode's delay for a player watching another's turn, or 0 for no golf
// mode; and the player taking it, or -1, as the local game last said
static int f_WatchDelay;
static int f_GolferPlayer;
// The input delay that the local player's controller now has
static int f_LocalDelay;
static bool f_HasLinks;
// A guest's link to the host, or for the host, each guest's, by player; -1
// for none, and for the local player
static int f_Links[NET_PLAYER_MAX];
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
static bool f_HasLostRelay;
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
    // A frame long gone, repeated late, mustn't take a newer frame's slot
    if (slot->frame > frame) {
        SDL_UnlockMutex(f_Lock);
        return;
    }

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

static void SendAs(int link, const NetMessage *message, NetLinkDelivery delivery) {
    // Big enough for a save; only the platform's thread sends
    static uint8_t bytes[NET_SAVE_MESSAGE_SIZE_MAX];
    const size_t length = EncodeNetMessage(message, bytes);

    if (length != 0 && link >= 0) {
        SendOverNetLink(link, bytes, length, delivery);
    }
}

static void Send(int link, const NetMessage *message) {
    SendAs(link, message, NET_LINK_RELIABLE);
}

// For a guest: sends a message to the host, and through a relay, to every
// other guest
static void SendToEveryone(const NetMessage *message, NetLinkDelivery delivery) {
    uint8_t bytes[NET_MESSAGE_SIZE_MAX];
    const size_t length = EncodeNetMessage(message, bytes);

    if (length != 0) {
        SendToEveryNetLink(bytes, length, delivery);
    }
}

static void Refuse(int link, NetRefusal reason) {
    NetMessage message = {.type = NET_MESSAGE_REFUSE, .as.refuse.reason = (uint8_t)reason};

    Send(link, &message);
    CloseNetLink(link);
}

static bool Receive(const NetLinkEvent *event, NetMessage *message) {
    return DecodeNetMessage(event->bytes, event->size, message);
}

static int FindLinkPlayer(int link) {
    int i;

    for (i = 0; i < NET_PLAYER_MAX; i++) {
        if (link >= 0 && f_Links[i] == link) {
            return i;
        }
    }

    return -1;
}

static void ClearLinks(void) {
    int i;

    for (i = 0; i < NET_PLAYER_MAX; i++) {
        f_Links[i] = -1;
    }
}

// The host passes a player's message on to every guest but theirs
static void ForwardToGuests(const NetMessage *message, int fromPlayer, NetLinkDelivery delivery) {
    int i;

    for (i = 1; i < f_PlayerCount; i++) {
        if (i != fromPlayer && f_Links[i] >= 0) {
            SendAs(f_Links[i], message, delivery);
        }
    }
}

// Sends a message from the local player to the others: through the host,
// or through a relay at once
static void SendFromLocal(const NetMessage *message, NetLinkDelivery delivery) {
    if (f_IsHost) {
        ForwardToGuests(message, f_PlayerIndex, delivery);
    }
    else if (f_Links[0] >= 0) {
        SendToEveryone(message, delivery);
    }
}

static void SendLocalInput(long frame, const NetPad *pad) {
    NetMessage message = {.type = NET_MESSAGE_INPUT};

    message.as.input.playerIndex = (uint8_t)f_PlayerIndex;
    message.as.input.frame = (uint32_t)frame;
    message.as.input.pad = *pad;
    SendFromLocal(&message, NET_LINK_RELIABLE);
}

// Sends the local player's controllers for the last few frames, up to the
// last sent, at once but perhaps lost: should a frame's reliable message be
// lost, the next of these brings it, without waiting for it to be resent
static void SendRecentLocalInputs(void) {
    NetMessage message = {.type = NET_MESSAGE_INPUTS};
    const long last = f_NextLocalFrame - 1;
    long first = SDL_max(last - (NET_INPUT_BATCH_MAX - 1), (long)f_InputDelay);

    if (last < first) {
        return;
    }

    message.as.inputs.playerIndex = (uint8_t)f_PlayerIndex;
    message.as.inputs.firstFrame = (uint32_t)first;
    message.as.inputs.count = (uint8_t)(last - first + 1);
    for (long frame = first; frame <= last; frame++) {
        (void)GetNetplayPad(frame, f_PlayerIndex, &message.as.inputs.pads[frame - first]);
    }

    SendFromLocal(&message, NET_LINK_UNRELIABLE);
}

// Notes that a player has left; the host tells the guests, who can't hear
// of it otherwise, and stop as it does
static void NotePlayerLeft(int playerIndex) {
    if (playerIndex >= 0 && !f_HasLeft[playerIndex]) {
        SDL_Log("Online: player %d left", playerIndex + 1);
        f_HasLeft[playerIndex] = true;
        f_Links[playerIndex] = -1;
        if (f_IsHost) {
            NetMessage message = {.type = NET_MESSAGE_LEFT};

            message.as.left.playerIndex = (uint8_t)playerIndex;
            ForwardToGuests(&message, playerIndex, NET_LINK_RELIABLE);
            FlushNetLinks();
        }
    }
}

static void HandleInput(const NetMessage *message, int fromPlayer) {
    const int playerIndex = message->as.input.playerIndex;

    // A guest may speak only for itself; the host, which through a relay
    // carries the other guests' too, for anyone
    if (playerIndex >= f_PlayerCount ||
        playerIndex == f_PlayerIndex ||
        (f_IsHost && playerIndex != fromPlayer)) {
        return;
    }

    StorePad((long)message->as.input.frame, playerIndex, &message->as.input.pad);
    if (f_IsHost && !DoNetLinksReachEveryone()) {
        ForwardToGuests(message, fromPlayer, NET_LINK_RELIABLE);
    }
}

static void HandleInputs(const NetMessage *message, int fromPlayer) {
    const int playerIndex = message->as.inputs.playerIndex;

    if (playerIndex >= f_PlayerCount ||
        playerIndex == f_PlayerIndex ||
        (f_IsHost && playerIndex != fromPlayer)) {
        return;
    }

    for (int i = 0; i < message->as.inputs.count; i++) {
        StorePad((long)message->as.inputs.firstFrame + i, playerIndex, &message->as.inputs.pads[i]);
    }

    if (f_IsHost && !DoNetLinksReachEveryone()) {
        ForwardToGuests(message, fromPlayer, NET_LINK_UNRELIABLE);
    }
}

// --- Checks of the games' states ---

static void NoteDesync(long frame, int playerIndex, uint16_t differences) {
    if (!f_HasDesynced) {
        f_HasDesynced = true;
        f_DesyncFrame = frame;
        f_DesyncPlayer = playerIndex;
        f_DesyncDifferences = differences;
        SDL_Log("Online: player %d's game went its own way by frame %ld", playerIndex + 1, frame);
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
            ForwardToGuests(&message, 0, NET_LINK_RELIABLE);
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

    if (!f_IsActive ||
        frame % NETPLAY_CHECK_FRAMES != 0 ||
        count < 1 ||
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
        else if (f_Links[0] >= 0) {
            NetMessage message = {.type = NET_MESSAGE_STATE};

            message.as.state.playerIndex = (uint8_t)f_PlayerIndex;
            message.as.state.frame = (uint32_t)checks[i].frame;
            message.as.state.count = checks[i].count;
            SDL_memcpy(
                message.as.state.hashes,
                checks[i].hashes[0],
                (size_t)checks[i].count * sizeof(checks[i].hashes[0][0])
            );
            Send(f_Links[0], &message);
        }
    }
}

bool HasNetplayLostRelay(void) {
    return f_HasLostRelay;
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
static void HandleSessionEvent(const NetLinkEvent *event) {
    NetMessage message;
    const int fromPlayer = FindLinkPlayer(event->link);

    switch (event->type) {
        case NET_LINK_CONNECTED:
            if (f_IsHost) {
                Refuse(event->link, NET_REFUSAL_FULL);
            }

            break;
        case NET_LINK_RECEIVED:
            if (fromPlayer < 0 || !Receive(event, &message)) {
                break;
            }

            if (message.type == NET_MESSAGE_INPUT) {
                HandleInput(&message, fromPlayer);
            }
            else if (message.type == NET_MESSAGE_INPUTS) {
                HandleInputs(&message, fromPlayer);
            }
            else if (message.type == NET_MESSAGE_STATE &&
                f_IsHost &&
                message.as.state.playerIndex == fromPlayer &&
                fromPlayer < f_PlayerCount) {
                RecordState(
                    (long)message.as.state.frame,
                    fromPlayer,
                    message.as.state.hashes,
                    message.as.state.count
                );
            }
            else if (message.type == NET_MESSAGE_LEFT &&
                !f_IsHost &&
                fromPlayer == 0 &&
                message.as.left.playerIndex != f_PlayerIndex) {
                NotePlayerLeft(message.as.left.playerIndex);
            }
            else if (message.type == NET_MESSAGE_DESYNC && !f_IsHost) {
                NoteDesync(
                    (long)message.as.desync.frame,
                    message.as.desync.playerIndex,
                    message.as.desync.differences
                );
            }

            break;
        case NET_LINK_CLOSED:
            if (f_IsHost) {
                NotePlayerLeft(fromPlayer);
            }
            else if (fromPlayer == 0) {
                SDL_Log("Online: the host left");
                f_Links[0] = -1;
                for (int i = 0; i < f_PlayerCount; i++) {
                    if (i != f_PlayerIndex) {
                        f_HasLeft[i] = true;
                    }
                }
            }

            break;
        case NET_LINK_RELAY_LOST:
            SDL_Log("Online: lost the relay server");
            f_HasLostRelay = true;
            break;
        case NET_LINK_ROOM_OPENED:
        case NET_LINK_REFUSED:
        case NET_LINK_HOST_AWAY:
            break;
    }
}

static void Service(int timeoutMs) {
    NetLinkEvent event;

    if (!f_HasLinks) {
        return;
    }

    if (PollNetLinks(timeoutMs, &event)) {
        do {
            HandleSessionEvent(&event);
        }
        while (PollNetLinks(0, &event));
    }

    FlushNetLinks();
}

// --- Starting ---

static bool Begin(int playerIndex, int playerCount, int inputDelay, int watchDelay) {
    f_PlayerIndex = playerIndex;
    f_PlayerCount = playerCount;
    f_InputDelay = inputDelay;
    f_WatchDelay = watchDelay;
    f_GolferPlayer = -1;
    f_LocalDelay = inputDelay;
    f_NextLocalFrame = inputDelay;
    SDL_zeroa(f_HasLeft);
    ClearRing();
    for (int i = 0; i < CHECK_SLOTS; i++) {
        f_Checks[i].frame = -1;
    }

    f_PendingCheckCount = 0;
    f_HasDesynced = false;
    f_HasLostRelay = false;
    f_IsActive = true;
    SDL_Log(
        "Online: playing as player %d of %d, with %d frames of input delay",
        playerIndex + 1,
        playerCount,
        inputDelay
    );
    if (watchDelay > 0) {
        SDL_Log(
            "Online: golf mode, with no input delay for the player taking their turn and %d "
            "frames for those watching",
            watchDelay
        );
    }

    return true;
}

// Logs why the session can't start, and keeps it for GetNetplayProblem
SDL_PRINTF_VARARG_FUNC(1) static void Fail(SDL_PRINTF_FORMAT_STRING const char *format, ...) {
    va_list arguments;

    va_start(arguments, format);
    (void)SDL_vsnprintf(f_Problem, sizeof(f_Problem), format, arguments);
    va_end(arguments);
    SDL_Log("Online: %s", f_Problem);
}

// The round trips' variances that the host has heard while waiting, by
// player, as the lobby's round trips are
static int f_LobbyVariances[NET_PLAYER_MAX];

// The input delay that the session would start with now, or -1 while a
// round trip that it needs is unknown
static int ChooseLobbyInputDelay(const NetplayOptions *options, const NetplayLobby *lobby) {
    if (options->inputDelay != NETPLAY_INPUT_DELAY_AUTO) {
        return options->inputDelay;
    }

    for (int i = 0; i < lobby->playerCount; i++) {
        if (lobby->roundTrips[i] < 0) {
            return -1;
        }
    }

    return ChooseInputDelay(lobby->roundTrips, f_LobbyVariances, lobby->playerCount);
}

// Notes the host's own round trip: to the relay, or none, straight
static void NoteHostRoundTrip(NetplayLobby *lobby) {
    int roundTrip = 0;
    int variance = 0;

    if (!DoNetLinksReachEveryone() || GetNetLinkRoundTrip(0, &roundTrip, &variance)) {
        lobby->roundTrips[0] = roundTrip;
        f_LobbyVariances[0] = variance;
    }
}

// Tells each guest who's waiting, and their place, with everyone's round
// trips and the input delay
static void SendLobby(const NetplayOptions *options, NetplayLobby *lobby) {
    lobby->inputDelay = ChooseLobbyInputDelay(options, lobby);
    for (int i = 1; i < lobby->playerCount; i++) {
        NetMessage message = {.type = NET_MESSAGE_LOBBY};

        message.as.lobby.playerIndex = (uint8_t)i;
        message.as.lobby.playerCount = (uint8_t)lobby->playerCount;
        // Unknown, the guests are told the least
        message.as.lobby.inputDelay = (uint8_t)SDL_max(lobby->inputDelay, 0);
        SDL_memcpy(message.as.lobby.names, lobby->names, sizeof(message.as.lobby.names));
        for (int j = 0; j < lobby->playerCount; j++) {
            message.as.lobby.roundTrips[j] = (lobby->roundTrips[j] < 0) ?
                NET_ROUND_TRIP_UNKNOWN :
                (uint16_t)SDL_min(lobby->roundTrips[j], NET_ROUND_TRIP_UNKNOWN - 1);
        }

        Send(f_Links[i], &message);
    }

    FlushNetLinks();
}

// Handles what came while the host gathers its players, with the lobby's
// count the players who have joined; false if the session can't start
static bool HandleGatheringEvent(
    const NetLinkEvent *event,
    const NetplayOptions *options,
    NetplayLobby *lobby
) {
    const int playerIndex = FindLinkPlayer(event->link);
    NetMessage message;

    switch (event->type) {
        case NET_LINK_ROOM_OPENED:
            SDL_Log("Online: the room's code is %s", event->code);
            SDL_strlcpy(f_RoomCode, event->code, sizeof(f_RoomCode));
            SDL_strlcpy(lobby->roomCode, event->code, sizeof(lobby->roomCode));
            lobby->isOpen = true;
            if (!options->isStartChosen) {
                SDL_Log(
                    "Online: waiting for %d more players",
                    options->playerCount - lobby->playerCount
                );
            }

            break;
        case NET_LINK_REFUSED:
            Fail(
                "The relay server can't make a room, as %s.",
                DescribeRelayRefusal(event->refusal)
            );
            return false;
        case NET_LINK_CONNECTED:
        case NET_LINK_HOST_AWAY:
            break;
        case NET_LINK_RECEIVED:
            if (playerIndex >= 0) {
                // A player says hello only once, and then tells its round trip
                if (Receive(event, &message) && message.type == NET_MESSAGE_PING) {
                    lobby->roundTrips[playerIndex] = message.as.ping.roundTrip;
                    f_LobbyVariances[playerIndex] = message.as.ping.variance;
                }
            }
            else if (!Receive(event, &message) ||
                message.type != NET_MESSAGE_HELLO ||
                message.as.hello.magic != NET_MAGIC) {
                Refuse(event->link, NET_REFUSAL_MALFORMED);
            }
            else if (message.as.hello.version != NET_PROTOCOL_VERSION) {
                Refuse(event->link, NET_REFUSAL_VERSION);
            }
            else if (message.as.hello.buildChecksum != f_BuildChecksum) {
                SDL_Log("Online: refused a player with another build of the port");
                Refuse(event->link, NET_REFUSAL_BUILD);
            }
            else if (message.as.hello.romChecksum != f_RomChecksum) {
                SDL_Log("Online: refused a player with another ROM");
                Refuse(event->link, NET_REFUSAL_ROM);
            }
            else if (lobby->playerCount >= options->playerCount) {
                Refuse(event->link, NET_REFUSAL_FULL);
            }
            else {
                f_Links[lobby->playerCount] = event->link;
                lobby->roundTrips[lobby->playerCount] = -1;
                SDL_strlcpy(lobby->names[lobby->playerCount], message.as.hello.name, NET_NAME_SIZE);
                // Two players with one name couldn't be told apart
                MakeNetNameUnique(
                    lobby->names[lobby->playerCount],
                    (const char (*)[NET_NAME_SIZE])lobby->names,
                    lobby->playerCount
                );
                lobby->playerCount++;
                SDL_Log(
                    "Online: player %d joined, as \"%s\"",
                    lobby->playerCount,
                    lobby->names[lobby->playerCount - 1]
                );
                SendLobby(options, lobby);
            }

            break;
        case NET_LINK_RELAY_LOST:
            if (lobby->isOpen) {
                Fail("Lost the connection to the relay server.");
            }
            else {
                Fail("The relay server %s didn't answer.", options->relayAddress);
            }

            return false;
        case NET_LINK_CLOSED:
            // A player who leaves before the start gives up their place
            if (playerIndex > 0) {
                SDL_Log("Online: player %d left before the start", playerIndex + 1);
                for (int i = playerIndex; i + 1 < lobby->playerCount; i++) {
                    f_Links[i] = f_Links[i + 1];
                    lobby->roundTrips[i] = lobby->roundTrips[i + 1];
                    f_LobbyVariances[i] = f_LobbyVariances[i + 1];
                    SDL_memcpy(lobby->names[i], lobby->names[i + 1], NET_NAME_SIZE);
                }

                lobby->playerCount--;
                f_Links[lobby->playerCount] = -1;
                lobby->roundTrips[lobby->playerCount] = -1;
                lobby->names[lobby->playerCount][0] = '\0';
                SendLobby(options, lobby);
            }

            break;
    }

    return true;
}

// The host waits for each guest's hello, gives it the next number, and
// starts everyone once all have come, or when the wait says to. Through a
// relay, it first waits for the room.
static bool AwaitGuests(
    const NetplayOptions *options,
    NetplayWait wait,
    const NetLinkEvent *first
) {
    NetplayLobby lobby = {
        .isHost = true,
        .isOpen = options->relayAddress == NULL,
        .playerCount = 1,
        .playerIndex = 0,
    };
    const Uint64 deadline = SDL_GetTicks() + CONNECT_TIMEOUT_MS;
    Uint64 nextUpdate = 0;
    int inputDelay;
    int watchDelay;

    for (int i = 0; i < NET_PLAYER_MAX; i++) {
        lobby.roundTrips[i] = -1;
        f_LobbyVariances[i] = 0;
    }

    SDL_strlcpy(lobby.names[0], f_LocalName, NET_NAME_SIZE);

    NoteHostRoundTrip(&lobby);
    lobby.inputDelay = ChooseLobbyInputDelay(options, &lobby);

    if (lobby.isOpen && !options->isStartChosen) {
        SDL_Log("Online: waiting for %d more players", options->playerCount - lobby.playerCount);
    }

    // Coming back to a room, what made this game its host
    if (first != NULL && !HandleGatheringEvent(first, options, &lobby)) {
        return false;
    }

    while (options->isStartChosen || lobby.playerCount < options->playerCount) {
        const NetplayWaitAnswer answer = wait(&lobby);
        NetLinkEvent event;

        if (answer == NETPLAY_WAIT_STOP) {
            return false;
        }

        if (answer == NETPLAY_WAIT_START && options->isStartChosen && lobby.playerCount > 1) {
            break;
        }

        // The relay makes the room at once, if it's there
        if (!lobby.isOpen && SDL_GetTicks() > deadline) {
            Fail("The relay server %s didn't answer.", options->relayAddress);
            return false;
        }

        if (PollNetLinks(options->waitMs, &event)) {
            do {
                if (!HandleGatheringEvent(&event, options, &lobby)) {
                    return false;
                }
            }
            while (PollNetLinks(0, &event));
        }

        if (lobby.isOpen && SDL_GetTicks() >= nextUpdate) {
            NoteHostRoundTrip(&lobby);
            SendLobby(options, &lobby);
            nextUpdate = SDL_GetTicks() + LOBBY_UPDATE_MS;
        }
    }

    // To choose the input delay, every round trip must be known, which
    // comes soon after each player joins
    if (options->inputDelay == NETPLAY_INPUT_DELAY_AUTO) {
        const Uint64 end = SDL_GetTicks() + ROUND_TRIP_WAIT_MS;

        while (ChooseLobbyInputDelay(options, &lobby) < 0 && SDL_GetTicks() < end) {
            NetLinkEvent event;

            if (wait(&lobby) == NETPLAY_WAIT_STOP) {
                return false;
            }

            if (PollNetLinks(SDL_max(options->waitMs, 1), &event)) {
                do {
                    if (!HandleGatheringEvent(&event, options, &lobby)) {
                        return false;
                    }
                }
                while (PollNetLinks(0, &event));
            }
        }
    }

    // A round trip still unknown counts as the host's
    NoteHostRoundTrip(&lobby);
    for (int i = 0; i < lobby.playerCount; i++) {
        if (lobby.roundTrips[i] < 0) {
            lobby.roundTrips[i] = lobby.roundTrips[0];
        }
    }

    inputDelay = ChooseLobbyInputDelay(options, &lobby);
    watchDelay = options->isGolfMode ? ChooseWatchDelay(inputDelay) : 0;
    if (options->inputDelay == NETPLAY_INPUT_DELAY_AUTO) {
        SDL_Log("Online: chose an input delay of %d frames for the round trips", inputDelay);
        for (int i = 0; i < lobby.playerCount; i++) {
            SDL_Log(
                "Online: player %d's round trip %d ms, varying %d ms",
                i + 1,
                lobby.roundTrips[i],
                f_LobbyVariances[i]
            );
        }
    }

    // Whoever connected without joining is too late
    for (int link = 1; link < NET_LINK_MAX; link++) {
        if (FindLinkPlayer(link) < 0) {
            Refuse(link, NET_REFUSAL_FULL);
        }
    }

    // Everyone hears who plays, as they'll be told who leaves
    SendLobby(options, &lobby);
    SDL_memcpy(f_Names, lobby.names, sizeof(f_Names));
    SDL_memcpy(f_Golfers, options->golfers, sizeof(f_Golfers));
    for (int i = 1; i < lobby.playerCount; i++) {
        NetMessage golfers = {.type = NET_MESSAGE_GOLFERS};

        SDL_memcpy(golfers.as.golfers.golfers, f_Golfers, sizeof(f_Golfers));
        Send(f_Links[i], &golfers);
    }

    for (int i = 1; i < lobby.playerCount; i++) {
        NetMessage save = {.type = NET_MESSAGE_SAVE};
        NetMessage start = {.type = NET_MESSAGE_START};

        // The save comes first, and the start after it, in order
        save.as.save.bytes = f_Save;
        save.as.save.size = f_SaveSize;
        Send(f_Links[i], &save);

        start.as.start.playerIndex = (uint8_t)i;
        start.as.start.playerCount = (uint8_t)lobby.playerCount;
        start.as.start.inputDelay = (uint8_t)inputDelay;
        start.as.start.gameOptions = options->gameOptions;
        start.as.start.watchDelay = (uint8_t)watchDelay;
        Send(f_Links[i], &start);
    }

    FlushNetLinks();
    f_GameOptions = options->gameOptions;
    return Begin(0, lobby.playerCount, inputDelay, watchDelay);
}

// Splits "name:port" into the name and the port, which defaults
static bool ParseAddress(
    const char *text,
    uint16_t defaultPort,
    char *name,
    size_t nameSize,
    uint16_t *port
) {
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

// Checks a host's options, and keeps its save, for a game that hosts, or
// may come to; false if it can't
static bool PrepareHosting(const NetplayOptions *options) {
    if (options->playerCount < 1 || options->playerCount > NET_PLAYER_MAX) {
        Fail("A session has 1 to %d players.", NET_PLAYER_MAX);
        return false;
    }

    if ((options->inputDelay < 0 && options->inputDelay != NETPLAY_INPUT_DELAY_AUTO) ||
        options->inputDelay > NET_INPUT_DELAY_MAX) {
        Fail("The input delay is 0 to %d frames.", NET_INPUT_DELAY_MAX);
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

    return true;
}

static bool Host(const NetplayOptions *options, NetplayWait wait) {
    if (!PrepareHosting(options)) {
        return false;
    }

    if (options->relayAddress != NULL) {
        char name[256];
        uint16_t port;

        if (!ParseAddress(options->relayAddress, RELAY_DEFAULT_PORT, name, sizeof(name), &port)) {
            Fail("Can't read the relay server's address %s.", options->relayAddress);
            return false;
        }

        if (!OpenRelayRoom(name, port)) {
            Fail("Can't find the relay server %s.", name);
            return false;
        }

        SDL_Log("Online: asking the relay server %s:%u for a room", name, port);
    }
    else {
        if (!ListenForNetLinks(options->port)) {
            Fail("Can't host on port %u. Is another program using it?", options->port);
            return false;
        }

        SDL_Log("Online: hosting on port %u", options->port);
    }

    f_IsHost = true;
    return AwaitGuests(options, wait, NULL);
}

// Connects to the host, or to the relay and the host's room; false if the
// address can't be read or found
static bool ConnectToHost(const NetplayOptions *options) {
    const bool isRelay = options->relayAddress != NULL;
    const char *address = isRelay ? options->relayAddress : options->joinAddress;
    const uint16_t defaultPort = isRelay ? RELAY_DEFAULT_PORT : options->port;
    char name[256];
    uint16_t port;

    if (!ParseAddress(address, defaultPort, name, sizeof(name), &port)) {
        Fail("Can't read the address %s.", address);
        return false;
    }

    if (isRelay) {
        if (!JoinRelayRoom(name, port, options->roomCode)) {
            Fail("Can't find the relay server %s.", name);
            return false;
        }

        SDL_Log("Online: joining room %s on the relay server %s:%u", options->roomCode, name, port);
    }
    else {
        if (!ConnectNetLink(name, port)) {
            Fail("Can't find %s. Check the address.", name);
            return false;
        }

        SDL_Log("Online: joining %s:%u", name, port);
    }

    return true;
}

// How a guest's wait to start goes
typedef enum Joining {
    JOINING_ON,
    JOINING_FAILED,
    JOINING_STARTED,
} Joining;

// Says why the host didn't answer
static void FailUnanswered(const NetplayOptions *options) {
    if (options->relayAddress != NULL) {
        Fail("The relay server %s didn't answer.", options->relayAddress);
    }
    else {
        Fail(
            "%s didn't answer. Check the address, and that the host is waiting with its port "
            "forwarded.",
            options->joinAddress
        );
    }
}

// Handles what came while a guest waits to start, with the lobby's isOpen
// whether it's reached the host
static Joining HandleJoiningEvent(
    const NetLinkEvent *event,
    const NetplayOptions *options,
    NetplayLobby *lobby,
    bool *hasSave
) {
    NetMessage message;

    switch (event->type) {
        case NET_LINK_CONNECTED: {
            NetMessage hello = {.type = NET_MESSAGE_HELLO};

            lobby->isOpen = true;
            lobby->isWaitingForHost = false;
            f_Links[0] = 0;
            hello.as.hello.magic = NET_MAGIC;
            hello.as.hello.version = NET_PROTOCOL_VERSION;
            hello.as.hello.romChecksum = f_RomChecksum;
            hello.as.hello.buildChecksum = f_BuildChecksum;
            SDL_strlcpy(hello.as.hello.name, f_LocalName, NET_NAME_SIZE);
            Send(0, &hello);
            FlushNetLinks();
            SDL_Log("Online: connected; waiting for the host to start");
            break;
        }
        case NET_LINK_RECEIVED:
            if (!Receive(event, &message)) {
                break;
            }

            if (message.type == NET_MESSAGE_REFUSE) {
                Fail(
                    "The host refused to let this game join, as %s.",
                    DescribeNetRefusal(message.as.refuse.reason)
                );
                return JOINING_FAILED;
            }

            if (message.type == NET_MESSAGE_LOBBY) {
                lobby->playerCount = message.as.lobby.playerCount;
                lobby->playerIndex = message.as.lobby.playerIndex;
                lobby->inputDelay = message.as.lobby.inputDelay;
                SDL_memcpy(lobby->names, message.as.lobby.names, sizeof(lobby->names));
                for (int i = 0; i < NET_PLAYER_MAX; i++) {
                    const uint16_t roundTrip = message.as.lobby.roundTrips[i];

                    lobby->roundTrips[i] = (roundTrip == NET_ROUND_TRIP_UNKNOWN) ? -1 : roundTrip;
                }
            }
            else if (message.type == NET_MESSAGE_GOLFERS) {
                SDL_memcpy(f_Golfers, message.as.golfers.golfers, sizeof(f_Golfers));
            }
            else if (message.type == NET_MESSAGE_SAVE) {
                f_SaveSize = message.as.save.size;
                if (f_SaveSize != 0) {
                    SDL_memcpy(f_Save, message.as.save.bytes, f_SaveSize);
                }

                *hasSave = true;
            }
            else if (message.type == NET_MESSAGE_START &&
                message.as.start.playerIndex > 0 &&
                *hasSave) {
                SDL_memcpy(f_Names, lobby->names, sizeof(f_Names));
                f_GameOptions = message.as.start.gameOptions;
                (void)Begin(
                    message.as.start.playerIndex,
                    message.as.start.playerCount,
                    message.as.start.inputDelay,
                    message.as.start.watchDelay
                );
                return JOINING_STARTED;
            }

            break;
        case NET_LINK_REFUSED:
            Fail("Can't join, as %s.", DescribeRelayRefusal(event->refusal));
            return JOINING_FAILED;
        case NET_LINK_CLOSED:
            f_Links[0] = -1;
            if (lobby->isWaitingForHost) {
                Fail("The room has closed, as its host didn't come back.");
            }
            else if (lobby->isOpen) {
                Fail("The host closed the connection.");
            }
            else {
                FailUnanswered(options);
            }

            return JOINING_FAILED;
        case NET_LINK_HOST_AWAY:
            SDL_Log("Online: in the room, waiting for its host");
            lobby->isWaitingForHost = true;
            break;
        case NET_LINK_ROOM_OPENED:
        case NET_LINK_RELAY_LOST:
            break;
    }

    return JOINING_ON;
}

// For a guest: tells the host its round trip, to the relay or the host
static void SendPing(void) {
    NetMessage message = {.type = NET_MESSAGE_PING};
    int roundTrip;
    int variance;

    if (GetNetLinkRoundTrip(0, &roundTrip, &variance)) {
        message.as.ping.roundTrip = (uint16_t)SDL_min(roundTrip, NET_ROUND_TRIP_UNKNOWN - 1);
        message.as.ping.variance = (uint16_t)SDL_min(variance, NET_ROUND_TRIP_UNKNOWN - 1);
        Send(0, &message);
        FlushNetLinks();
    }
}

// A guest waits to connect, says hello, and waits for the start
// A guest, connecting, waits to be in, says hello, and waits for the start;
// coming back to a room, the event that let it in comes first
static bool AwaitStart(const NetplayOptions *options, NetplayWait wait, const NetLinkEvent *first) {
    NetplayLobby lobby = {.isHost = false, .inputDelay = -1};
    Uint64 deadline;
    Uint64 nextPing = 0;
    bool hasSave = false;

    for (int i = 0; i < NET_PLAYER_MAX; i++) {
        lobby.roundTrips[i] = -1;
    }

    if (first != NULL) {
        const Joining joining = HandleJoiningEvent(first, options, &lobby, &hasSave);

        if (joining != JOINING_ON) {
            return joining == JOINING_STARTED;
        }
    }

    deadline = SDL_GetTicks() + CONNECT_TIMEOUT_MS;
    while (true) {
        NetLinkEvent event;

        if (wait(&lobby) == NETPLAY_WAIT_STOP) {
            return false;
        }

        // A guest in a room that waits for its host waits as long as the
        // relay holds the room
        if (!lobby.isOpen && !lobby.isWaitingForHost && SDL_GetTicks() > deadline) {
            FailUnanswered(options);
            return false;
        }

        if (lobby.isOpen && SDL_GetTicks() >= nextPing) {
            SendPing();
            nextPing = SDL_GetTicks() + LOBBY_UPDATE_MS;
        }

        if (!PollNetLinks(options->waitMs, &event)) {
            continue;
        }

        do {
            const Joining joining = HandleJoiningEvent(&event, options, &lobby, &hasSave);

            if (joining != JOINING_ON) {
                return joining == JOINING_STARTED;
            }
        }
        while (PollNetLinks(0, &event));
    }
}

// A guest waits to connect, says hello, and waits for the start
static bool Join(const NetplayOptions *options, NetplayWait wait) {
    if (options->relayAddress != NULL) {
        SDL_strlcpy(f_RoomCode, options->roomCode, sizeof(f_RoomCode));
    }

    return ConnectToHost(options) && AwaitStart(options, wait, NULL);
}

// A game that was in a relay's room comes back to it, ready to host, and
// goes on as the host or a guest, as the relay says
static bool Return(const NetplayOptions *options, NetplayWait wait) {
    NetplayLobby lobby = {.isReturning = true, .inputDelay = -1};
    char name[256];
    uint16_t port;
    Uint64 deadline;

    for (int i = 0; i < NET_PLAYER_MAX; i++) {
        lobby.roundTrips[i] = -1;
    }

    if (!PrepareHosting(options)) {
        return false;
    }

    if (!ParseAddress(options->relayAddress, RELAY_DEFAULT_PORT, name, sizeof(name), &port)) {
        Fail("Can't read the relay server's address %s.", options->relayAddress);
        return false;
    }

    if (!ReturnToRelayRoom(name, port, options->roomCode, options->roomToken)) {
        Fail("Can't find the relay server %s.", name);
        return false;
    }

    SDL_Log(
        "Online: coming back to room %s on the relay server %s:%u",
        options->roomCode,
        name,
        port
    );
    SDL_strlcpy(f_RoomCode, options->roomCode, sizeof(f_RoomCode));
    deadline = SDL_GetTicks() + CONNECT_TIMEOUT_MS;
    while (true) {
        NetLinkEvent event;

        if (wait(&lobby) == NETPLAY_WAIT_STOP) {
            return false;
        }

        if (!lobby.isWaitingForHost && SDL_GetTicks() > deadline) {
            FailUnanswered(options);
            return false;
        }

        if (!PollNetLinks(options->waitMs, &event)) {
            continue;
        }

        switch (event.type) {
            case NET_LINK_ROOM_OPENED:
                SDL_Log("Online: back as the room's host");
                f_IsHost = true;
                return AwaitGuests(options, wait, &event);
            case NET_LINK_CONNECTED:
                SDL_Log("Online: back as a guest");
                return AwaitStart(options, wait, &event);
            case NET_LINK_HOST_AWAY:
                SDL_Log("Online: back in the room, waiting for its host");
                lobby.isWaitingForHost = true;
                break;
            case NET_LINK_REFUSED:
                Fail("Can't come back to the room, as %s.", DescribeRelayRefusal(event.refusal));
                return false;
            case NET_LINK_CLOSED:
            case NET_LINK_RELAY_LOST:
                if (lobby.isWaitingForHost) {
                    Fail("The room has closed, as its host didn't come back.");
                }
                else {
                    FailUnanswered(options);
                }

                return false;
            case NET_LINK_RECEIVED:
                break;
        }
    }
}

bool StartNetplay(const NetplayOptions *options, NetplayWait wait) {
    bool isStarted;

    f_Problem[0] = '\0';
    f_Lock = SDL_CreateMutex();
    f_Save = SDL_malloc(NET_SAVE_SIZE_MAX);
    if (f_Lock == NULL || f_Save == NULL) {
        SDL_DestroyMutex(f_Lock);
        f_Lock = NULL;
        SDL_free(f_Save);
        f_Save = NULL;
        return false;
    }

    if (!StartNetLinks()) {
        Fail("Can't start the network.");
        StopNetplay();
        return false;
    }

    f_HasLinks = true;
    f_RomChecksum = options->romChecksum;
    f_BuildChecksum = options->buildChecksum;
    CleanNetName((options->playerName != NULL) ? options->playerName : "", f_LocalName);
    SDL_zeroa(f_Names);
    f_SaveSize = 0;
    ClearLinks();
    f_IsHost = false;
    f_RoomCode[0] = '\0';
    if (options->roomCode != NULL && options->roomToken != 0 && options->relayAddress != NULL) {
        isStarted = Return(options, wait);
    }
    else if (options->joinAddress != NULL || options->roomCode != NULL) {
        isStarted = Join(options, wait);
    }
    else {
        isStarted = Host(options, wait);
    }
    if (!isStarted) {
        StopNetplay();
    }

    return isStarted;
}

void StopNetplay(void) {
    if (f_HasLinks) {
        StopNetLinks();
        f_HasLinks = false;
    }

    ClearLinks();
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

bool GetNetplayRoom(char code[RELAY_CODE_LENGTH + 1], uint64_t *token) {
    *token = GetRelayRoomToken();
    if (f_RoomCode[0] == '\0' || *token == 0) {
        return false;
    }

    SDL_strlcpy(code, f_RoomCode, RELAY_CODE_LENGTH + 1);
    return true;
}

void SetNetplayReturning(bool isReturning) {
    if (f_HasLinks) {
        SetNetLinksReturning(isReturning);
    }
}

bool IsNetplayActive(void) {
    return f_IsActive;
}

int GetNetplayPlayerIndex(void) {
    return f_PlayerIndex;
}

int GetNetplayPlayerCount(void) {
    return f_PlayerCount;
}

const char *GetNetplayPlayerName(int playerIndex) {
    return (playerIndex >= 0 && playerIndex < NET_PLAYER_MAX) ? f_Names[playerIndex] : "";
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

void SetNetplayGolfer(int playerIndex) {
    f_GolferPlayer = (playerIndex >= 0 && playerIndex < f_PlayerCount) ? playerIndex : -1;
}

bool IsNetplayWatching(void) {
    return f_WatchDelay > 0 && f_GolferPlayer >= 0 && f_GolferPlayer != f_PlayerIndex;
}

// In golf mode, the player taking their turn plays with no delay, and those
// watching with enough that they never keep that player waiting; otherwise,
// and in the menus, everyone has the session's
static int ChooseLocalDelay(void) {
    if (f_WatchDelay == 0 || f_GolferPlayer < 0) {
        return f_InputDelay;
    }

    return (f_GolferPlayer == f_PlayerIndex) ? 0 : f_WatchDelay;
}

NetplayFrame PrepareNetplayFrame(long nextFrame, TakeLocalPad take) {
    const int delay = ChooseLocalDelay();
    bool isSent = false;
    int missing;

    // A longer delay sends the frames that it skips ahead to with the
    // controller as it is now; a shorter one sends nothing until the frames
    // already sent have been played
    if (delay != f_LocalDelay) {
        SDL_Log(
            "Online: input delay of %d frames from frame %ld%s",
            delay,
            nextFrame,
            (f_GolferPlayer == f_PlayerIndex) ? ", taking a turn" :
                (f_GolferPlayer >= 0)         ? ", watching" :
                                                ""
        );
        f_LocalDelay = delay;
    }

    while (f_NextLocalFrame <= nextFrame + delay) {
        NetPad pad;

        take(f_NextLocalFrame, &pad);
        StorePad(f_NextLocalFrame, f_PlayerIndex, &pad);
        SendLocalInput(f_NextLocalFrame, &pad);
        f_NextLocalFrame++;
        isSent = true;
    }

    if (isSent) {
        SendRecentLocalInputs();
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

void GetNetplayGolfers(NetGolfer golfers[NET_GOLFER_COUNT]) {
    SDL_memcpy(golfers, f_Golfers, sizeof(f_Golfers));
}

uint32_t GetNetplayGameOptions(void) {
    return f_GameOptions;
}

const uint8_t *GetNetplaySave(uint32_t *size) {
    *size = f_SaveSize;
    return (f_SaveSize != 0) ? f_Save : NULL;
}

void WaitForNetplay(int timeoutMs) {
    Service(timeoutMs);
}
