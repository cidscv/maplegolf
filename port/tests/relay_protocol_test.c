/*
 * Tests the relay server's messages (port/src/net/relay_protocol.c): that
 * each comes back as it went, in the bytes that the protocol sets out, that
 * room codes are read as players type them, and that what isn't a message
 * is refused, as anyone on the network can send it to the relay.
 */

#include <string.h>

#include "relay_protocol.h"
#include "test_support.h"

static RelayMessage RoundTrip(const RelayMessage *message, size_t expectedSize) {
    static uint8_t bytes[RELAY_MESSAGE_SIZE_MAX];
    RelayMessage decoded;
    const size_t size = EncodeRelayMessage(message, bytes);

    memset(&decoded, 0, sizeof(decoded));
    EXPECT(size == expectedSize);
    EXPECT(DecodeRelayMessage(bytes, size, &decoded));
    EXPECT(decoded.type == message->type);
    return decoded;
}

// A join's fields, in little-endian order, and its code's letters
static void TestJoinBytes(void) {
    static const uint8_t expected[] =
        {RELAY_MESSAGE_JOIN, 'M', 'G', 'R', 'L', RELAY_PROTOCOL_VERSION, 'B', 'C', 'D', 'F', 'G'};
    RelayMessage message = {.type = RELAY_MESSAGE_JOIN};
    RelayMessage decoded;
    uint8_t bytes[RELAY_MESSAGE_SIZE_MAX];

    message.as.join.magic = RELAY_MAGIC;
    message.as.join.version = RELAY_PROTOCOL_VERSION;
    strcpy(message.as.join.code, "BCDFG");
    EXPECT(EncodeRelayMessage(&message, bytes) == sizeof(expected));
    EXPECT(memcmp(bytes, expected, sizeof(expected)) == 0);
    decoded = RoundTrip(&message, sizeof(expected));
    EXPECT(decoded.as.join.magic == RELAY_MAGIC);
    EXPECT(strcmp(decoded.as.join.code, "BCDFG") == 0);
}

static void TestCreateAndCreated(void) {
    RelayMessage create = {.type = RELAY_MESSAGE_CREATE};
    RelayMessage created = {.type = RELAY_MESSAGE_CREATED};
    RelayMessage decoded;

    create.as.create.magic = RELAY_MAGIC;
    create.as.create.version = RELAY_PROTOCOL_VERSION;
    decoded = RoundTrip(&create, 6);
    EXPECT(decoded.as.create.magic == RELAY_MAGIC);
    EXPECT(decoded.as.create.version == RELAY_PROTOCOL_VERSION);

    strcpy(created.as.created.code, "ZXWVT");
    created.as.created.token = 0x0123456789ABCDEFull;
    decoded = RoundTrip(&created, 14);
    EXPECT(strcmp(decoded.as.created.code, "ZXWVT") == 0);
    EXPECT(decoded.as.created.token == 0x0123456789ABCDEFull);
}

// A game comes back to its room by code and token, in little-endian order
static void TestReturn(void) {
    static const uint8_t expected[] = {
        RELAY_MESSAGE_RETURN,
        'M',
        'G',
        'R',
        'L',
        RELAY_PROTOCOL_VERSION,
        'B',
        'C',
        'D',
        'F',
        'G',
        0xEF,
        0xCD,
        0xAB,
        0x89,
        0x67,
        0x45,
        0x23,
        0x01
    };
    RelayMessage message = {.type = RELAY_MESSAGE_RETURN};
    RelayMessage decoded;
    uint8_t bytes[RELAY_MESSAGE_SIZE_MAX];

    message.as.returning.magic = RELAY_MAGIC;
    message.as.returning.version = RELAY_PROTOCOL_VERSION;
    strcpy(message.as.returning.code, "BCDFG");
    message.as.returning.token = 0x0123456789ABCDEFull;
    EXPECT(EncodeRelayMessage(&message, bytes) == sizeof(expected));
    EXPECT(memcmp(bytes, expected, sizeof(expected)) == 0);
    decoded = RoundTrip(&message, sizeof(expected));
    EXPECT(decoded.as.returning.magic == RELAY_MAGIC);
    EXPECT(strcmp(decoded.as.returning.code, "BCDFG") == 0);
    EXPECT(decoded.as.returning.token == 0x0123456789ABCDEFull);

    // Its code must be a room's
    bytes[10] = 'A';
    EXPECT(!DecodeRelayMessage(bytes, sizeof(expected), &decoded));
    strcpy(message.as.returning.code, "BCDFA");
    EXPECT(EncodeRelayMessage(&message, bytes) == 0);
}

