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
#include "relay_protocol.h"

#define NETPLAY_DEFAULT_PORT 27064
#define NETPLAY_DEFAULT_INPUT_DELAY 3

typedef struct NetplayOptions {
    const char *joinAddress; // The host's name or address to join, or NULL to host
    uint16_t port; // The host's port
    // Through a relay: its name or address, with a port if not the default,
    // or NULL to connect straight to the host
    const char *relayAddress;
    const char *roomCode; // Through a relay, the room to join, or NULL to host
    // For a host: the players, itself included, that start the session once
    // they've joined; or, when the host chooses when to start, the most
    int playerCount;
    bool isStartChosen; // For a host: whether its wait chooses when to start
    int inputDelay; // For a host: in the game's frames
    // Which every player's must match, or the games would differ
    uint32_t romChecksum;
    uint32_t buildChecksum;
    // For a host: the save that every player's game starts from
    const uint8_t *save;
    uint32_t saveSize; // 0 for none
    // How long to wait for news between asks of the wait, in milliseconds;
    // 0 when the wait takes its own time, as a menu's frame does
    int waitMs;
} NetplayOptions;

// Who has gathered while a session waits to start, for a lobby to show
typedef struct NetplayLobby {
    bool isHost;
    // For a host, whether guests can come: it listens, or the relay has
    // made its room; for a guest, whether it's reached the host
    bool isOpen;
    char roomCode[RELAY_CODE_LENGTH + 1]; // For a host through a relay, once open
    int playerCount; // Players gathered, the host included; 0 while unknown
    int playerIndex; // The local player's place among them, the host's 0
} NetplayLobby;

typedef enum NetplayWaitAnswer {
    NETPLAY_WAIT_ON,
    NETPLAY_WAIT_STOP, // Give up the session
    NETPLAY_WAIT_START, // For a host that chooses: start with who's here
} NetplayWaitAnswer;

// Asked between waits for news while the session gathers
typedef NetplayWaitAnswer (*NetplayWait)(const NetplayLobby *lobby);

// A wait for news that suits a wait that takes no time of its own
#define NETPLAY_WAIT_MS 50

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

// Hosts or joins a session, as the options say, and waits until it starts,
// asking wait between waits. A host starts once the players have joined, or
// when wait says to, with another player at least, if it chooses. Logs why
// and gives false if it can't, or if wait says to stop.
bool StartNetplay(const NetplayOptions *options, NetplayWait wait);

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

// Whether the connection to the relay server went, which ends the session
// as a player leaving does
bool HasNetplayLostRelay(void);

// Why StartNetplay failed, as a sentence for the player; NULL if it didn't,
// or if the player stopped it
const char *GetNetplayProblem(void);

// Where the games went their separate ways: the first frame found to differ,
// the first player whose state differs from the host's, and a bit for each
// hash that differs. Gives false if they haven't.
bool GetNetplayDesync(long *frame, int *playerIndex, uint16_t *differences);

#endif
