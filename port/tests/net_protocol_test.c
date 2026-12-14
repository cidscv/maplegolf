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
    message.as.hello.romChecksum = 0xDEADBEEF;
    message.as.hello.buildChecksum = 0x01234567;
    decoded = RoundTrip(&message, 16);
    EXPECT(decoded.as.hello.magic == NET_MAGIC);
    EXPECT(decoded.as.hello.version == NET_PROTOCOL_VERSION);
    EXPECT(decoded.as.hello.romChecksum == 0xDEADBEEF);
    EXPECT(decoded.as.hello.buildChecksum == 0x01234567);
    EXPECT(decoded.as.hello.name[0] == '\0');

    strcpy(message.as.hello.name, "Sixteen letters!");
    decoded = RoundTrip(&message, 16 + 16);
    EXPECT(strcmp(decoded.as.hello.name, "Sixteen letters!") == 0);
}

// Another version's hello reads as far as its version, whatever follows, so
// that the host can say why it refuses it
static void TestOtherVersionsHello(void) {
    uint8_t bytes[NET_MESSAGE_SIZE_MAX];
    NetMessage message = {.type = NET_MESSAGE_HELLO};
    NetMessage decoded;
    size_t length;

    message.as.hello.magic = NET_MAGIC;
    message.as.hello.version = NET_PROTOCOL_VERSION - 1;
    length = EncodeNetMessage(&message, bytes);
    // The hello of version 3, before names
    EXPECT(DecodeNetMessage(bytes, 15, &decoded));
    EXPECT(decoded.as.hello.version == NET_PROTOCOL_VERSION - 1);
    EXPECT(DecodeNetMessage(bytes, length, &decoded));
    EXPECT(!DecodeNetMessage(bytes, 14, &decoded));
}

// A name is printable ASCII, up to its most, with its length right
static void TestNames(void) {
    uint8_t bytes[NET_MESSAGE_SIZE_MAX];
    NetMessage message = {.type = NET_MESSAGE_HELLO};
    NetMessage decoded;
    char clean[NET_NAME_SIZE];
    size_t length;

    message.as.hello.magic = NET_MAGIC;
    message.as.hello.version = NET_PROTOCOL_VERSION;
    strcpy(message.as.hello.name, "Ann");
    length = EncodeNetMessage(&message, bytes);
    EXPECT(length == 19);
    bytes[17] = 0x07;
    EXPECT(!DecodeNetMessage(bytes, length, &decoded));
    bytes[17] = 0xC3;
    EXPECT(!DecodeNetMessage(bytes, length, &decoded));
    bytes[17] = 'n';
    EXPECT(DecodeNetMessage(bytes, length, &decoded));
    // The length must match what follows
    EXPECT(!DecodeNetMessage(bytes, length - 1, &decoded));
    bytes[15] = NET_NAME_MAX + 1;
    EXPECT(!DecodeNetMessage(bytes, length, &decoded));

    CleanNetName("  Ann  ", clean);
    EXPECT(strcmp(clean, "Ann") == 0);
    CleanNetName("Zo\xC3\xAB\tX", clean);
    EXPECT(strcmp(clean, "Zo??X") == 0);
    CleanNetName("A name much longer than sixteen", clean);
    EXPECT(strcmp(clean, "A name much long") == 0);
    CleanNetName("", clean);
    EXPECT(clean[0] == '\0');
}

// An input's fields, in little-endian order, with the stick signed
static void TestInputBytes(void) {
    static const uint8_t expected[] =
        {NET_MESSAGE_INPUT, 2, 0x04, 0x03, 0x02, 0x01, 0x34, 0x12, 0x80, 0x7F};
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
    message.as.start.gameOptions = 0x80000005u;
    message.as.start.watchDelay = 12;
    decoded = RoundTrip(&message, 9);
    EXPECT(decoded.as.start.playerIndex == 3);
    EXPECT(decoded.as.start.playerCount == 4);
    EXPECT(decoded.as.start.inputDelay == 5);
    EXPECT(decoded.as.start.gameOptions == 0x80000005u);
    EXPECT(decoded.as.start.watchDelay == 12);
}

