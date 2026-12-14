/*
 * Online play's messages, as they go over the network: each a type byte and
 * fixed fields, in little-endian order. Through a relay server, they go
 * inside the relay's own messages (see relay_protocol.h), unread.
 *
 * A player joining says hello, with checksums of their ROM and their build,
 * and the name they go by;
 * the host tells everyone waiting who's there as players come and go, and
 * once it chooses to start, sends its save and starts the session, telling
 * each player their number, with the Game Boy Color golfers that every game
 * plays with. While they wait, each guest tells the host its
 * round trip to the relay or the host, which the host passes on, and from
 * which it can choose the input delay. From then on, each player sends their
 * controller for each of the game's frames, reliably, and with it, at once
 * but perhaps lost, its last few frames' again, so that one lost packet
 * doesn't hold the others up while it's resent. The host passes every
 * player's on to the others, unless a relay does. Every so often, each player sends hashes of
 * the game's state at a frame, and the host, if they differ, tells everyone
 * that the games have gone their separate ways, or who has left.
 */

#ifndef NET_PROTOCOL_H
#define NET_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// "MG64", which a hello starts with, so that a stray packet isn't taken for one
#define NET_MAGIC 0x3436474Du
// Changes whenever a message does, so that different builds don't play
#define NET_PROTOCOL_VERSION 7

#define NET_PLAYER_MAX 4
// Frames of input delay that a session may ask for
#define NET_INPUT_DELAY_MAX 30
// The most bytes of save that the host sends
#define NET_SAVE_SIZE_MAX 0x8000
// The most bytes of a player's name, which are printable ASCII, and its
// room with a NUL
#define NET_NAME_MAX 16
#define NET_NAME_SIZE (NET_NAME_MAX + 1)

// The Game Boy Color golfers that the host sends, which every game plays
// with, and their limits
#define NET_GOLFER_COUNT 4
#define NET_GOLFER_NAME_MAX 10
#define NET_GOLFER_BODY_COUNT 4
#define NET_GOLFER_CLUBS_COUNT 14
#define NET_GOLFER_DRIVE_MIN 150
#define NET_GOLFER_DRIVE_MAX 400

typedef struct NetGolfer {
    char name[NET_GOLFER_NAME_MAX + 1]; // Printable ASCII
    uint8_t body;
    uint8_t isLefty;
    uint8_t clubs;
    uint16_t drive;
    int8_t launch; // -5 to 5
    int8_t spin; // -100 to 100
    int8_t lie; // -4 to 4
    int8_t mishit; // -3 to 4
} NetGolfer;

// A round trip that isn't known, in a LOBBY message
#define NET_ROUND_TRIP_UNKNOWN 0xFFFF

// The most frames of one player's controller in an INPUTS message
#define NET_INPUT_BATCH_MAX 8
// The most hashes in a state message: the whole state's and its parts'
#define NET_STATE_HASH_MAX 9

typedef enum NetMessageType {
    NET_MESSAGE_HELLO = 1,
    NET_MESSAGE_START = 2,
    NET_MESSAGE_INPUT = 3,
    NET_MESSAGE_REFUSE = 4,
    NET_MESSAGE_SAVE = 5,
    NET_MESSAGE_STATE = 6,
    NET_MESSAGE_DESYNC = 7,
    NET_MESSAGE_LOBBY = 8,
    NET_MESSAGE_INPUTS = 9,
    NET_MESSAGE_PING = 10,
    NET_MESSAGE_LEFT = 11,
    NET_MESSAGE_GOLFERS = 12,
} NetMessageType;

typedef enum NetRefusal {
    NET_REFUSAL_VERSION = 1, // Another build
    NET_REFUSAL_FULL = 2, // Every place is taken, or the session has started
    NET_REFUSAL_MALFORMED = 3,
    NET_REFUSAL_ROM = 4, // Another ROM
    NET_REFUSAL_BUILD = 5, // Another build of the port
} NetRefusal;

// A controller as the N64 reads it
typedef struct NetPad {
    uint16_t buttons;
    int8_t stickX;
    int8_t stickY;
} NetPad;

