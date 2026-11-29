/*
 * The program's command line: the options that main.c describes, read into
 * an Options.
 */

#ifndef PLATFORM_OPTIONS_H
#define PLATFORM_OPTIONS_H

#include <stdbool.h>

#include "config.h"

// Online play's defaults
#define OPTIONS_DEFAULT_PORT 27064
#define OPTIONS_DEFAULT_INPUT_DELAY 3
#define OPTIONS_PLAYER_MAX 4
#define OPTIONS_INPUT_DELAY_MAX 30

typedef struct Options {
    const char *romPath;
    const char *savePath;
    const char *configPath;
    const char *screenshotPath;
    const char *renderedScreenshotPath; // At the renderer's resolution
    int screenshotTween; // The tween that it saves, or -1 for the frame
    const char *inputScriptPath;
    const char *recordingPath;
    const char *stateLogPath; // For the game's state hashes, a line a frame
    int renderScale; // 0 to choose from the display
    int renderHeight; // In pixels, or 0 to take renderScale's
    bool hasAspect; // Whether aspect was given, over the setting's
    int frameRate; // Frames a second to draw, or -1 for the setting's
    AspectChoice aspect;
    long frameLimit; // Retraces to run, or 0 for no limit
    long gameFrameLimit; // The game's frames to run, or 0 for no limit
    // Online play: to host for playerCount players, on hostPort or in a
    // relay server's room, or to join the host at joinAddress, "name" or
    // "name:port", or the room with roomCode
    bool isHosting;
    bool isRoomHosted; // Through the relay server, not on hostPort
    int hostPort;
    int playerCount;
    int inputDelay; // In the game's frames
    const char *joinAddress;
    const char *roomCode; // As typed
    const char *relayAddress; // "name" or "name:port", or NULL for the built-in
    long testDesyncFrame; // A frame to change the game's state at, or -1
    bool isFullscreen;
    bool isGpuDebug;
    bool isHeadless;
    bool isVersionShown; // To print the version and end
} Options;

// Reads the command line into the options, or logs what is wrong with it
// and gives false
bool ParseOptions(int argc, char **argv, Options *options);

// Whether a run that stopped after the given retraces and game frames had
// reached a limit that the options set. Without a limit, any stop ends the
// run as it should; with one, a stop before it, as when the player closes
// the window or the host ends the program, leaves the run unfinished.
// The command line to start the program again with, back to its main menu:
// argv but for the options that play a game at once, online, from a script,
// or for a test. NULL-ended, in one block, for SDL_free; NULL if it can't.
char **MakeRestartArguments(int argc, char **argv);

bool HasRunReachedLimit(const Options *options, long frames, long gameFrames);

#endif
