/*
 * The end of each of the game's frames, where the platform's hook runs.
 */

#include <ultra64.h>

static void (*volatile f_GameFrameHook)(void);

void osPcSetGameFrameHook(void (*hook)(void)) {
    f_GameFrameHook = hook;
}

void osPcEndGameFrame(void) {
    void (*hook)(void) = f_GameFrameHook;

    if (hook != NULL) {
        hook();
    }
}