// A start's numbers must make sense, or a guest would play a number that
// doesn't exist
static void TestRefusesBadStart(void) {
    static const uint8_t outside[] = {NET_MESSAGE_START, 2, 2, 3, 0, 0, 0, 0};
    static const uint8_t tooMany[] = {NET_MESSAGE_START, 0, NET_PLAYER_MAX + 1, 3, 0, 0, 0, 0};
    static const uint8_t longDelay[] =
        {NET_MESSAGE_START, 1, 2, NET_INPUT_DELAY_MAX + 1, 0, 0, 0, 0};
    NetMessage message;

    EXPECT(!DecodeNetMessage(outside, sizeof(outside), &message));
    EXPECT(!DecodeNetMessage(tooMany, sizeof(tooMany), &message));
    EXPECT(!DecodeNetMessage(longDelay, sizeof(longDelay), &message));
}

// A save of every size up to the most, and none
static void TestSave(void) {
    static uint8_t save[NET_SAVE_SIZE_MAX];
    static uint8_t bytes[NET_SAVE_MESSAGE_SIZE_MAX];
    NetMessage message = {.type = NET_MESSAGE_SAVE};
    NetMessage decoded;
    size_t length;
    size_t i;

    for (i = 0; i < sizeof(save); i++) {
        save[i] = (uint8_t)(i * 7);
    }

    message.as.save.bytes = save;
    message.as.save.size = NET_SAVE_SIZE_MAX;
    length = EncodeNetMessage(&message, bytes);
    EXPECT(length == NET_SAVE_MESSAGE_SIZE_MAX);
    EXPECT(DecodeNetMessage(bytes, length, &decoded));
    EXPECT(decoded.as.save.size == NET_SAVE_SIZE_MAX);
    EXPECT(memcmp(decoded.as.save.bytes, save, NET_SAVE_SIZE_MAX) == 0);
    // A save whose bytes don't come to its size isn't one
    EXPECT(!DecodeNetMessage(bytes, length - 1, &decoded));
    message.as.save.size = 0;
    EXPECT(EncodeNetMessage(&message, bytes) == 5);
    EXPECT(DecodeNetMessage(bytes, 5, &decoded));
    EXPECT(decoded.as.save.size == 0);
    // Nor is one bigger than any save
    message.as.save.size = NET_SAVE_SIZE_MAX + 1;
    EXPECT(EncodeNetMessage(&message, bytes) == 0);
}

static void TestState(void) {
    NetMessage message = {.type = NET_MESSAGE_STATE};
    NetMessage decoded;
    uint8_t bytes[NET_MESSAGE_SIZE_MAX];
    size_t length;
    int i;

    message.as.state.playerIndex = 1;
    message.as.state.frame = 90;
    message.as.state.count = NET_STATE_HASH_MAX;
    for (i = 0; i < NET_STATE_HASH_MAX; i++) {
        message.as.state.hashes[i] = UINT64_C(0x0102030405060708) * (uint64_t)(i + 1);
    }

    length = EncodeNetMessage(&message, bytes);
    EXPECT(length == 7 + (8 * NET_STATE_HASH_MAX));
    EXPECT(length <= NET_MESSAGE_SIZE_MAX);
    EXPECT(DecodeNetMessage(bytes, length, &decoded));
    EXPECT(decoded.as.state.playerIndex == 1);
    EXPECT(decoded.as.state.frame == 90);
    EXPECT(decoded.as.state.count == NET_STATE_HASH_MAX);
    for (i = 0; i < NET_STATE_HASH_MAX; i++) {
        EXPECT(decoded.as.state.hashes[i] == message.as.state.hashes[i]);
    }

    // The count must match the hashes that follow
    bytes[6] = NET_STATE_HASH_MAX - 1;
    EXPECT(!DecodeNetMessage(bytes, length, &decoded));
}

static void TestDesync(void) {
    NetMessage message = {.type = NET_MESSAGE_DESYNC};
    NetMessage decoded;

    message.as.desync.frame = 210;
    message.as.desync.playerIndex = 3;
    message.as.desync.differences = 0x0103;
    decoded = RoundTrip(&message, 8);
    EXPECT(decoded.as.desync.frame == 210);
    EXPECT(decoded.as.desync.playerIndex == 3);
    EXPECT(decoded.as.desync.differences == 0x0103);
}

