#include "relay_protocol.h"

#include <string.h>

#define CREATE_SIZE 6
#define JOIN_SIZE (6 + RELAY_CODE_LENGTH)
#define TOKEN_SIZE 8
#define CREATED_SIZE (1 + RELAY_CODE_LENGTH + TOKEN_SIZE)
#define JOINED_SIZE (1 + TOKEN_SIZE)
#define RETURN_SIZE (6 + RELAY_CODE_LENGTH + TOKEN_SIZE)
#define WAITING_SIZE 1
#define REFUSED_SIZE 2
#define GUEST_SIZE 2
#define DATA_HEADER_SIZE 2

static void Put32(uint8_t *bytes, uint32_t value) {
    bytes[0] = (uint8_t)value;
    bytes[1] = (uint8_t)(value >> 8);
    bytes[2] = (uint8_t)(value >> 16);
    bytes[3] = (uint8_t)(value >> 24);
}

static void Put64(uint8_t *bytes, uint64_t value) {
    Put32(bytes, (uint32_t)value);
    Put32(bytes + 4, (uint32_t)(value >> 32));
}

static uint32_t Get32(const uint8_t *bytes) {
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) | ((uint32_t)bytes[2] << 16) |
        ((uint32_t)bytes[3] << 24);
}

static uint64_t Get64(const uint8_t *bytes) {
    return Get32(bytes) | ((uint64_t)Get32(bytes + 4) << 32);
}

static bool IsCodeLetter(char letter) {
    return letter != '\0' && strchr(RELAY_CODE_LETTERS, letter) != NULL;
}

bool IsRelayCode(const char *code) {
    size_t i;

    for (i = 0; i < RELAY_CODE_LENGTH; i++) {
        if (!IsCodeLetter(code[i])) {
            return false;
        }
    }

    return code[RELAY_CODE_LENGTH] == '\0';
}

bool NormalizeRelayCode(const char *typed, char *normalized) {
    size_t length = 0;

    for (; *typed != '\0'; typed++) {
        char letter = *typed;

        if (letter == ' ' || letter == '-') {
            continue;
        }

        if (letter >= 'a' && letter <= 'z') {
            letter = (char)(letter - 'a' + 'A');
        }

        if (length == RELAY_CODE_LENGTH || !IsCodeLetter(letter)) {
            return false;
        }

        normalized[length++] = letter;
    }

    normalized[length] = '\0';
    return length == RELAY_CODE_LENGTH;
}

size_t EncodeRelayMessage(const RelayMessage *message, uint8_t *bytes) {
    bytes[0] = (uint8_t)message->type;
    switch (message->type) {
        case RELAY_MESSAGE_CREATE:
            Put32(&bytes[1], message->as.create.magic);
            bytes[5] = message->as.create.version;
            return CREATE_SIZE;
        case RELAY_MESSAGE_JOIN:
            if (!IsRelayCode(message->as.join.code)) {
                return 0;
            }

            Put32(&bytes[1], message->as.join.magic);
            bytes[5] = message->as.join.version;
            memcpy(&bytes[6], message->as.join.code, RELAY_CODE_LENGTH);
            return JOIN_SIZE;
        case RELAY_MESSAGE_CREATED:
            if (!IsRelayCode(message->as.created.code)) {
                return 0;
            }

            memcpy(&bytes[1], message->as.created.code, RELAY_CODE_LENGTH);
            Put64(&bytes[1 + RELAY_CODE_LENGTH], message->as.created.token);
            return CREATED_SIZE;
        case RELAY_MESSAGE_JOINED:
            Put64(&bytes[1], message->as.joined.token);
            return JOINED_SIZE;
        case RELAY_MESSAGE_RETURN:
            if (!IsRelayCode(message->as.returning.code)) {
                return 0;
            }

            Put32(&bytes[1], message->as.returning.magic);
            bytes[5] = message->as.returning.version;
            memcpy(&bytes[6], message->as.returning.code, RELAY_CODE_LENGTH);
            Put64(&bytes[6 + RELAY_CODE_LENGTH], message->as.returning.token);
            return RETURN_SIZE;
        case RELAY_MESSAGE_WAITING:
            return WAITING_SIZE;
        case RELAY_MESSAGE_REFUSED:
            bytes[1] = message->as.refused.reason;
            return REFUSED_SIZE;
        case RELAY_MESSAGE_GUEST_JOINED:
        case RELAY_MESSAGE_GUEST_LEFT:
        case RELAY_MESSAGE_KICK:
            bytes[1] = message->as.guest.place;
            return GUEST_SIZE;
        case RELAY_MESSAGE_DATA:
            if (message->as.data.size > RELAY_PAYLOAD_MAX ||
                (message->as.data.size != 0 && message->as.data.bytes == NULL)) {
                return 0;
            }

            bytes[1] = message->as.data.place;
            if (message->as.data.size != 0) {
                memcpy(&bytes[2], message->as.data.bytes, message->as.data.size);
            }

            return DATA_HEADER_SIZE + message->as.data.size;
    }

    return 0;
}

