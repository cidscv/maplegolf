/*
 * Fuzzes the reader of the relay server's messages, which come from any
 * program on the internet that sends to the relay, and from the relay to
 * the games. Whatever the bytes, the reader reads no further than them;
 * a code it takes is a room's code; a DATA's payload lies within the bytes;
 * and the message writes back as the same bytes.
 */

#include <string.h>

#include "fuzz_target.h"
#include "relay_protocol.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static uint8_t bytes[RELAY_MESSAGE_SIZE_MAX];
    // A copy as large as the input alone, so that a read past it is caught
    uint8_t *input = malloc(size > 0 ? size : 1);
    RelayMessage message;
    size_t length;

    FUZZ_CHECK(input != NULL);
    memcpy(input, data, size);
    if (!DecodeRelayMessage(input, size, &message)) {
        free(input);
        return 0;
    }

    switch (message.type) {
        case RELAY_MESSAGE_JOIN:
            FUZZ_CHECK(IsRelayCode(message.as.join.code));
            break;
        case RELAY_MESSAGE_CREATED:
            FUZZ_CHECK(IsRelayCode(message.as.created.code));
            break;
        case RELAY_MESSAGE_DATA:
            FUZZ_CHECK(message.as.data.size <= RELAY_PAYLOAD_MAX);
            FUZZ_CHECK(message.as.data.size == 0 || message.as.data.bytes >= input);
            FUZZ_CHECK(message.as.data.bytes + message.as.data.size <= input + size);
            break;
        default:
            break;
    }

    length = EncodeRelayMessage(&message, bytes);
    FUZZ_CHECK(length == size);
    FUZZ_CHECK(memcmp(bytes, input, size) == 0);
    free(input);
    return 0;
}
