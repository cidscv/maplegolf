/*
 * The program's command line, which main.c describes.
 */

#include "options.h"

// The largest count of frames: the largest long where it has 32 bits, as
// on Windows, so that every host takes the same counts
#define FRAME_COUNT_MAX 2147483647L

#include <SDL3/SDL.h>
#include <limits.h>

#include "config.h"

static void PrintUsage(const char *program) {
    SDL_Log(
        "Usage: %s [--scale N] [--resolution HEIGHT] [--aspect SHAPE] [--frame-rate N] "
        "[--fullscreen] [--save PATH] [--config PATH] "
        "[--gpu-debug] [--headless [--real-time]] "
        "[--frames N] [--game-frames N] [--screenshot PATH] [--render-screenshot PATH] "
        "[--screenshot-tween N] [--menu-screenshot PATH [--menu-state testing|binding|keyboard]] "
        "[--input-script PATH] "
        "[--record PATH] [--state-log PATH] [--host PORT | --host-room] [--players N] "
        "[--input-delay N|auto] [--golf-mode on|off] "
        "[--join HOST[:PORT] | --join-room CODE] [--relay HOST[:PORT]] [--name NAME] "
        "[--test-desync FRAME] "
        "[--version] [ROM]",
        program
    );
}

// Reads the whole word as a number from low to high. It reads a long long,
// 64 bits on every host, so that a number past a 32-bit long is refused,
// not taken as the largest.
static bool ReadNumber(const char *word, long low, long high, long *value) {
    char *end;
    long long number = SDL_strtoll(word, &end, 10);

    if (end == word || *end != '\0' || number < low || number > high) {
        return false;
    }

    *value = (long)number;
    return true;
}

