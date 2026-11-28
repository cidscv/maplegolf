#include "port/state_log.h"

#include <SDL3/SDL.h>
#include <ultra64.h>

#include "port/state_hash.h"

static SDL_IOStream *f_Log;
static long f_Frame;
static bool f_HasFailed;

// Runs on the game's thread at the end of each of its frames
static void LogGameState(void) {
    StateHash hash;
    int i;

    HashGameState(&hash);
    bool isWritten = SDL_IOprintf(f_Log, "%ld %016" SDL_PRIx64, f_Frame, hash.whole) != 0;
    for (i = 0; i < STATE_PART_COUNT; i++) {
        isWritten = isWritten && SDL_IOprintf(f_Log, " %016" SDL_PRIx64, hash.parts[i]) != 0;
    }

    isWritten = isWritten && SDL_IOprintf(f_Log, "\n") != 0;
    if (!isWritten && !f_HasFailed) {
        SDL_Log("Can't write the state log: %s", SDL_GetError());
        f_HasFailed = true;
    }

    f_Frame++;
}

bool StartStateLog(const char *path) {
    int i;

    if (path == NULL) {
        return true;
    }

    if (SDL_GetPathInfo(path, NULL)) {
        SDL_Log("%s already exists; name a new file for the state log", path);
        return false;
    }

    f_Log = SDL_IOFromFile(path, "w");
    if (f_Log == NULL) {
        SDL_Log("Can't write the state log %s: %s", path, SDL_GetError());
        return false;
    }

    (void)SDL_IOprintf(f_Log, "# frame whole");
    for (i = 0; i < STATE_PART_COUNT; i++) {
        (void)SDL_IOprintf(f_Log, " %s", NameStatePart((StatePart)i));
    }

    (void)SDL_IOprintf(f_Log, "\n");
    f_Frame = 0;
    f_HasFailed = false;
    osPcSetGameFrameHook(LogGameState);
    return true;
}

void StopStateLog(void) {
    if (f_Log == NULL) {
        return;
    }

    osPcSetGameFrameHook(NULL);
    if (!SDL_CloseIO(f_Log)) {
        SDL_Log("Can't finish the state log: %s", SDL_GetError());
    }

    f_Log = NULL;
}
