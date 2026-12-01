/*
 * The links between a game and the others in its session, over which
 * netplay.c sends its messages, in order and resent when lost. A link is a
 * number: a guest's one link, to the host, is 0, and the host's links to
 * its guests are 1 and up.
 *
 * The links go either straight between the games, where the host listens
 * on a port that the guests can reach, or through a relay server, where
 * every game connects to the relay, and the host's game makes a room there
 * that the guests join by its code. Either way, netplay.c sees the same
 * links.
 */

#ifndef NET_LINK_H
#define NET_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "relay_protocol.h"

// A host's links to its guests are 1 to NET_LINK_MAX - 1
#define NET_LINK_MAX (RELAY_GUEST_MAX + 1)

typedef enum NetLinkEventType {
    NET_LINK_CONNECTED, // A link is up: to the host, or from a new guest
    NET_LINK_RECEIVED, // A message came over a link
    NET_LINK_CLOSED, // A link is down, or never came up
    NET_LINK_ROOM_OPENED, // For a host through a relay: the room's code
    NET_LINK_REFUSED, // The relay refused to make or join a room
    // The relay is gone, not by closing the room, after each link's CLOSED
    NET_LINK_RELAY_LOST,
    // For a guest through a relay: it's in the room, which waits for a host
    NET_LINK_HOST_AWAY,
} NetLinkEventType;

typedef struct NetLinkEvent {
    NetLinkEventType type;
    int link;
    // For RECEIVED, the message, until the next poll
    const uint8_t *bytes;
    size_t size;
    char code[RELAY_CODE_LENGTH + 1]; // For ROOM_OPENED
    uint8_t refusal; // For REFUSED, a RelayRefusal
} NetLinkEvent;

// Starts the network, before any links
bool StartNetLinks(void);

// For a host: listens on a port for guests to connect straight to it
bool ListenForNetLinks(uint16_t port);

// For a guest: connects straight to the host, which link 0 is once
// CONNECTED; false if the name can't be found
bool ConnectNetLink(const char *name, uint16_t port);

// For a host: connects to a relay and asks it for a room, whose code comes
// as ROOM_OPENED, after which guests come as on a port
bool OpenRelayRoom(const char *relayName, uint16_t relayPort);

// For a guest: connects to a relay and asks to join the room with a code;
// link 0 is the host once CONNECTED
bool JoinRelayRoom(const char *relayName, uint16_t relayPort, const char *code);

// For a game that was in a relay's room: connects to the relay and comes
// back to the room by its token, as its host, with ROOM_OPENED, if the
// host's place is its to take, or else as a guest, with link 0's CONNECTED,
// maybe after HOST_AWAY
bool ReturnToRelayRoom(const char *relayName, uint16_t relayPort, const char *code, uint64_t token);

// The token that brings this game back to the relay's room, once in it,
// or 0
uint64_t GetRelayRoomToken(void);

// Whether this game is coming back to the relay's room, which keeps the
// host's place for it when it leaves; until the links stop
void SetNetLinksReturning(bool isReturning);

// Waits up to a time for the next event, and gives false if none came
bool PollNetLinks(int timeoutMs, NetLinkEvent *event);

// How a message goes: reliably, resent until it arrives, and in order with
// the others so sent; or at once, perhaps not at all, as for a message that
// the next one repeats
typedef enum NetLinkDelivery {
    NET_LINK_RELIABLE,
    NET_LINK_UNRELIABLE,
} NetLinkDelivery;

// Sends a message over a link that is up
void SendOverNetLink(int link, const uint8_t *bytes, size_t size, NetLinkDelivery delivery);

// For a guest: sends a message to the host, and through a relay, to every
// other guest at once, as from the guest's link to each
void SendToEveryNetLink(const uint8_t *bytes, size_t size, NetLinkDelivery delivery);

// Whether a guest's message to every link reaches every other game itself,
// through a relay, so that the host needn't pass it on
bool DoNetLinksReachEveryone(void);

// The round trip, in milliseconds, and its variance, to the hub that the
// link's messages go through: the relay, through one; or, straight, the
// other end of the link. False while there's no such connection.
bool GetNetLinkRoundTrip(int link, int *roundTripMs, int *varianceMs);

// Closes a link once what was sent over it has gone
void CloseNetLink(int link);

// Sends what waits to be sent, without waiting
void FlushNetLinks(void);

// Closes every link, waiting a short time for the others to hear of it,
// and stops the network
void StopNetLinks(void);

#endif