bool DecodeRelayMessage(const uint8_t *bytes, size_t size, RelayMessage *message) {
    if (size == 0) {
        return false;
    }

    memset(message, 0, sizeof(*message));
    message->type = (RelayMessageType)bytes[0];
    switch (message->type) {
        case RELAY_MESSAGE_CREATE:
            if (size != CREATE_SIZE) {
                return false;
            }

            message->as.create.magic = Get32(&bytes[1]);
            message->as.create.version = bytes[5];
            return true;
        case RELAY_MESSAGE_JOIN:
            if (size != JOIN_SIZE) {
                return false;
            }

            message->as.join.magic = Get32(&bytes[1]);
            message->as.join.version = bytes[5];
            memcpy(message->as.join.code, &bytes[6], RELAY_CODE_LENGTH);
            message->as.join.code[RELAY_CODE_LENGTH] = '\0';
            return IsRelayCode(message->as.join.code);
        case RELAY_MESSAGE_CREATED:
            if (size != CREATED_SIZE) {
                return false;
            }

            memcpy(message->as.created.code, &bytes[1], RELAY_CODE_LENGTH);
            message->as.created.code[RELAY_CODE_LENGTH] = '\0';
            message->as.created.token = Get64(&bytes[1 + RELAY_CODE_LENGTH]);
            return IsRelayCode(message->as.created.code);
        case RELAY_MESSAGE_JOINED:
            if (size != JOINED_SIZE) {
                return false;
            }

            message->as.joined.token = Get64(&bytes[1]);
            return true;
        case RELAY_MESSAGE_RETURN:
            if (size != RETURN_SIZE) {
                return false;
            }

            message->as.returning.magic = Get32(&bytes[1]);
            message->as.returning.version = bytes[5];
            memcpy(message->as.returning.code, &bytes[6], RELAY_CODE_LENGTH);
            message->as.returning.code[RELAY_CODE_LENGTH] = '\0';
            message->as.returning.token = Get64(&bytes[6 + RELAY_CODE_LENGTH]);
            return IsRelayCode(message->as.returning.code);
        case RELAY_MESSAGE_WAITING:
            return size == WAITING_SIZE;
        case RELAY_MESSAGE_REFUSED:
            if (size != REFUSED_SIZE) {
                return false;
            }

            message->as.refused.reason = bytes[1];
            return true;
        case RELAY_MESSAGE_GUEST_JOINED:
        case RELAY_MESSAGE_GUEST_LEFT:
        case RELAY_MESSAGE_KICK:
            if (size != GUEST_SIZE) {
                return false;
            }

            message->as.guest.place = bytes[1];
            return true;
        case RELAY_MESSAGE_DATA:
            if (size < DATA_HEADER_SIZE || size - DATA_HEADER_SIZE > RELAY_PAYLOAD_MAX) {
                return false;
            }

            message->as.data.place = bytes[1];
            message->as.data.bytes = &bytes[2];
            message->as.data.size = size - DATA_HEADER_SIZE;
            return true;
    }

    return false;
}

const char *DescribeRelayRefusal(uint8_t reason) {
    switch ((RelayRefusal)reason) {
        case RELAY_REFUSAL_NO_ROOM:
            return "no game has that code. Check it with the host";
        case RELAY_REFUSAL_ROOM_FULL:
            return "the game is full";
        case RELAY_REFUSAL_VERSION:
            return "the relay server runs another version";
        case RELAY_REFUSAL_SERVER_FULL:
            return "the relay server is full. Try again later";
        case RELAY_REFUSAL_MALFORMED:
            return "the relay server didn't understand this game";
    }

    return "of a reason this version doesn't know";
}