typedef struct NetMessage {
    NetMessageType type;

    union {
        struct {
            uint32_t magic;
            uint16_t version;
            uint32_t romChecksum;
            uint32_t buildChecksum;
            char name[NET_NAME_SIZE]; // Empty for none
        } hello;

        struct {
            uint8_t playerIndex; // The receiver's
            uint8_t playerCount;
            uint8_t inputDelay;
            uint32_t gameOptions; // The host's, which every game plays by
            // Golf mode's input delay for the players who watch another's
            // turn, while the player taking it has none; 0 for no golf mode
            uint8_t watchDelay;
        } start;

        struct {
            uint8_t playerIndex;
            uint32_t frame;
            NetPad pad;
        } input;

        struct {
            uint8_t reason; // A NetRefusal
        } refuse;

        struct {
            const uint8_t *bytes; // Into the packet, when decoded
            uint32_t size; // 0 for no save
        } save;

        struct {
            uint8_t playerIndex;
            uint32_t frame;
            uint8_t count;
            uint64_t hashes[NET_STATE_HASH_MAX]; // The whole state's first
        } state;

        struct {
            uint32_t frame;
            uint8_t playerIndex; // The first whose state differs from the host's
            uint16_t differences; // A bit for each hash that differs
        } desync;

        struct {
            uint8_t playerIndex;
            uint32_t firstFrame;
            uint8_t count; // 1 to NET_INPUT_BATCH_MAX
            NetPad pads[NET_INPUT_BATCH_MAX]; // For firstFrame and those after
        } inputs;

        struct {
            uint8_t playerIndex; // The receiver's place while waiting
            uint8_t playerCount; // Players waiting, the host included
            uint8_t inputDelay; // That the session would start with now
            // Each player's round trip to the hub, the relay or the host, in
            // milliseconds, or NET_ROUND_TRIP_UNKNOWN
            uint16_t roundTrips[NET_PLAYER_MAX];
            char names[NET_PLAYER_MAX][NET_NAME_SIZE]; // Empty for none
        } lobby;

        struct {
            uint8_t playerIndex; // From the host: who has left the session
        } left;

        struct {
            NetGolfer golfers[NET_GOLFER_COUNT];
        } golfers;

        struct {
            // From a guest while waiting: its round trip to the hub, and the
            // round trip's variance, in milliseconds
            uint16_t roundTrip;
            uint16_t variance;
        } ping;
    } as;
} NetMessage;

// The most bytes that a message takes, but for a save, which takes its
// bytes more
#define NET_MESSAGE_SIZE_MAX 128
#define NET_SAVE_MESSAGE_SIZE_MAX (5 + NET_SAVE_SIZE_MAX)

// Writes the message into bytes, which hold NET_MESSAGE_SIZE_MAX, or
// NET_SAVE_MESSAGE_SIZE_MAX for a save, and gives its length
size_t EncodeNetMessage(const NetMessage *message, uint8_t *bytes);

// Reads a message, and gives false if the bytes aren't one. A save's bytes
// stay in bytes.
bool DecodeNetMessage(const uint8_t *bytes, size_t length, NetMessage *message);

// Makes a name fit to send: printable ASCII, other characters becoming
// '?', without spaces at its ends, and cut to NET_NAME_MAX bytes
void CleanNetName(const char *name, char clean[NET_NAME_SIZE]);
// Makes a name that another player already has, whatever its letters' case,
// the first of "name 2", "name 3" and so on that nobody has, cut to fit
// NET_NAME_MAX bytes; an empty name, for none, stays as it is
void MakeNetNameUnique(
    char name[NET_NAME_SIZE],
    const char (*taken)[NET_NAME_SIZE],
    int takenCount
);

// The input delay, in frames, that covers the slowest trip between two of
// the players, each with their round trip to the hub, the relay or the
// host (the host's own 0, straight), and its variance, in milliseconds
int ChooseInputDelay(const int *roundTrips, const int *variances, int playerCount);
// Golf mode's delay for the players watching a turn, from the session's
// input delay: enough that the player taking it never waits for them
int ChooseWatchDelay(int inputDelay);

// Why a host refused, for a log
const char *DescribeNetRefusal(uint8_t reason);

#endif
