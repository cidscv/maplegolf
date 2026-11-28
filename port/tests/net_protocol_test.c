/*
 * Tests online play's messages (port/src/net/net_protocol.c): that each
 * comes back as it went, in the bytes that the protocol sets out, and that
 * what isn't a message is refused, as anyone on the network can send it.
 */

#include <string.h>

#include "net_protocol.h"
#include "test_support.h"

static NetMessage RoundTrip(const NetMessage *message, size_t expectedLength) {
    uint8_t bytes[NET_MESSAGE_SIZE_MAX];
    NetMessage decoded;
    const size_t length = EncodeNetMessage(message, bytes);

    memset(&decoded, 0, sizeof(decoded));
    EXPECT(length == expectedLength);
    EXPECT(DecodeNetMessage(bytes, length, &decoded));
    EXPECT(decoded.type == message->type);
    return decoded;
}

static void TestHello(void) {
    NetMessage message = {.type = NET_MESSAGE_HELLO};
    NetMessage decoded;

    message.as.hello.magic = NET_MAGIC;
    message.as.hello.version = NET_PROTOCOL_VERSION;
    decoded = RoundTrip(&message, 7);
    EXPECT(decoded.as.hello.magic == NET_MAGIC);
    EXPECT(decoded.as.hello.version == NET_PROTOCOL_VERSION);
}

// An input's fields, in little-endian order, with the stick signed
static void TestInputBytes(void) {
    static const uint8_t expected[] = {NET_MESSAGE_INPUT, 2, 0x04, 0x03, 0x02, 0x01, 0x34, 0x12, 0x80, 0x7F};
    NetMessage message = {.type = NET_MESSAGE_INPUT};
    NetMessage decoded;
    uint8_t bytes[NET_MESSAGE_SIZE_MAX];

    message.as.input.playerIndex = 2;
    message.as.input.frame = 0x01020304;
    message.as.input.pad.buttons = 0x1234;
    message.as.input.pad.stickX = -128;
    message.as.input.pad.stickY = 127;
    EXPECT(EncodeNetMessage(&message, bytes) == sizeof(expected));
    EXPECT(memcmp(bytes, expected, sizeof(expected)) == 0);
    decoded = RoundTrip(&message, sizeof(expected));
    EXPECT(decoded.as.input.playerIndex == 2);
    EXPECT(decoded.as.input.frame == 0x01020304);
    EXPECT(decoded.as.input.pad.buttons == 0x1234);
    EXPECT(decoded.as.input.pad.stickX == -128);
    EXPECT(decoded.as.input.pad.stickY == 127);
}

static void TestStart(void) {
    NetMessage message = {.type = NET_MESSAGE_START};
    NetMessage decoded;

    message.as.start.playerIndex = 3;
    message.as.start.playerCount = 4;
    message.as.start.inputDelay = 5;
    decoded = RoundTrip(&message, 4);
    EXPECT(decoded.as.start.playerIndex == 3);
    EXPECT(decoded.as.start.playerCount == 4);
    EXPECT(decoded.as.start.inputDelay == 5);
}

// A start's numbers must make sense, or a guest would play a number that
// doesn't exist
static void TestRefusesBadStart(void) {
    static const uint8_t outside[] = {NET_MESSAGE_START, 2, 2, 3};
    static const uint8_t tooMany[] = {NET_MESSAGE_START, 0, NET_PLAYER_MAX + 1, 3};
    static const uint8_t longDelay[] = {NET_MESSAGE_START, 1, 2, NET_INPUT_DELAY_MAX + 1};
    NetMessage message;

    EXPECT(!DecodeNetMessage(outside, sizeof(outside), &message));
    EXPECT(!DecodeNetMessage(tooMany, sizeof(tooMany), &message));
    EXPECT(!DecodeNetMessage(longDelay, sizeof(longDelay), &message));
}

static void TestRefusesOthers(void) {
    static const uint8_t unknown[] = {99, 0, 0, 0};
    static const uint8_t shortInput[] = {NET_MESSAGE_INPUT, 0, 0, 0};
    static const uint8_t badPlayer[] = {NET_MESSAGE_INPUT, NET_PLAYER_MAX, 0, 0, 0, 0, 0, 0, 0, 0};
    NetMessage message;

    EXPECT(!DecodeNetMessage(unknown, sizeof(unknown), &message));
    EXPECT(!DecodeNetMessage(shortInput, sizeof(shortInput), &message));
    EXPECT(!DecodeNetMessage(badPlayer, sizeof(badPlayer), &message));
    EXPECT(!DecodeNetMessage(unknown, 0, &message));
}

int main(void) {
    TestHello();
    TestInputBytes();
    TestStart();
    TestRefusesBadStart();
    TestRefusesOthers();
    return ReportTestResults("net_protocol_test");
}
