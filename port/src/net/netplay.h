/*
 * Online play: every player's machine runs the whole game, and the game on
 * each reads the same controllers on each of its frames, so that they all
 * play out the same. Each player sends their controller for a frame a few
 * frames before the game needs it, the input delay, and the game waits, if
 * it must, until every player's has come.
 *
 * One player hosts: the others connect to them, and the host passes each
 * player's controllers on to the rest. A relay server is to take that part
 * later, for players who can't reach each other.
 */

#ifndef NETPLAY_H
#define NETPLAY_H

#include <stdbool.h>
#include <stdint.h>

#include "net_protocol.h"

#define NETPLAY_DEFAULT_PORT 27064
#define NETPLAY_DEFAULT_INPUT_DELAY 3

typedef struct NetplayOptions {
    const char *joinAddress; // The host's name or address to join, or NULL to host
    uint16_t port; // The host's port
    int playerCount; // For a host: the players, itself included, to wait for
    int inputDelay; // For a host: in the game's frames
} NetplayOptions;

typedef enum NetplayFrame {
    NETPLAY_FRAME_READY, // Every player's controller for the frame is here
    NETPLAY_FRAME_WAITING,
    NETPLAY_FRAME_LOST, // A player whose controller is missing has left
} NetplayFrame;

// Fills in the local player's controller for a frame
typedef void (*TakeLocalPad)(long frame, NetPad *pad);

// Hosts or joins a session, as the options say, and waits until every player
// has joined, asking shouldStop between waits. Logs why and gives false if it
// can't, or if shouldStop says to stop.
bool StartNetplay(const NetplayOptions *options, bool (*shouldStop)(void));

// Leaves the session, if there is one
void StopNetplay(void);

bool IsNetplayActive(void);
int GetNetplayPlayerIndex(void);
int GetNetplayPlayerCount(void);

// Before each retrace: sends the local player's controllers up to the input
// delay past nextFrame, the game's next, taking each with take, hears from
// the others, and tells whether the game can play nextFrame
NetplayFrame PrepareNetplayFrame(long nextFrame, TakeLocalPad take);

// Waits up to timeoutMs for news from the others
void WaitForNetplay(int timeoutMs);

// The player whose controller nextFrame waits for, for a log
int FindMissingNetplayPlayer(long frame);

// A player's controller for a frame, from any thread. Gives false if it
// isn't here.
bool GetNetplayPad(long frame, int playerIndex, NetPad *pad);

#endif
