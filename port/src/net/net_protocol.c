#include "net_protocol.h"

#include <string.h>

#define HELLO_SIZE 15
#define START_SIZE 4
#define INPUT_SIZE 10
#define REFUSE_SIZE 2
#define SAVE_HEADER_SIZE 5
#define STATE_HEADER_SIZE 7
#define HASH_SIZE 8
#define DESYNC_SIZE 8
#define LOBBY_SIZE 3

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

size_t EncodeNetMessage(const NetMessage *message, uint8_t *bytes) {
    bytes[0] = (uint8_t)message->type;
    switch (message->type) {
        case NET_MESSAGE_HELLO:
            Put32(bytes + 1, message->as.hello.magic);
            Put16(bytes + 5, message->as.hello.version);
            Put32(bytes + 7, message->as.hello.romChecksum);
            Put32(bytes + 11, message->as.hello.buildChecksum);
            return HELLO_SIZE;
        case NET_MESSAGE_START:
            bytes[1] = message->as.start.playerIndex;
            bytes[2] = message->as.start.playerCount;
            bytes[3] = message->as.start.inputDelay;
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
        case NET_MESSAGE_LOBBY:
            bytes[1] = message->as.lobby.playerIndex;
            bytes[2] = message->as.lobby.playerCount;
            return LOBBY_SIZE;
    }

    return 0;
}

bool DecodeNetMessage(const uint8_t *bytes, size_t length, NetMessage *message) {
    if (length == 0) {
        return false;
    }

    message->type = (NetMessageType)bytes[0];
    switch (message->type) {
        case NET_MESSAGE_HELLO:
            if (length != HELLO_SIZE) {
                return false;
            }

            message->as.hello.magic = Get32(bytes + 1);
            message->as.hello.version = Get16(bytes + 5);
            message->as.hello.romChecksum = Get32(bytes + 7);
            message->as.hello.buildChecksum = Get32(bytes + 11);
            return true;
        case NET_MESSAGE_START:
            if (length != START_SIZE) {
                return false;
            }

            message->as.start.playerIndex = bytes[1];
            message->as.start.playerCount = bytes[2];
            message->as.start.inputDelay = bytes[3];
            return message->as.start.playerCount >= 1 &&
                message->as.start.playerCount <= NET_PLAYER_MAX &&
                message->as.start.playerIndex < message->as.start.playerCount &&
                message->as.start.inputDelay <= NET_INPUT_DELAY_MAX;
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
        case NET_MESSAGE_LOBBY:
            if (length != LOBBY_SIZE) {
                return false;
            }

            message->as.lobby.playerIndex = bytes[1];
            message->as.lobby.playerCount = bytes[2];
            return message->as.lobby.playerCount >= 1 &&
                message->as.lobby.playerCount <= NET_PLAYER_MAX &&
                message->as.lobby.playerIndex < message->as.lobby.playerCount;
    }

    return false;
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
