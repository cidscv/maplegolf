/*
 * Online play: every player's machine runs the whole game, and the game on
 * each reads the same controllers on each of its frames, so that they all
 * play out the same. Each player sends their controller for a frame a few
 * frames before the game needs it, the input delay, and the game waits, if
 * it must, until every player's has come.
 *
 * One player hosts: the others connect to them, straight or through a
 * relay server's room (see net_link.h), and the host passes each player's
 * controllers on to the rest.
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
    // Through a relay: its name or address, with a port if not the default,
    // or NULL to connect straight to the host
    const char *relayAddress;
    const char *roomCode; // Through a relay, the room to join, or NULL to host
    // For a host through a relay: shows the room's code, for the others
    void (*showRoomCode)(const char *code);
    int playerCount; // For a host: the players, itself included, to wait for
    int inputDelay; // For a host: in the game's frames
    // Which every player's must match, or the games would differ
    uint32_t romChecksum;
    uint32_t buildChecksum;
    // For a host: the save that every player's game starts from
    const uint8_t *save;
    uint32_t saveSize; // 0 for none
} NetplayOptions;

// The game's frames between checks that the games' states are the same
#define NETPLAY_CHECK_FRAMES 30

typedef enum NetplayFrame {
    NETPLAY_FRAME_READY, // Every player's controller for the frame is here
    NETPLAY_FRAME_WAITING,
    NETPLAY_FRAME_LOST, // A player whose controller is missing has left
    NETPLAY_FRAME_DESYNCED, // The games' states have gone their separate ways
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

// The save that every player's game starts from, which the host sent, or
// NULL with size 0 for none. It lasts until StopNetplay.
const uint8_t *GetNetplaySave(uint32_t *size);

// Notes the hashes of the game's state at the end of a frame, the whole
// state's first, from the game's thread. Every NETPLAY_CHECK_FRAMES frames,
// the host compares every player's.
void NoteNetplayState(long frame, const uint64_t *hashes, int count);

// Where the games went their separate ways: the first frame found to differ,
// the first player whose state differs from the host's, and a bit for each
// hash that differs. Gives false if they haven't.
// Whether the connection to the relay server went, which ends the session
// as a player leaving does
bool HasNetplayLostRelay(void);

// Why StartNetplay failed, as a sentence for the player; NULL if it didn't,
// or if the player stopped it
const char *GetNetplayProblem(void);

bool GetNetplayDesync(long *frame, int *playerIndex, uint16_t *differences);

#endif