bool ParseOptions(int argc, char **argv, Options *options) {
    int i;
    long number;

    SDL_zerop(options);
    options->frameRate = -1;
    options->screenshotTween = -1;
    options->hostPort = OPTIONS_DEFAULT_PORT;
    options->playerCount = 2;
    options->inputDelay = OPTIONS_DEFAULT_INPUT_DELAY;
    options->isGolfMode = true;
    options->testDesyncFrame = -1;
    for (i = 1; i < argc; i++) {
        const char *argument = argv[i];

        if (SDL_strcmp(argument, "--scale") == 0 && i + 1 < argc) {
            if (!ReadNumber(argv[++i], 1, CONFIG_SCALE_MAX, &number)) {
                SDL_Log("The scale must be from 1 to %d", CONFIG_SCALE_MAX);
                return false;
            }
            options->renderScale = (int)number;
        }
        else if (SDL_strcmp(argument, "--frame-rate") == 0 && i + 1 < argc) {
            if (!ReadNumber(argv[++i], 0, CONFIG_FRAME_RATE_MAX, &number)) {
                SDL_Log("The frame rate must be from 0 to %d", CONFIG_FRAME_RATE_MAX);
                return false;
            }

            options->frameRate = (int)number;
        }
        else if (SDL_strcmp(argument, "--aspect") == 0 && i + 1 < argc) {
            static const char *const names[] = {"4:3", "16:10", "16:9", "21:9", "auto"};
            const char *name = argv[++i];
            int choice;

            for (choice = 0; choice < (int)SDL_arraysize(names); choice++) {
                if (SDL_strcmp(name, names[choice]) == 0) {
                    break;
                }
            }

            if (choice == (int)SDL_arraysize(names)) {
                SDL_Log("The aspect must be 4:3, 16:10, 16:9, 21:9 or auto");
                return false;
            }

            options->hasAspect = true;
            options->aspect = (AspectChoice)choice;
        }
        else if (SDL_strcmp(argument, "--resolution") == 0 && i + 1 < argc) {
            if (!ReadNumber(argv[++i], CONFIG_RESOLUTION_MIN, CONFIG_RESOLUTION_MAX, &number)) {
                SDL_Log(
                    "The resolution must be from %d to %d",
                    CONFIG_RESOLUTION_MIN,
                    CONFIG_RESOLUTION_MAX
                );
                return false;
            }
            options->renderHeight = (int)number;
        }
        else if (SDL_strcmp(argument, "--save") == 0 && i + 1 < argc) {
            options->savePath = argv[++i];
        }
        else if (SDL_strcmp(argument, "--config") == 0 && i + 1 < argc) {
            options->configPath = argv[++i];
        }
        else if (SDL_strcmp(argument, "--frames") == 0 && i + 1 < argc) {
            if (!ReadNumber(argv[++i], 1, FRAME_COUNT_MAX, &options->frameLimit)) {
                SDL_Log("The frame count must be from 1 to %ld", FRAME_COUNT_MAX);
                return false;
            }
        }
        else if (SDL_strcmp(argument, "--game-frames") == 0 && i + 1 < argc) {
            if (!ReadNumber(argv[++i], 1, FRAME_COUNT_MAX, &options->gameFrameLimit)) {
                SDL_Log("The game frame count must be from 1 to %ld", FRAME_COUNT_MAX);
                return false;
            }
        }
        else if (SDL_strcmp(argument, "--screenshot") == 0 && i + 1 < argc) {
            options->screenshotPath = argv[++i];
        }
        else if (SDL_strcmp(argument, "--render-screenshot") == 0 && i + 1 < argc) {
            options->renderedScreenshotPath = argv[++i];
        }
        else if (SDL_strcmp(argument, "--menu-screenshot") == 0 && i + 1 < argc) {
            options->menuScreenshotPath = argv[++i];
        }
        else if (SDL_strcmp(argument, "--menu-state") == 0 && i + 1 < argc) {
            const char *state = argv[++i];

            if (SDL_strcmp(state, "testing") == 0) {
                options->menuScreenshotState = 1;
            }
            else if (SDL_strcmp(state, "binding") == 0) {
                options->menuScreenshotState = 2;
            }
            else if (SDL_strcmp(state, "keyboard") == 0) {
                options->menuScreenshotState = 3;
            }
            else {
                SDL_Log("The menu's state must be testing, binding or keyboard");
                return false;
            }
        }
        else if (SDL_strcmp(argument, "--screenshot-tween") == 0 && i + 1 < argc) {
            if (!ReadNumber(argv[++i], 0, CONFIG_TWEEN_MAX - 1, &number)) {
                SDL_Log("The tween must be from 0 to %d", CONFIG_TWEEN_MAX - 1);
                return false;
            }

            options->screenshotTween = (int)number;
        }
        else if (SDL_strcmp(argument, "--input-script") == 0 && i + 1 < argc) {
            options->inputScriptPath = argv[++i];
        }
        else if (SDL_strcmp(argument, "--record") == 0 && i + 1 < argc) {
            options->recordingPath = argv[++i];
        }
        else if (SDL_strcmp(argument, "--state-log") == 0 && i + 1 < argc) {
            options->stateLogPath = argv[++i];
        }
        else if (SDL_strcmp(argument, "--host") == 0 && i + 1 < argc) {
            if (!ReadNumber(argv[++i], 1, 65535, &number)) {
                SDL_Log("The port to host on must be from 1 to 65535");
                return false;
            }

            options->isHosting = true;
            options->hostPort = (int)number;
        }
        else if (SDL_strcmp(argument, "--players") == 0 && i + 1 < argc) {
            if (!ReadNumber(argv[++i], 1, OPTIONS_PLAYER_MAX, &number)) {
                SDL_Log("An online game has 1 to %d players", OPTIONS_PLAYER_MAX);
                return false;
            }

            options->playerCount = (int)number;
        }
        else if (SDL_strcmp(argument, "--input-delay") == 0 &&
            i + 1 < argc &&
            SDL_strcmp(argv[i + 1], "auto") == 0) {
            options->inputDelay = OPTIONS_INPUT_DELAY_AUTO;
            i++;
        }
        else if (SDL_strcmp(argument, "--input-delay") == 0 && i + 1 < argc) {
            if (!ReadNumber(argv[++i], 0, OPTIONS_INPUT_DELAY_MAX, &number)) {
                SDL_Log(
                    "The input delay must be from 0 to %d frames, or auto",
                    OPTIONS_INPUT_DELAY_MAX
                );
                return false;
            }

            options->inputDelay = (int)number;
        }
        else if (SDL_strcmp(argument, "--golf-mode") == 0 && i + 1 < argc) {
            const char *value = argv[++i];

            if (SDL_strcmp(value, "on") != 0 && SDL_strcmp(value, "off") != 0) {
                SDL_Log("Golf mode must be on or off");
                return false;
            }

            options->isGolfMode = SDL_strcmp(value, "on") == 0;
        }
        else if (SDL_strcmp(argument, "--test-desync") == 0 && i + 1 < argc) {
            // For testing: nudges the random numbers at the end of the frame,
            // so that this game goes its own way
            if (!ReadNumber(argv[++i], 0, LONG_MAX, &number)) {
                SDL_Log("The frame to go out of step at must be 0 or more");
                return false;
            }

            options->testDesyncFrame = number;
        }
        else if (SDL_strcmp(argument, "--join") == 0 && i + 1 < argc) {
            options->joinAddress = argv[++i];
        }
        else if (SDL_strcmp(argument, "--host-room") == 0) {
            options->isHosting = true;
            options->isRoomHosted = true;
        }
        else if (SDL_strcmp(argument, "--join-room") == 0 && i + 1 < argc) {
            options->roomCode = argv[++i];
        }
        else if (SDL_strcmp(argument, "--return-room") == 0 && i + 1 < argc) {
            options->returnRoomCode = argv[++i];
        }
        else if (SDL_strcmp(argument, "--room-token") == 0 && i + 1 < argc) {
            char *end;

            options->roomToken = (uint64_t)SDL_strtoull(argv[++i], &end, 16);
            if (*end != '\0' || options->roomToken == 0) {
                SDL_Log("A room's token is a number in hexadecimal, not 0");
                return false;
            }
        }
        else if (SDL_strcmp(argument, "--online-notice") == 0 && i + 1 < argc) {
            options->onlineNotice = argv[++i];
        }
        else if (SDL_strcmp(argument, "--name") == 0 && i + 1 < argc) {
            options->playerName = argv[++i];
        }
        else if (SDL_strcmp(argument, "--relay") == 0 && i + 1 < argc) {
            options->relayAddress = argv[++i];
        }
        else if (SDL_strcmp(argument, "--headless") == 0) {
            options->isHeadless = true;
        }
        else if (SDL_strcmp(argument, "--real-time") == 0) {
            options->isRealTime = true;
        }
        else if (SDL_strcmp(argument, "--fullscreen") == 0) {
            options->isFullscreen = true;
        }
        else if (SDL_strcmp(argument, "--gpu-debug") == 0) {
            options->isGpuDebug = true;
        }
        else if (SDL_strcmp(argument, "--version") == 0) {
            options->isVersionShown = true;
        }
        else if (argument[0] != '-' && options->romPath == NULL) {
            options->romPath = argument;
        }
        else {
            PrintUsage(argv[0]);
            return false;
        }
    }

    if ((options->isHosting ? 1 : 0) + (options->joinAddress != NULL ? 1 : 0) +
            (options->roomCode != NULL ? 1 : 0) + (options->returnRoomCode != NULL ? 1 : 0) >
        1) {
        SDL_Log("A game either hosts or joins, once");
        return false;
    }

    if ((options->returnRoomCode != NULL) != (options->roomToken != 0)) {
        SDL_Log("--return-room and --room-token go together");
        return false;
    }

    return true;
}

