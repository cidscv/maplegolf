/*
 * The relay server's messages, as they go over the network between it and
 * the players' games: each a type byte and fixed fields, in little-endian
 * order. The relay knows nothing of the game: it carries the game's own
 * messages, net_protocol.h's, inside its DATA messages.
 *
 * The host's game asks the relay to create a room, and gets the room's
 * code, which the host tells the other players. Each of them asks to join
 * the room by its code, and gets a place in it, numbered from 1; the host's
 * game hears of each who joins or leaves, by their place. From then on, a
 * guest's DATA goes to the host, marked with the guest's place, and the
 * host's goes to the guest whose place it names. A guest's DATA for
 * everyone goes to the host and every other guest at once, marked with the
 * guest's place, which saves the host passing it on: the game sends its
 * controllers so, which the others need soonest.
 *
 * Each game in a room gets a token, a secret that brings it back to the
 * room after its game restarts, as every game does when a session ends.
 * When the host's game goes, the relay lets the guests go, telling them the
 * room is held, and keeps the room for a while: for the host, if it said
 * that it's coming back, or else for whichever of its games comes back
 * first, which takes the host's place. A game that comes back, or joins,
 * while the host's place is empty waits in the room until the host comes.
 * A room that nobody hosts for long enough closes.
 */

#ifndef RELAY_PROTOCOL_H
#define RELAY_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// "MGRL", which a create or a join starts with
#define RELAY_MAGIC 0x4C52474Du
// Changes whenever a message does
#define RELAY_PROTOCOL_VERSION 2
#define RELAY_DEFAULT_PORT 27064

// A room's code: letters that can't be taken for others, nor make words
#define RELAY_CODE_LENGTH 5
#define RELAY_CODE_LETTERS "BCDFGHJKLMNPQRSTVWXZ"
// The guests' places in a room, 1 to RELAY_GUEST_MAX: more than a game has
// players, so that the host can tell those who come late why it can't
// take them
#define RELAY_GUEST_MAX 7
// From a guest, the place of a DATA for the host and every other guest
#define RELAY_PLACE_EVERYONE 0xFF

// The most bytes that a DATA message carries
#define RELAY_PAYLOAD_MAX 0x8100
// The most bytes of any message
#define RELAY_MESSAGE_SIZE_MAX (2 + RELAY_PAYLOAD_MAX)

typedef enum RelayMessageType {
    RELAY_MESSAGE_CREATE = 1, // From a host's game: make a room
    RELAY_MESSAGE_JOIN = 2, // From a guest's game: join the room with a code
    RELAY_MESSAGE_CREATED = 3, // To the host: the room's code
    RELAY_MESSAGE_JOINED = 4, // To a guest: they're in the room
    RELAY_MESSAGE_REFUSED = 5, // To either: why not, before letting them go
    RELAY_MESSAGE_GUEST_JOINED = 6, // To the host: a guest took a place
    RELAY_MESSAGE_GUEST_LEFT = 7, // To the host: a guest's place is free
    RELAY_MESSAGE_DATA = 8, // The game's own messages, either way
    RELAY_MESSAGE_KICK = 9, // From the host: let a guest go
    // From a game that was in a room: back in, by its token, as the host if
    // the host's place is its to take, or else as a guest
    RELAY_MESSAGE_RETURN = 10,
    // To a game: it's in the room, which waits for its host
    RELAY_MESSAGE_WAITING = 11,
} RelayMessageType;

typedef enum RelayRefusal {
    RELAY_REFUSAL_NO_ROOM = 1, // No room has the code
    RELAY_REFUSAL_ROOM_FULL = 2,
    RELAY_REFUSAL_VERSION = 3, // The game speaks another version of this
    RELAY_REFUSAL_SERVER_FULL = 4, // The relay has as many rooms as it takes
    RELAY_REFUSAL_MALFORMED = 5,
} RelayRefusal;

// Why the relay lets a game go, as ENet's disconnection data
typedef enum RelayGoodbye {
    RELAY_GOODBYE_NONE = 0, // A refusal, which a REFUSED message says
    RELAY_GOODBYE_ROOM_CLOSED = 1, // The host left, or let the guest go
    RELAY_GOODBYE_STOPPING = 2, // The relay is shutting down
    RELAY_GOODBYE_IDLE = 3, // The game made or joined no room in time
    // From a host's game: it's coming back to the room, so hold its place
    RELAY_GOODBYE_RETURNING = 4,
    // To a guest: the host has gone, and the room is held for its return
    RELAY_GOODBYE_ROOM_HELD = 5,
} RelayGoodbye;

typedef struct RelayMessage {
    RelayMessageType type;

    union {
        struct {
            uint32_t magic;
            uint8_t version;
        } create;

        struct {
            uint32_t magic;
            uint8_t version;
            char code[RELAY_CODE_LENGTH + 1]; // Ends with a zero
        } join;

        struct {
            uint32_t magic;
            uint8_t version;
            char code[RELAY_CODE_LENGTH + 1]; // Ends with a zero
            uint64_t token;
        } returning;

        struct {
            char code[RELAY_CODE_LENGTH + 1];
            uint64_t token; // The host's, to come back with
        } created;

        struct {
            uint64_t token; // The guest's, to come back with
        } joined;

        struct {
            uint8_t reason;
        } refused;

        struct {
            uint8_t place;
        } guest; // GUEST_JOINED, GUEST_LEFT and KICK

        struct {
            // To or from the host, the guest's place. From a guest, 0, or
            // RELAY_PLACE_EVERYONE; to a guest, 0 from the host, or the
            // place of the guest whose DATA for everyone it is
            uint8_t place;
            const uint8_t *bytes; // In the encoded message, when decoded
            size_t size;
        } data;
    } as;
} RelayMessage;

// Writes a message to bytes, which holds RELAY_MESSAGE_SIZE_MAX, and gives
// its size, or 0 if the message can't be written
size_t EncodeRelayMessage(const RelayMessage *message, uint8_t *bytes);

// Reads a message of a known type, whole and of the right size. A DATA
// message's bytes point into the given bytes.
bool DecodeRelayMessage(const uint8_t *bytes, size_t size, RelayMessage *message);

// Whether a code has the right length and letters, in capitals
bool IsRelayCode(const char *code);

// Puts a code that a player typed into capitals, without spaces, in
// normalized, which holds RELAY_CODE_LENGTH + 1; false if it isn't a code
bool NormalizeRelayCode(const char *typed, char *normalized);

// Says why the relay refused, for the player
const char *DescribeRelayRefusal(uint8_t reason);

#endif
