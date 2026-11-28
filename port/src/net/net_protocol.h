/*
 * Online play's messages, as they go over the network: each a type byte and
 * fixed fields, in little-endian order. The relay server will read them too,
 * so this knows nothing of the game.
 *
 * A player joining says hello; the host, once everyone has, starts the
 * session, telling each player their number. From then on, each player sends
 * their controller for each of the game's frames, and the host passes every
 * player's on to the others.
 */

#ifndef NET_PROTOCOL_H
#define NET_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// "MG64", which a hello starts with, so that a stray packet isn't taken for one
#define NET_MAGIC 0x3436474Du
// Changes whenever a message does, so that different builds don't play
#define NET_PROTOCOL_VERSION 1

#define NET_PLAYER_MAX 4
// Frames of input delay that a session may ask for
#define NET_INPUT_DELAY_MAX 30

typedef enum NetMessageType {
    NET_MESSAGE_HELLO = 1,
    NET_MESSAGE_START = 2,
    NET_MESSAGE_INPUT = 3,
    NET_MESSAGE_REFUSE = 4,
} NetMessageType;

typedef enum NetRefusal {
    NET_REFUSAL_VERSION = 1, // Another build
    NET_REFUSAL_FULL = 2, // Every place is taken, or the session has started
    NET_REFUSAL_MALFORMED = 3,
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
    } as;
} NetMessage;

// The most bytes that a message takes
#define NET_MESSAGE_SIZE_MAX 16

// Writes the message into bytes, which hold NET_MESSAGE_SIZE_MAX, and gives
// its length
size_t EncodeNetMessage(const NetMessage *message, uint8_t *bytes);

// Reads a message, and gives false if the bytes aren't one
bool DecodeNetMessage(const uint8_t *bytes, size_t length, NetMessage *message);

// Why a host refused, for a log
const char *DescribeNetRefusal(uint8_t reason);

#endif