bool HasRunReachedLimit(const Options *options, long frames, long gameFrames) {
    bool isLimited;

    SDL_assert(options != NULL && frames >= 0 && gameFrames >= 0);
    isLimited = options->frameLimit != 0 || options->gameFrameLimit != 0;
    return !isLimited ||
        (options->frameLimit != 0 && frames >= options->frameLimit) ||
        (options->gameFrameLimit != 0 && gameFrames >= options->gameFrameLimit);
}

// The options that play a game at once, with how many words follow each
typedef struct DroppedOption {
    const char *name;
    int valueCount;
} DroppedOption;

static const DroppedOption f_DroppedOptions[] = {
    {"--host", 1},
    {"--host-room", 0},
    {"--players", 1},
    {"--input-delay", 1},
    {"--golf-mode", 1},
    {"--join", 1},
    {"--join-room", 1},
    {"--name", 1},
    {"--return-room", 1},
    {"--room-token", 1},
    {"--online-notice", 1},
    {"--test-desync", 1},
    {"--input-script", 1},
    {"--record", 1},
    {"--state-log", 1},
    {"--frames", 1},
    {"--game-frames", 1},
    {"--screenshot", 1},
    {"--render-screenshot", 1},
    {"--screenshot-tween", 1},
    {"--menu-screenshot", 1},
    {"--menu-state", 1},
    {"--headless", 0},
    {"--real-time", 0},
    {"--version", 0},
};

char **MakeRestartArguments(int argc, char **argv) {
    char **arguments;
    int count = 0;
    int i;

    if (argc < 1) {
        return NULL;
    }

    arguments = SDL_malloc(sizeof(arguments[0]) * (size_t)(argc + 1));
    if (arguments == NULL) {
        return NULL;
    }

    arguments[count++] = argv[0];
    for (i = 1; i < argc; i++) {
        size_t j;
        bool isDropped = false;

        for (j = 0; j < SDL_arraysize(f_DroppedOptions); j++) {
            if (SDL_strcmp(argv[i], f_DroppedOptions[j].name) == 0) {
                i += f_DroppedOptions[j].valueCount;
                isDropped = true;
                break;
            }
        }

        if (!isDropped) {
            arguments[count++] = argv[i];
        }
    }

    arguments[count] = NULL;
    return arguments;
}
