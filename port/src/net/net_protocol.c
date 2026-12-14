#include "net_protocol.h"

#include <string.h>

#define HELLO_SIZE 15
#define START_SIZE 9
#define INPUT_SIZE 10
#define REFUSE_SIZE 2
#define SAVE_HEADER_SIZE 5
#define STATE_HEADER_SIZE 7
#define HASH_SIZE 8
#define DESYNC_SIZE 8
#define LOBBY_HEADER_SIZE 4
#define PING_SIZE 5
#define LEFT_SIZE 2
#define GOLFER_FIXED_SIZE 9
#define INPUTS_HEADER_SIZE 7
#define PAD_SIZE 4

static void Put16(uint8_t *bytes, uint16_t value) {
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

static void Put32(uint8_t *bytes, uint32_t value) {
    Put16(bytes, (uint16_t)value);
    Put16(bytes + 2, (uint16_t)(value >> 16));
}

static void Put64(uint8_t *bytes, uint64_t value) {
    Put32(bytes, (uint32_t)value);
    Put32(bytes + 4, (uint32_t)(value >> 32));
}

static uint16_t Get16(const uint8_t *bytes) {
    return (uint16_t)(bytes[0] | (bytes[1] << 8));
}

static uint32_t Get32(const uint8_t *bytes) {
    return Get16(bytes) | ((uint32_t)Get16(bytes + 2) << 16);
}

static uint64_t Get64(const uint8_t *bytes) {
    return Get32(bytes) | ((uint64_t)Get32(bytes + 4) << 32);
}

static bool IsNameCharacter(uint8_t character) {
    return character >= 0x20 && character <= 0x7E;
}

// Writes a name as its length and its bytes, and gives the bytes written
static size_t PutName(uint8_t *bytes, const char *name) {
    size_t length = strlen(name);

    if (length > NET_NAME_MAX) {
        length = NET_NAME_MAX;
    }

    bytes[0] = (uint8_t)length;
    memcpy(bytes + 1, name, length);
    return 1 + length;
}

// Reads a name of printable ASCII from what's left of a message, and gives
// the bytes read, or 0 if they aren't a name
static size_t GetName(const uint8_t *bytes, size_t left, char *name) {
    size_t length;

    if (left < 1) {
        return 0;
    }

    length = bytes[0];
    if (length > NET_NAME_MAX || left < 1 + length) {
        return 0;
    }

    for (size_t i = 0; i < length; i++) {
        if (!IsNameCharacter(bytes[1 + i])) {
            return 0;
        }
    }

    memcpy(name, bytes + 1, length);
    name[length] = '\0';
    return 1 + length;
}

void CleanNetName(const char *name, char clean[NET_NAME_SIZE]) {
    size_t start = 0;
    size_t length = 0;

    while (name[start] == ' ') {
        start++;
    }

    for (size_t i = start; name[i] != '\0' && length < NET_NAME_MAX; i++) {
        const uint8_t character = (uint8_t)name[i];

        // A character of several bytes in UTF-8 becomes one '?'
        if (character >= 0x80 && character < 0xC0) {
            continue;
        }

        clean[length++] = IsNameCharacter(character) ? (char)character : '?';
    }

    while (length > 0 && clean[length - 1] == ' ') {
        length--;
    }

    clean[length] = '\0';
}

size_t EncodeNetMessage(const NetMessage *message, uint8_t *bytes) {
    bytes[0] = (uint8_t)message->type;
    switch (message->type) {
        case NET_MESSAGE_HELLO:
            Put32(bytes + 1, message->as.hello.magic);
            Put16(bytes + 5, message->as.hello.version);
            Put32(bytes + 7, message->as.hello.romChecksum);
            Put32(bytes + 11, message->as.hello.buildChecksum);
            return HELLO_SIZE + PutName(bytes + HELLO_SIZE, message->as.hello.name);
        case NET_MESSAGE_START:
            bytes[1] = message->as.start.playerIndex;
            bytes[2] = message->as.start.playerCount;
            bytes[3] = message->as.start.inputDelay;
            Put32(bytes + 4, message->as.start.gameOptions);
            bytes[8] = message->as.start.watchDelay;
            return START_SIZE;
        case NET_MESSAGE_INPUT:
            bytes[1] = message->as.input.playerIndex;
            Put32(bytes + 2, message->as.input.frame);
            Put16(bytes + 6, message->as.input.pad.buttons);
            bytes[8] = (uint8_t)message->as.input.pad.stickX;
            bytes[9] = (uint8_t)message->as.input.pad.stickY;
            return INPUT_SIZE;
        case NET_MESSAGE_REFUSE:
            bytes[1] = message->as.refuse.reason;
            return REFUSE_SIZE;
        case NET_MESSAGE_SAVE:
            if (message->as.save.size > NET_SAVE_SIZE_MAX) {
                return 0;
            }

            Put32(bytes + 1, message->as.save.size);
            if (message->as.save.size != 0) {
                memcpy(bytes + SAVE_HEADER_SIZE, message->as.save.bytes, message->as.save.size);
            }

            return SAVE_HEADER_SIZE + message->as.save.size;
        case NET_MESSAGE_STATE: {
            int i;

            if (message->as.state.count > NET_STATE_HASH_MAX) {
                return 0;
            }

            bytes[1] = message->as.state.playerIndex;
            Put32(bytes + 2, message->as.state.frame);
            bytes[6] = message->as.state.count;
            for (i = 0; i < message->as.state.count; i++) {
                Put64(bytes + STATE_HEADER_SIZE + (i * HASH_SIZE), message->as.state.hashes[i]);
            }

            return STATE_HEADER_SIZE + ((size_t)message->as.state.count * HASH_SIZE);
        }
        case NET_MESSAGE_DESYNC:
            Put32(bytes + 1, message->as.desync.frame);
            bytes[5] = message->as.desync.playerIndex;
            Put16(bytes + 6, message->as.desync.differences);
            return DESYNC_SIZE;
        case NET_MESSAGE_INPUTS: {
            const uint8_t count = message->as.inputs.count;

            if (count == 0 || count > NET_INPUT_BATCH_MAX) {
                return 0;
            }

            bytes[1] = message->as.inputs.playerIndex;
            Put32(bytes + 2, message->as.inputs.firstFrame);
            bytes[6] = count;
            for (int i = 0; i < count; i++) {
                uint8_t *pad = bytes + INPUTS_HEADER_SIZE + (i * PAD_SIZE);

                Put16(pad, message->as.inputs.pads[i].buttons);
                pad[2] = (uint8_t)message->as.inputs.pads[i].stickX;
                pad[3] = (uint8_t)message->as.inputs.pads[i].stickY;
            }

            return INPUTS_HEADER_SIZE + ((size_t)count * PAD_SIZE);
        }
        case NET_MESSAGE_LOBBY: {
            const uint8_t count = message->as.lobby.playerCount;

            if (count == 0 || count > NET_PLAYER_MAX) {
                return 0;
            }

            bytes[1] = message->as.lobby.playerIndex;
            bytes[2] = count;
            bytes[3] = message->as.lobby.inputDelay;
            {
                size_t size = LOBBY_HEADER_SIZE;

                for (int i = 0; i < count; i++) {
                    Put16(bytes + size, message->as.lobby.roundTrips[i]);
                    size += 2;
                    size += PutName(bytes + size, message->as.lobby.names[i]);
                }

                return size;
            }
        }
        case NET_MESSAGE_LEFT:
            bytes[1] = message->as.left.playerIndex;
            return LEFT_SIZE;
        case NET_MESSAGE_GOLFERS: {
            size_t size = 1;

            for (int i = 0; i < NET_GOLFER_COUNT; i++) {
                const NetGolfer *golfer = &message->as.golfers.golfers[i];
                // Within the name's room alone: one with no NUL there, too
                // long, isn't sent
                const char *end = memchr(golfer->name, '\0', sizeof(golfer->name));
                const size_t length = (end != NULL) ? (size_t)(end - golfer->name) : 0;

                if (end == NULL) {
                    return 0;
                }

                bytes[size] = (uint8_t)length;
                memcpy(bytes + size + 1, golfer->name, length);
                size += 1 + length;
                bytes[size] = golfer->body;
                bytes[size + 1] = golfer->isLefty;
                bytes[size + 2] = golfer->clubs;
                Put16(bytes + size + 3, golfer->drive);
                bytes[size + 5] = (uint8_t)golfer->launch;
                bytes[size + 6] = (uint8_t)golfer->spin;
                bytes[size + 7] = (uint8_t)golfer->lie;
                bytes[size + 8] = (uint8_t)golfer->mishit;
                size += GOLFER_FIXED_SIZE;
            }

            return size;
        }
        case NET_MESSAGE_PING:
            Put16(bytes + 1, message->as.ping.roundTrip);
            Put16(bytes + 3, message->as.ping.variance);
            return PING_SIZE;
    }

    return 0;
}

bool DecodeNetMessage(const uint8_t *bytes, size_t length, NetMessage *message) {
    if (length == 0) {
        return false;
    }

    message->type = (NetMessageType)bytes[0];
    switch (message->type) {
        case NET_MESSAGE_HELLO: {
            size_t nameSize;

            // The fields that every version's hello starts with, so that a
            // host can tell another version's, whatever follows
            if (length < HELLO_SIZE) {
                return false;
            }

            message->as.hello.magic = Get32(bytes + 1);
            message->as.hello.version = Get16(bytes + 5);
            message->as.hello.romChecksum = Get32(bytes + 7);
            message->as.hello.buildChecksum = Get32(bytes + 11);
            message->as.hello.name[0] = '\0';
            if (message->as.hello.version != NET_PROTOCOL_VERSION) {
                return true;
            }

            nameSize = GetName(bytes + HELLO_SIZE, length - HELLO_SIZE, message->as.hello.name);
            return nameSize != 0 && length == HELLO_SIZE + nameSize;
        }
        case NET_MESSAGE_START:
            if (length != START_SIZE) {
                return false;
            }

            message->as.start.playerIndex = bytes[1];
            message->as.start.playerCount = bytes[2];
            message->as.start.inputDelay = bytes[3];
            message->as.start.gameOptions = Get32(bytes + 4);
            message->as.start.watchDelay = bytes[8];
            return message->as.start.playerCount >= 1 &&
                message->as.start.playerCount <= NET_PLAYER_MAX &&
                message->as.start.playerIndex < message->as.start.playerCount &&
                message->as.start.inputDelay <= NET_INPUT_DELAY_MAX &&
                message->as.start.watchDelay <= NET_INPUT_DELAY_MAX;
        case NET_MESSAGE_INPUT:
            if (length != INPUT_SIZE) {
                return false;
            }

            message->as.input.playerIndex = bytes[1];
            message->as.input.frame = Get32(bytes + 2);
            message->as.input.pad.buttons = Get16(bytes + 6);
            message->as.input.pad.stickX = (int8_t)bytes[8];
            message->as.input.pad.stickY = (int8_t)bytes[9];
            return message->as.input.playerIndex < NET_PLAYER_MAX;
        case NET_MESSAGE_REFUSE:
            if (length != REFUSE_SIZE) {
                return false;
            }

            message->as.refuse.reason = bytes[1];
            return true;
        case NET_MESSAGE_SAVE:
            if (length < SAVE_HEADER_SIZE) {
                return false;
            }

            message->as.save.size = Get32(bytes + 1);
            message->as.save.bytes = bytes + SAVE_HEADER_SIZE;
            return message->as.save.size <= NET_SAVE_SIZE_MAX &&
                length == SAVE_HEADER_SIZE + (size_t)message->as.save.size;
        case NET_MESSAGE_STATE: {
            int i;

            if (length < STATE_HEADER_SIZE) {
                return false;
            }

            message->as.state.playerIndex = bytes[1];
            message->as.state.frame = Get32(bytes + 2);
            message->as.state.count = bytes[6];
            if (message->as.state.playerIndex >= NET_PLAYER_MAX ||
                message->as.state.count == 0 ||
                message->as.state.count > NET_STATE_HASH_MAX ||
                length != STATE_HEADER_SIZE + ((size_t)message->as.state.count * HASH_SIZE)) {
                return false;
            }

            for (i = 0; i < message->as.state.count; i++) {
                message->as.state.hashes[i] = Get64(bytes + STATE_HEADER_SIZE + (i * HASH_SIZE));
            }

            return true;
        }
        case NET_MESSAGE_DESYNC:
            if (length != DESYNC_SIZE) {
                return false;
            }

            message->as.desync.frame = Get32(bytes + 1);
            message->as.desync.playerIndex = bytes[5];
            message->as.desync.differences = Get16(bytes + 6);
            return message->as.desync.playerIndex < NET_PLAYER_MAX;
        case NET_MESSAGE_INPUTS: {
            uint8_t count;

            if (length < INPUTS_HEADER_SIZE) {
                return false;
            }

            count = bytes[6];
            if (bytes[1] >= NET_PLAYER_MAX ||
                count == 0 ||
                count > NET_INPUT_BATCH_MAX ||
                length != INPUTS_HEADER_SIZE + ((size_t)count * PAD_SIZE)) {
                return false;
            }

            message->as.inputs.playerIndex = bytes[1];
            message->as.inputs.firstFrame = Get32(bytes + 2);
            message->as.inputs.count = count;
            for (int i = 0; i < count; i++) {
                const uint8_t *pad = bytes + INPUTS_HEADER_SIZE + (i * PAD_SIZE);

                message->as.inputs.pads[i].buttons = Get16(pad);
                message->as.inputs.pads[i].stickX = (int8_t)pad[2];
                message->as.inputs.pads[i].stickY = (int8_t)pad[3];
            }

            return true;
        }
        case NET_MESSAGE_LOBBY: {
            uint8_t count;

            if (length < LOBBY_HEADER_SIZE) {
                return false;
            }

            count = bytes[2];
            if (count == 0 ||
                count > NET_PLAYER_MAX ||
                bytes[1] >= count ||
                bytes[3] > NET_INPUT_DELAY_MAX) {
                return false;
            }

            message->as.lobby.playerIndex = bytes[1];
            message->as.lobby.playerCount = count;
            message->as.lobby.inputDelay = bytes[3];
            {
                size_t at = LOBBY_HEADER_SIZE;

                for (int i = 0; i < NET_PLAYER_MAX; i++) {
                    size_t nameSize;

                    message->as.lobby.roundTrips[i] = NET_ROUND_TRIP_UNKNOWN;
                    message->as.lobby.names[i][0] = '\0';
                    if (i >= count) {
                        continue;
                    }

                    if (length < at + 2) {
                        return false;
                    }

                    message->as.lobby.roundTrips[i] = Get16(bytes + at);
                    at += 2;
                    nameSize = GetName(bytes + at, length - at, message->as.lobby.names[i]);
                    if (nameSize == 0) {
                        return false;
                    }

                    at += nameSize;
                }

                return at == length;
            }
        }
        case NET_MESSAGE_GOLFERS: {
            size_t at = 1;

            for (int i = 0; i < NET_GOLFER_COUNT; i++) {
                NetGolfer *golfer = &message->as.golfers.golfers[i];
                size_t nameLength;

                if (at >= length || bytes[at] > NET_GOLFER_NAME_MAX) {
                    return false;
                }

                nameLength = bytes[at];
                if (at + 1 + nameLength + GOLFER_FIXED_SIZE > length) {
                    return false;
                }

                for (size_t j = 0; j < nameLength; j++) {
                    if (!IsNameCharacter(bytes[at + 1 + j])) {
                        return false;
                    }
                }

                memcpy(golfer->name, bytes + at + 1, nameLength);
                golfer->name[nameLength] = '\0';
                at += 1 + nameLength;
                golfer->body = bytes[at];
                golfer->isLefty = bytes[at + 1];
                golfer->clubs = bytes[at + 2];
                golfer->drive = Get16(bytes + at + 3);
                golfer->launch = (int8_t)bytes[at + 5];
                golfer->spin = (int8_t)bytes[at + 6];
                golfer->lie = (int8_t)bytes[at + 7];
                golfer->mishit = (int8_t)bytes[at + 8];
                at += GOLFER_FIXED_SIZE;
                if (golfer->body >= NET_GOLFER_BODY_COUNT ||
                    golfer->isLefty > 1 ||
                    golfer->clubs >= NET_GOLFER_CLUBS_COUNT ||
                    golfer->drive < NET_GOLFER_DRIVE_MIN ||
                    golfer->drive > NET_GOLFER_DRIVE_MAX ||
                    golfer->launch < -5 ||
                    golfer->launch > 5 ||
                    golfer->spin < -100 ||
                    golfer->spin > 100 ||
                    golfer->lie < -4 ||
                    golfer->lie > 4 ||
                    golfer->mishit < -3 ||
                    golfer->mishit > 4) {
                    return false;
                }
            }

            return at == length;
        }
        case NET_MESSAGE_LEFT:
            if (length != LEFT_SIZE) {
                return false;
            }

            message->as.left.playerIndex = bytes[1];
            return message->as.left.playerIndex < NET_PLAYER_MAX;
        case NET_MESSAGE_PING:
            if (length != PING_SIZE) {
                return false;
            }

            message->as.ping.roundTrip = Get16(bytes + 1);
            message->as.ping.variance = Get16(bytes + 3);
            return true;
    }

    return false;
}

static char ToLower(char character) {
    return (character >= 'A' && character <= 'Z') ? (char)(character - 'A' + 'a') : character;
}

static bool IsNetNameTaken(const char *name, const char (*taken)[NET_NAME_SIZE], int takenCount) {
    for (int i = 0; i < takenCount; i++) {
        size_t j = 0;

        // ASCII alone, as CleanNetName leaves it
        while (name[j] != '\0' && ToLower(name[j]) == ToLower(taken[i][j])) {
            j++;
        }

        if (name[j] == '\0' && taken[i][j] == '\0') {
            return true;
        }
    }

    return false;
}

void MakeNetNameUnique(
    char name[NET_NAME_SIZE],
    const char (*taken)[NET_NAME_SIZE],
    int takenCount
) {
    char base[NET_NAME_SIZE];

    if (name[0] == '\0' || !IsNetNameTaken(name, taken, takenCount)) {
        return;
    }

    memcpy(base, name, NET_NAME_SIZE);
    base[NET_NAME_MAX] = '\0';
    // More numbers than players are never needed, and each is one digit
    for (int number = 2; number <= NET_PLAYER_MAX + 1 && number <= 9; number++) {
        // A space and one digit
        const char suffix[2] = {' ', (char)('0' + number)};
        const size_t suffixLength = sizeof(suffix);
        char candidate[NET_NAME_SIZE];
        size_t baseLength = strlen(base);

        if (baseLength + suffixLength > NET_NAME_MAX) {
            baseLength = NET_NAME_MAX - suffixLength;
        }

        while (baseLength > 0 && base[baseLength - 1] == ' ') {
            baseLength--;
        }

        memcpy(candidate, base, baseLength);
        memcpy(candidate + baseLength, suffix, suffixLength);
        candidate[baseLength + suffixLength] = '\0';
        if (!IsNetNameTaken(candidate, taken, takenCount)) {
            memcpy(name, candidate, NET_NAME_SIZE);
            return;
        }
    }
}

// The game's frames a second
#define FRAMES_PER_SECOND 30
// The least input delay chosen, and the most, past which the game feels too
// slow to play anyway
#define CHOSEN_INPUT_DELAY_MIN 2
#define CHOSEN_INPUT_DELAY_MAX 10

int ChooseInputDelay(const int *roundTrips, const int *variances, int playerCount) {
    int slowest = 0;
    int frames;

    // A controller goes from one player's game to another's through the
    // hub, half of each one's round trip, with a quarter of each one's
    // variance for the trips slower than most
    for (int a = 0; a < playerCount; a++) {
        for (int b = a + 1; b < playerCount; b++) {
            const int trip =
                ((2 * (roundTrips[a] + roundTrips[b])) + variances[a] + variances[b] + 3) / 4;

            if (trip > slowest) {
                slowest = trip;
            }
        }
    }

    // The frames that the trip takes, rounded up, and one more, as each game
    // sends its controller once a frame, which may wait up to a frame
    frames = ((slowest * FRAMES_PER_SECOND) + 999) / 1000 + 1;
    if (frames < CHOSEN_INPUT_DELAY_MIN) {
        return CHOSEN_INPUT_DELAY_MIN;
    }

    return (frames > CHOSEN_INPUT_DELAY_MAX) ? CHOSEN_INPUT_DELAY_MAX : frames;
}

// The least delay for watchers, which a session with no input delay still
// needs to hide a trip on a fast network
#define WATCH_DELAY_MIN 4

int ChooseWatchDelay(int inputDelay) {
    // The player taking their turn sends each frame's controller as it plays
    // it, which a watcher's game plays a trip later; a watcher's controller
    // then takes another trip back. The input delay covers one trip.
    const int frames = 2 * inputDelay;

    if (frames < WATCH_DELAY_MIN) {
        return WATCH_DELAY_MIN;
    }

    return (frames > NET_INPUT_DELAY_MAX) ? NET_INPUT_DELAY_MAX : frames;
}

const char *DescribeNetRefusal(uint8_t reason) {
    switch (reason) {
        case NET_REFUSAL_VERSION:
            return "it runs another version of the game";
        case NET_REFUSAL_FULL:
            return "the session is full or has started";
        case NET_REFUSAL_MALFORMED:
            return "it didn't understand this game's messages";
        case NET_REFUSAL_ROM:
            return "its ROM isn't the same as this game's";
        case NET_REFUSAL_BUILD:
            return "it runs another build of the port";
        default:
            return "of a reason this version doesn't know";
    }
}
