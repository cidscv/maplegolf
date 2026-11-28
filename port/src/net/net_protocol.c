#include "net_protocol.h"

#define HELLO_SIZE 7
#define START_SIZE 4
#define INPUT_SIZE 10
#define REFUSE_SIZE 2

static void Put16(uint8_t *bytes, uint16_t value) {
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
}

static void Put32(uint8_t *bytes, uint32_t value) {
    Put16(bytes, (uint16_t)value);
    Put16(bytes + 2, (uint16_t)(value >> 16));
}

static uint16_t Get16(const uint8_t *bytes) {
    return (uint16_t)(bytes[0] | (bytes[1] << 8));
}

static uint32_t Get32(const uint8_t *bytes) {
    return Get16(bytes) | ((uint32_t)Get16(bytes + 2) << 16);
}

size_t EncodeNetMessage(const NetMessage *message, uint8_t *bytes) {
    bytes[0] = (uint8_t)message->type;
    switch (message->type) {
        case NET_MESSAGE_HELLO:
            Put32(bytes + 1, message->as.hello.magic);
            Put16(bytes + 5, message->as.hello.version);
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
        default:
            return "of a reason this version doesn't know";
    }
}