static void TestInputs(void) {
    NetMessage message = {.type = NET_MESSAGE_INPUTS};
    NetMessage decoded;
    uint8_t bytes[NET_MESSAGE_SIZE_MAX];
    size_t length;
    int i;

    message.as.inputs.playerIndex = 2;
    message.as.inputs.firstFrame = 70000;
    message.as.inputs.count = NET_INPUT_BATCH_MAX;
    for (i = 0; i < NET_INPUT_BATCH_MAX; i++) {
        message.as.inputs.pads[i].buttons = (uint16_t)(0x8000 | i);
        message.as.inputs.pads[i].stickX = (int8_t)(-80 + i);
        message.as.inputs.pads[i].stickY = (int8_t)(80 - i);
    }

    decoded = RoundTrip(&message, 7 + (4 * NET_INPUT_BATCH_MAX));
    EXPECT(decoded.as.inputs.playerIndex == 2);
    EXPECT(decoded.as.inputs.firstFrame == 70000);
    EXPECT(decoded.as.inputs.count == NET_INPUT_BATCH_MAX);
    for (i = 0; i < NET_INPUT_BATCH_MAX; i++) {
        EXPECT(decoded.as.inputs.pads[i].buttons == (uint16_t)(0x8000 | i));
        EXPECT(decoded.as.inputs.pads[i].stickX == -80 + i);
        EXPECT(decoded.as.inputs.pads[i].stickY == 80 - i);
    }

    // The count must be 1 to the most, and match the pads that follow
    length = EncodeNetMessage(&message, bytes);
    bytes[6] = NET_INPUT_BATCH_MAX - 1;
    EXPECT(!DecodeNetMessage(bytes, length, &decoded));
    bytes[6] = 0;
    EXPECT(!DecodeNetMessage(bytes, 7, &decoded));
    message.as.inputs.count = NET_INPUT_BATCH_MAX + 1;
    EXPECT(EncodeNetMessage(&message, bytes) == 0);
    message.as.inputs.count = 1;
    message.as.inputs.playerIndex = NET_PLAYER_MAX;
    length = EncodeNetMessage(&message, bytes);
    EXPECT(!DecodeNetMessage(bytes, length, &decoded));
}

static void TestLobby(void) {
    NetMessage message = {.type = NET_MESSAGE_LOBBY};
    NetMessage decoded;
    uint8_t bytes[NET_MESSAGE_SIZE_MAX];

    message.as.lobby.playerIndex = 2;
    message.as.lobby.playerCount = 3;
    message.as.lobby.inputDelay = 5;
    message.as.lobby.roundTrips[0] = 0;
    message.as.lobby.roundTrips[1] = 140;
    message.as.lobby.roundTrips[2] = NET_ROUND_TRIP_UNKNOWN;
    strcpy(message.as.lobby.names[1], "Bo");
    decoded = RoundTrip(&message, 4 + (3 * 3) + 2);
    EXPECT(decoded.as.lobby.playerIndex == 2);
    EXPECT(decoded.as.lobby.playerCount == 3);
    EXPECT(decoded.as.lobby.inputDelay == 5);
    EXPECT(decoded.as.lobby.roundTrips[0] == 0);
    EXPECT(decoded.as.lobby.roundTrips[1] == 140);
    EXPECT(decoded.as.lobby.roundTrips[2] == NET_ROUND_TRIP_UNKNOWN);
    // The players that aren't there are unknown
    EXPECT(decoded.as.lobby.roundTrips[3] == NET_ROUND_TRIP_UNKNOWN);
    EXPECT(decoded.as.lobby.names[0][0] == '\0');
    EXPECT(strcmp(decoded.as.lobby.names[1], "Bo") == 0);
    EXPECT(decoded.as.lobby.names[2][0] == '\0' && decoded.as.lobby.names[3][0] == '\0');

    // The receiver's place must be among the players, and the delay within
    // its limit
    message.as.lobby.playerIndex = 3;
    EXPECT(EncodeNetMessage(&message, bytes) == 15);
    EXPECT(!DecodeNetMessage(bytes, 15, &decoded));
    message.as.lobby.playerIndex = 0;
    message.as.lobby.inputDelay = NET_INPUT_DELAY_MAX + 1;
    EXPECT(EncodeNetMessage(&message, bytes) == 15);
    EXPECT(!DecodeNetMessage(bytes, 15, &decoded));
    message.as.lobby.inputDelay = 3;
    message.as.lobby.playerCount = NET_PLAYER_MAX + 1;
    EXPECT(EncodeNetMessage(&message, bytes) == 0);
}

