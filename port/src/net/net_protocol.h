/*
 * Online play's messages, as they go over the network: each a type byte and
 * fixed fields, in little-endian order. Through a relay server, they go
 * inside the relay's own messages (see relay_protocol.h), unread.
 *
 * A player joining says hello, with checksums of their ROM and their build;
 * the host tells everyone waiting who's there as players come and go, and
 * once it chooses to start, sends its save and starts the session, telling
 * each player their number. From then on, each player sends their
 * controller for each of the game's frames, and the host passes every
 * player's on to the others. Every so often, each player sends hashes of
 * the game's state at a frame, and the host, if they differ, tells everyone
 * that the games have gone their separate ways.
 */

#ifndef NET_PROTOCOL_H
#define NET_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// "MG64", which a hello starts with, so that a stray packet isn't taken for one
#define NET_MAGIC 0x3436474Du
// Changes whenever a message does, so that different builds don't play
#define NET_PROTOCOL_VERSION 3

#define NET_PLAYER_MAX 4
// Frames of input delay that a session may ask for
#define NET_INPUT_DELAY_MAX 30
// The most bytes of save that the host sends
#define NET_SAVE_SIZE_MAX 0x8000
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
        } hello;

        struct {
            uint8_t playerIndex; // The receiver's
            uint8_t playerCount;
            uint8_t inputDelay;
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
            uint8_t playerIndex; // The receiver's place while waiting
            uint8_t playerCount; // Players waiting, the host included
        } lobby;
    } as;
} NetMessage;

// The most bytes that a message takes, but for a save, which takes its
// bytes more
#define NET_MESSAGE_SIZE_MAX 80
#define NET_SAVE_MESSAGE_SIZE_MAX (5 + NET_SAVE_SIZE_MAX)

// Writes the message into bytes, which hold NET_MESSAGE_SIZE_MAX, or
// NET_SAVE_MESSAGE_SIZE_MAX for a save, and gives its length
size_t EncodeNetMessage(const NetMessage *message, uint8_t *bytes);

// Reads a message, and gives false if the bytes aren't one. A save's bytes
// stay in bytes.
bool DecodeNetMessage(const uint8_t *bytes, size_t length, NetMessage *message);

// Why a host refused, for a log
const char *DescribeNetRefusal(uint8_t reason);

#endif
