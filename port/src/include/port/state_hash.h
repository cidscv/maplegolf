/*
 * Fingerprints of the game's state, which machines playing the same game
 * compare to find where they went their separate ways, and which runs of a
 * recording compare to show that the host doesn't change what happens.
 * Each part is a group of the game's variables that hold no pointers, so
 * that the hashes don't depend on where the host put anything.
 */

#ifndef PORT_STATE_HASH_H
#define PORT_STATE_HASH_H

#include <stdint.h>

typedef enum StatePart {
    STATE_PART_RANDOM, // Both random generators
    STATE_PART_GAME, // The game's settings, its step and its hole
    STATE_PART_PLAYERS,
    STATE_PART_SHOT, // The shot being set up and its simulation
    STATE_PART_BALL, // The ball's flight, bounces and roll
    STATE_PART_RESULTS, // The round's statistics, bets and standings
    STATE_PART_MENUS,
    STATE_PART_CONTROLLERS, // The readings and their repeats
    STATE_PART_COUNT
} StatePart;

typedef struct StateHash {
    uint64_t whole; // All of the parts together
    uint64_t parts[STATE_PART_COUNT];
} StateHash;

// The game's state now, which only the game's thread may read
void HashGameState(StateHash *hash);

// A part's name, for logs
const char *NameStatePart(StatePart part);

#endif
