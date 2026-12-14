/*
 * The end of each of the game's frames, where the platform's hook runs, and
 * where the port's options for the game's play take effect.
 */

#include <ultra64.h>

static void (*volatile f_GameFrameHook)(void);
// The options that the game plays by, which only the game's thread reads,
// and those that the platform set for the next frame's end
static u32 f_GameOptions;
static u32 f_PendingGameOptions;
// The actions that the platform has asked of the game's thread
static u32 f_GameRequests;
// What the game has told the platform of itself
static u32 f_GameStatus;
static int f_GolferPort = -1;
// The players that the menus skip to the character select with, or 0
static int f_MenuSkip;
// The port's Game Boy Color golfers, which the platform sets before the game
// boots
static OSPcGolfer f_Golfers[OS_PC_GOLFER_COUNT];
// How the game draws, which any thread may change, any time
static u32 f_DrawOptions;

void osPcSetGameFrameHook(void (*hook)(void)) {
    f_GameFrameHook = hook;
}

void osPcSetGameOptions(u32 options) {
    __atomic_store_n(&f_PendingGameOptions, options, __ATOMIC_RELEASE);
}

int osPcHasGameOption(u32 option) {
    return (f_GameOptions & option) != 0;
}

void osPcRequestGameAction(u32 request) {
    (void)__atomic_fetch_or(&f_GameRequests, request, __ATOMIC_ACQ_REL);
}

int osPcTakeGameRequest(u32 request) {
    return (__atomic_fetch_and(&f_GameRequests, ~request, __ATOMIC_ACQ_REL) & request) != 0;
}

void osPcSetDrawOptions(u32 options) {
    __atomic_store_n(&f_DrawOptions, options, __ATOMIC_RELAXED);
}

int osPcHasDrawOption(u32 option) {
    return (__atomic_load_n(&f_DrawOptions, __ATOMIC_RELAXED) & option) != 0;
}

void osPcSetGolfer(int slot, const OSPcGolfer *golfer) {
    if (slot >= 0 && slot < OS_PC_GOLFER_COUNT) {
        f_Golfers[slot] = *golfer;
        f_Golfers[slot].name[OS_PC_GOLFER_NAME_SIZE - 1] = '\0';
    }
}

void osPcGetGolfer(int slot, OSPcGolfer *golfer) {
    if (slot >= 0 && slot < OS_PC_GOLFER_COUNT) {
        *golfer = f_Golfers[slot];
    }
}

void osPcSetGameStatus(u32 status, int isOn) {
    if (isOn) {
        (void)__atomic_fetch_or(&f_GameStatus, status, __ATOMIC_RELEASE);
    }
    else {
        (void)__atomic_fetch_and(&f_GameStatus, ~status, __ATOMIC_RELEASE);
    }
}

int osPcHasGameStatus(u32 status) {
    return (__atomic_load_n(&f_GameStatus, __ATOMIC_ACQUIRE) & status) != 0;
}

void osPcSetGolferPort(int port) {
    __atomic_store_n(&f_GolferPort, port, __ATOMIC_RELEASE);
}

int osPcGetGolferPort(void) {
    return __atomic_load_n(&f_GolferPort, __ATOMIC_ACQUIRE);
}

void osPcSetMenuSkip(int playerCount) {
    __atomic_store_n(&f_MenuSkip, playerCount, __ATOMIC_RELEASE);
}

int osPcGetMenuSkip(void) {
    return __atomic_load_n(&f_MenuSkip, __ATOMIC_ACQUIRE);
}

int osPcTakeMenuSkip(void) {
    return __atomic_exchange_n(&f_MenuSkip, 0, __ATOMIC_ACQ_REL);
}

void osPcEndGameFrame(void) {
    void (*hook)(void) = f_GameFrameHook;

    // Between frames, so that a change takes effect at the same frame on
    // every player's machine, as the platform sets it there
    f_GameOptions = __atomic_load_n(&f_PendingGameOptions, __ATOMIC_ACQUIRE);
    if (hook != NULL) {
        hook();
    }
}