static void TestLeft(void) {
    NetMessage message = {.type = NET_MESSAGE_LEFT};
    NetMessage decoded;
    uint8_t bytes[NET_MESSAGE_SIZE_MAX];

    message.as.left.playerIndex = 3;
    decoded = RoundTrip(&message, 2);
    EXPECT(decoded.as.left.playerIndex == 3);
    message.as.left.playerIndex = NET_PLAYER_MAX;
    EXPECT(EncodeNetMessage(&message, bytes) == 2);
    EXPECT(!DecodeNetMessage(bytes, 2, &decoded));
}

static void TestGolfers(void) {
    NetMessage message = {.type = NET_MESSAGE_GOLFERS};
    NetMessage decoded;
    uint8_t bytes[NET_MESSAGE_SIZE_MAX];
    size_t length;
    int i;

    for (i = 0; i < NET_GOLFER_COUNT; i++) {
        NetGolfer *golfer = &message.as.golfers.golfers[i];

        strcpy(golfer->name, (i == 0) ? "Ten letter" : "Al");
        golfer->body = (uint8_t)i;
        golfer->isLefty = (uint8_t)(i == 3);
        golfer->clubs = 13;
        golfer->drive = (i == 0) ? NET_GOLFER_DRIVE_MAX : NET_GOLFER_DRIVE_MIN;
        golfer->launch = -5;
        golfer->spin = 100;
        golfer->lie = 4;
        golfer->mishit = -3;
    }

    decoded = RoundTrip(&message, 1 + (4 * 10) + 10 + (3 * 2));
    for (i = 0; i < NET_GOLFER_COUNT; i++) {
        const NetGolfer *a = &message.as.golfers.golfers[i];
        const NetGolfer *b = &decoded.as.golfers.golfers[i];

        EXPECT(strcmp(a->name, b->name) == 0);
        EXPECT(a->body == b->body && a->isLefty == b->isLefty && a->clubs == b->clubs);
        EXPECT(a->drive == b->drive && a->launch == b->launch && a->spin == b->spin);
        EXPECT(a->lie == b->lie && a->mishit == b->mishit);
    }

    // Each value must be within its limit, and a name too long isn't sent
    length = EncodeNetMessage(&message, bytes);
    bytes[1 + 1 + 10 + 3] = (uint8_t)(NET_GOLFER_DRIVE_MAX + 1);
    bytes[1 + 1 + 10 + 4] = (uint8_t)((NET_GOLFER_DRIVE_MAX + 1) >> 8);
    EXPECT(!DecodeNetMessage(bytes, length, &decoded));
    length = EncodeNetMessage(&message, bytes);
    bytes[1 + 1 + 10] = NET_GOLFER_BODY_COUNT;
    EXPECT(!DecodeNetMessage(bytes, length, &decoded));
    length = EncodeNetMessage(&message, bytes);
    EXPECT(!DecodeNetMessage(bytes, length - 1, &decoded));
    // Its room full of letters, with no NUL
    memset(message.as.golfers.golfers[1].name, 'x', sizeof(message.as.golfers.golfers[1].name));
    EXPECT(EncodeNetMessage(&message, bytes) == 0);
}

static void TestPing(void) {
    NetMessage message = {.type = NET_MESSAGE_PING};
    NetMessage decoded;

    message.as.ping.roundTrip = 65000;
    message.as.ping.variance = 12;
    decoded = RoundTrip(&message, 5);
    EXPECT(decoded.as.ping.roundTrip == 65000);
    EXPECT(decoded.as.ping.variance == 12);
}