static void TestSmallMessages(void) {
    RelayMessage message = {.type = RELAY_MESSAGE_JOINED};
    RelayMessage decoded;

    message.as.joined.token = 42;
    decoded = RoundTrip(&message, 9);
    EXPECT(decoded.as.joined.token == 42);
    message.type = RELAY_MESSAGE_WAITING;
    (void)RoundTrip(&message, 1);
    message.type = RELAY_MESSAGE_REFUSED;
    message.as.refused.reason = RELAY_REFUSAL_ROOM_FULL;
    decoded = RoundTrip(&message, 2);
    EXPECT(decoded.as.refused.reason == RELAY_REFUSAL_ROOM_FULL);
    message.type = RELAY_MESSAGE_GUEST_LEFT;
    message.as.guest.place = 7;
    decoded = RoundTrip(&message, 2);
    EXPECT(decoded.as.guest.place == 7);
    message.type = RELAY_MESSAGE_KICK;
    decoded = RoundTrip(&message, 2);
    EXPECT(decoded.as.guest.place == 7);
}

// DATA carries the game's bytes as they are, up to the largest, whose
// bytes point into the message
static void TestData(void) {
    static uint8_t payload[RELAY_PAYLOAD_MAX];
    static uint8_t bytes[RELAY_MESSAGE_SIZE_MAX + 1];
    RelayMessage message = {.type = RELAY_MESSAGE_DATA};
    RelayMessage decoded;
    size_t i;

    for (i = 0; i < sizeof(payload); i++) {
        payload[i] = (uint8_t)(i * 7);
    }

    message.as.data.place = 3;
    message.as.data.bytes = payload;
    message.as.data.size = sizeof(payload);
    EXPECT(EncodeRelayMessage(&message, bytes) == RELAY_MESSAGE_SIZE_MAX);
    EXPECT(DecodeRelayMessage(bytes, RELAY_MESSAGE_SIZE_MAX, &decoded));
    EXPECT(decoded.as.data.place == 3);
    EXPECT(decoded.as.data.size == sizeof(payload));
    EXPECT(decoded.as.data.bytes == &bytes[2]);
    EXPECT(memcmp(decoded.as.data.bytes, payload, sizeof(payload)) == 0);

    // Too big either way, and an empty one
    message.as.data.size = RELAY_PAYLOAD_MAX + 1;
    EXPECT(EncodeRelayMessage(&message, bytes) == 0);
    EXPECT(!DecodeRelayMessage(bytes, RELAY_MESSAGE_SIZE_MAX + 1, &decoded));
    message.as.data.size = 0;
    EXPECT(EncodeRelayMessage(&message, bytes) == 2);
    EXPECT(DecodeRelayMessage(bytes, 2, &decoded));
    EXPECT(decoded.as.data.size == 0);
}

static void TestCodes(void) {
    char code[RELAY_CODE_LENGTH + 1];

    EXPECT(IsRelayCode("BCDFG"));
    EXPECT(!IsRelayCode("BCDF"));
    EXPECT(!IsRelayCode("BCDFGH"));
    // Vowels, which could spell words, and letters taken for numbers
    EXPECT(!IsRelayCode("BCDFA"));
    EXPECT(!IsRelayCode("BCDFO"));
    EXPECT(!IsRelayCode("bcdfg"));

    EXPECT(NormalizeRelayCode("bcdfg", code) && strcmp(code, "BCDFG") == 0);
    EXPECT(NormalizeRelayCode(" Bc-DfG ", code) && strcmp(code, "BCDFG") == 0);
    EXPECT(!NormalizeRelayCode("bcdf", code));
    EXPECT(!NormalizeRelayCode("bcdfgh", code));
    EXPECT(!NormalizeRelayCode("bcdf1", code));
    EXPECT(!NormalizeRelayCode("", code));
}

static void TestRefusesOthers(void) {
    static const uint8_t unknown[] = {99, 0};
    static const uint8_t shortJoin[] = {RELAY_MESSAGE_JOIN, 'M', 'G', 'R', 'L', 1, 'B', 'C'};
    static const uint8_t badCode[] =
        {RELAY_MESSAGE_JOIN, 'M', 'G', 'R', 'L', 1, 'B', 'C', 'D', 'F', 'A'};
    static const uint8_t longJoined[] = {RELAY_MESSAGE_JOINED, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    static const uint8_t longWaiting[] = {RELAY_MESSAGE_WAITING, 0};
    static const uint8_t emptyData[] = {RELAY_MESSAGE_DATA};
    RelayMessage message;

    EXPECT(!DecodeRelayMessage(unknown, sizeof(unknown), &message));
    EXPECT(!DecodeRelayMessage(shortJoin, sizeof(shortJoin), &message));
    EXPECT(!DecodeRelayMessage(badCode, sizeof(badCode), &message));
    EXPECT(!DecodeRelayMessage(longJoined, sizeof(longJoined), &message));
    EXPECT(!DecodeRelayMessage(longWaiting, sizeof(longWaiting), &message));
    EXPECT(!DecodeRelayMessage(emptyData, sizeof(emptyData), &message));
    EXPECT(!DecodeRelayMessage(unknown, 0, &message));
}

int main(void) {
    TestJoinBytes();
    TestCreateAndCreated();
    TestReturn();
    TestSmallMessages();
    TestData();
    TestCodes();
    TestRefusesOthers();
    return ReportTestResults("relay_protocol_test");
}
