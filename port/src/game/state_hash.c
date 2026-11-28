#include "port/state_hash.h"

#include <stddef.h>
#include <ultra64.h>

#include "controllers/controller.h"
#include "math/math_util.h"
#include "menus/main_menu.h"
#include "menus/menu.h"
#include "menus/menu_memory.h"
#include "port/kmc.h"
#include "round/game_state.h"
#include "round/player.h"
#include "round/play.h"
#include "round/round_stats.h"
#include "round/tournament.h"
#include "round/turn.h"
#include "shot/ball_simulation.h"
#include "shot/current_shot.h"
#include "shot/shot_simulation.h"
#include "system/main.h"

// FNV-1a's 64-bit offset basis and prime
#define HASH_START UINT64_C(0xCBF29CE484222325)
#define HASH_PRIME UINT64_C(0x00000100000001B3)

static uint64_t HashBytes(uint64_t hash, const volatile void *start, size_t size) {
    const volatile uint8_t *byte = start;
    size_t i;

    for (i = 0; i < size; i++) {
        hash = (hash ^ byte[i]) * HASH_PRIME;
    }

    return hash;
}

#define HashVariable(hash, variable) HashBytes((hash), &(variable), sizeof(variable))

static uint64_t HashRandom(void) {
    s32 seed = PcGetRandomSeed();
    unsigned int kmcState = GetKmcRandomState();
    uint64_t hash = HashVariable(HASH_START, seed);

    return HashVariable(hash, kmcState);
}

static uint64_t HashGame(void) {
    uint64_t hash = HashVariable(HASH_START, g_GameState);

    hash = HashVariable(hash, g_BackedUpGameState);
    return HashVariable(hash, g_FrameCount);
}

static uint64_t HashPlayers(void) {
    uint64_t hash = HashVariable(HASH_START, g_Players);

    hash = HashVariable(hash, g_SavedPlayers);
    return HashVariable(hash, g_BackedUpPlayers);
}

static uint64_t HashShot(void) {
    uint64_t hash = HashVariable(HASH_START, g_CurrentShot);

    hash = HashVariable(hash, g_SavedShots);
    hash = HashVariable(hash, g_SimulatedShot);
    hash = HashVariable(hash, g_LastShotLaunch);
    return HashVariable(hash, g_ShotFlags);
}

static uint64_t HashBall(void) {
    uint64_t hash = HashVariable(HASH_START, g_BallSimulations);

    hash = HashVariable(hash, g_TurnBallSimulation);
    return HashVariable(hash, g_HasShotComeToRest);
}

static uint64_t HashResults(void) {
    uint64_t hash = HashVariable(HASH_START, g_RoundStats);

    hash = HashVariable(hash, g_BetTallies);
    return HashVariable(hash, g_TournamentStandings);
}

static uint64_t HashMenus(void) {
    uint64_t hash = HashVariable(HASH_START, g_MenuScreen);

    hash = HashVariable(hash, g_MenuMemory);
    return HashVariable(hash, g_ChosenPlayerCount);
}

static uint64_t HashControllers(void) {
    uint64_t hash = HashVariable(HASH_START, g_ControllerStates);

    return HashVariable(hash, g_ControllerData);
}

void HashGameState(StateHash *hash) {
    int i;

    hash->parts[STATE_PART_RANDOM] = HashRandom();
    hash->parts[STATE_PART_GAME] = HashGame();
    hash->parts[STATE_PART_PLAYERS] = HashPlayers();
    hash->parts[STATE_PART_SHOT] = HashShot();
    hash->parts[STATE_PART_BALL] = HashBall();
    hash->parts[STATE_PART_RESULTS] = HashResults();
    hash->parts[STATE_PART_MENUS] = HashMenus();
    hash->parts[STATE_PART_CONTROLLERS] = HashControllers();
    hash->whole = HASH_START;
    for (i = 0; i < STATE_PART_COUNT; i++) {
        hash->whole = HashVariable(hash->whole, hash->parts[i]);
    }
}

const char *NameStatePart(StatePart part) {
    static const char *const names[STATE_PART_COUNT] = {
        [STATE_PART_RANDOM] = "random",
        [STATE_PART_GAME] = "game",
        [STATE_PART_PLAYERS] = "players",
        [STATE_PART_SHOT] = "shot",
        [STATE_PART_BALL] = "ball",
        [STATE_PART_RESULTS] = "results",
        [STATE_PART_MENUS] = "menus",
        [STATE_PART_CONTROLLERS] = "controllers",
    };

    return (part >= 0 && part < STATE_PART_COUNT) ? names[part] : "?";
}