// The input delay covers the slowest trip between two players, through the
// hub, and a frame to send in, within its limits
static void TestChoosesInputDelay(void) {
    static const int none[NET_PLAYER_MAX] = {0, 0, 0, 0};
    static const int straight[2] = {0, 60};
    static const int relayed[3] = {70, 70, 70};
    static const int far[3] = {20, 120, 130};
    static const int jitter[3] = {5, 20, 20};
    static const int awful[2] = {900, 900};

    // On one machine, the least
    EXPECT(ChooseInputDelay(none, none, 4) == 2);
    // Straight, host to guest is half the guest's round trip: 30 ms is a
    // frame, and a frame more
    EXPECT(ChooseInputDelay(straight, none, 2) == 2);
    // Through a relay, guest to guest is 70 ms, 3 frames, and one more
    EXPECT(ChooseInputDelay(relayed, none, 3) == 4);
    // The two far players' trip with some of their variance: 135 ms, 5
    // frames, and one
    EXPECT(ChooseInputDelay(far, jitter, 3) == 6);
    // Too slow to play well, the most
    EXPECT(ChooseInputDelay(awful, none, 2) == 10);
    // One player has nobody to trade with
    EXPECT(ChooseInputDelay(awful, none, 1) == 2);
}

static void TestChoosesWatchDelay(void) {
    // Twice the input delay, at least a few frames, and no more than a
    // session may have
    EXPECT(ChooseWatchDelay(0) == 4);
    EXPECT(ChooseWatchDelay(2) == 4);
    EXPECT(ChooseWatchDelay(6) == 12);
    EXPECT(ChooseWatchDelay(NET_INPUT_DELAY_MAX) == NET_INPUT_DELAY_MAX);
}

static void TestMakesNamesUnique(void) {
    char taken[NET_PLAYER_MAX][NET_NAME_SIZE] = {"Mario", "mario 2", "", "Peach"};
    char name[NET_NAME_SIZE];

    // A name nobody has stays
    strcpy(name, "Luigi");
    MakeNetNameUnique(name, (const char (*)[NET_NAME_SIZE])taken, 4);
    EXPECT(strcmp(name, "Luigi") == 0);
    // Whatever the case, the first number free
    strcpy(name, "MARIO");
    MakeNetNameUnique(name, (const char (*)[NET_NAME_SIZE])taken, 4);
    EXPECT(strcmp(name, "MARIO 3") == 0);
    strcpy(name, "Peach");
    MakeNetNameUnique(name, (const char (*)[NET_NAME_SIZE])taken, 4);
    EXPECT(strcmp(name, "Peach 2") == 0);
    // Only the players given count
    strcpy(name, "Peach");
    MakeNetNameUnique(name, (const char (*)[NET_NAME_SIZE])taken, 3);
    EXPECT(strcmp(name, "Peach") == 0);
    // No name stays none, though another player has none
    name[0] = '\0';
    MakeNetNameUnique(name, (const char (*)[NET_NAME_SIZE])taken, 4);
    EXPECT(name[0] == '\0');
    // A long name gives way to its number, without a space before it
    strcpy(taken[0], "ABCDEFGHIJKLMNOP");
    strcpy(name, "abcdefghijklmnop");
    MakeNetNameUnique(name, (const char (*)[NET_NAME_SIZE])taken, 1);
    EXPECT(strcmp(name, "abcdefghijklmn 2") == 0);
    strcpy(taken[0], "Toad Toad Toad X");
    strcpy(name, "Toad Toad Toad X");
    MakeNetNameUnique(name, (const char (*)[NET_NAME_SIZE])taken, 1);
    EXPECT(strcmp(name, "Toad Toad Toad 2") == 0);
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
    TestOtherVersionsHello();
    TestNames();
    TestInputBytes();
    TestStart();
    TestRefusesBadStart();
    TestSave();
    TestState();
    TestDesync();
    TestInputs();
    TestLobby();
    TestPing();
    TestGolfers();
    TestLeft();
    TestChoosesInputDelay();
    TestChoosesWatchDelay();
    TestMakesNamesUnique();
    TestRefusesOthers();
    return ReportTestResults("net_protocol_test");
}
