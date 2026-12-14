/*
 * Fuzzes the reader of online play's messages, which come from other
 * players' games and the relay, whatever they send. Whatever the bytes, the
 * reader reads no further than them; what it takes for a message keeps
 * within its limits, with names of printable ASCII; and the message writes
 * back as the same bytes, but for another version's hello, which is read
 * only as far as its version.
 */

#include <string.h>

#include "fuzz_target.h"
#include "net_protocol.h"

static void CheckName(const char *name) {
    size_t length = strlen(name);

    FUZZ_CHECK(length <= NET_NAME_MAX);
    for (size_t i = 0; i < length; i++) {
        FUZZ_CHECK(name[i] >= 0x20 && name[i] <= 0x7E);
    }
}

static void CheckLimits(const NetMessage *message) {
    switch (message->type) {
        case NET_MESSAGE_HELLO:
            CheckName(message->as.hello.name);
            break;
        case NET_MESSAGE_START:
            FUZZ_CHECK(message->as.start.playerCount >= 1);
            FUZZ_CHECK(message->as.start.playerCount <= NET_PLAYER_MAX);
            FUZZ_CHECK(message->as.start.playerIndex < message->as.start.playerCount);
            FUZZ_CHECK(message->as.start.inputDelay <= NET_INPUT_DELAY_MAX);
            FUZZ_CHECK(message->as.start.watchDelay <= NET_INPUT_DELAY_MAX);
            break;
        case NET_MESSAGE_INPUT:
            FUZZ_CHECK(message->as.input.playerIndex < NET_PLAYER_MAX);
            break;
        case NET_MESSAGE_INPUTS:
            FUZZ_CHECK(message->as.inputs.playerIndex < NET_PLAYER_MAX);
            FUZZ_CHECK(message->as.inputs.count >= 1);
            FUZZ_CHECK(message->as.inputs.count <= NET_INPUT_BATCH_MAX);
            break;
        case NET_MESSAGE_SAVE:
            FUZZ_CHECK(message->as.save.size <= NET_SAVE_SIZE_MAX);
            break;
        case NET_MESSAGE_STATE:
            FUZZ_CHECK(message->as.state.playerIndex < NET_PLAYER_MAX);
            FUZZ_CHECK(message->as.state.count >= 1);
            FUZZ_CHECK(message->as.state.count <= NET_STATE_HASH_MAX);
            break;
        case NET_MESSAGE_DESYNC:
            FUZZ_CHECK(message->as.desync.playerIndex < NET_PLAYER_MAX);
            break;
        case NET_MESSAGE_LOBBY:
            FUZZ_CHECK(message->as.lobby.playerCount >= 1);
            FUZZ_CHECK(message->as.lobby.playerCount <= NET_PLAYER_MAX);
            FUZZ_CHECK(message->as.lobby.playerIndex < message->as.lobby.playerCount);
            FUZZ_CHECK(message->as.lobby.inputDelay <= NET_INPUT_DELAY_MAX);
            for (int i = 0; i < NET_PLAYER_MAX; i++) {
                CheckName(message->as.lobby.names[i]);
            }

            break;
        case NET_MESSAGE_LEFT:
            FUZZ_CHECK(message->as.left.playerIndex < NET_PLAYER_MAX);
            break;
        case NET_MESSAGE_GOLFERS:
            for (int i = 0; i < NET_GOLFER_COUNT; i++) {
                const NetGolfer *golfer = &message->as.golfers.golfers[i];

                FUZZ_CHECK(strlen(golfer->name) <= NET_GOLFER_NAME_MAX);
                CheckName(golfer->name);
                FUZZ_CHECK(golfer->body < NET_GOLFER_BODY_COUNT && golfer->isLefty <= 1);
                FUZZ_CHECK(golfer->clubs < NET_GOLFER_CLUBS_COUNT);
                FUZZ_CHECK(
                    golfer->drive >= NET_GOLFER_DRIVE_MIN && golfer->drive <= NET_GOLFER_DRIVE_MAX
                );
                FUZZ_CHECK(golfer->launch >= -5 && golfer->launch <= 5);
                FUZZ_CHECK(golfer->spin >= -100 && golfer->spin <= 100);
                FUZZ_CHECK(golfer->lie >= -4 && golfer->lie <= 4);
                FUZZ_CHECK(golfer->mishit >= -3 && golfer->mishit <= 4);
            }

            break;
        case NET_MESSAGE_REFUSE:
        case NET_MESSAGE_PING:
            break;
        default:
            FUZZ_CHECK(!"a message of no known type");
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static uint8_t bytes[NET_SAVE_MESSAGE_SIZE_MAX];
    // A copy as large as the input alone, so that a read past it is caught
    uint8_t *input = malloc(size > 0 ? size : 1);
    NetMessage message;
    size_t length;

    FUZZ_CHECK(input != NULL);
    memcpy(input, data, size);
    if (!DecodeNetMessage(input, size, &message)) {
        free(input);
        return 0;
    }

    CheckLimits(&message);
    length = EncodeNetMessage(&message, bytes);
    if (message.type == NET_MESSAGE_HELLO && message.as.hello.version != NET_PROTOCOL_VERSION) {
        FUZZ_CHECK(length >= 15);
        FUZZ_CHECK(memcmp(bytes, input, 15) == 0);
    }
    else {
        FUZZ_CHECK(length == size);
        FUZZ_CHECK(memcmp(bytes, input, size) == 0);
    }

    free(input);
    return 0;
}
