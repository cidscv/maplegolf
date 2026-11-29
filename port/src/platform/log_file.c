/*
 * The log file, which log_file.h describes.
 */

#include "log_file.h"

#include <SDL3/SDL.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#define LOG_ORGANIZATION "mariogolf64"
#define LOG_APPLICATION "mariogolf64"
#define LOG_FILE_NAME "mariogolf64.log"
#define PREVIOUS_LOG_FILE_NAME "mariogolf64.previous.log"

static SDL_IOStream *f_File;
static SDL_LogOutputFunction f_DefaultOutput;
static void *f_DefaultUserdata;

// Writes each line to the file as well as where it went, with the time
// since the program started, so that a report shows when each thing
// happened. SDL logs from any thread, and holds its lock over the call.
static void SDLCALL WriteLogLine(
    void *userdata,
    int category,
    SDL_LogPriority priority,
    const char *message
) {
    Uint64 ms = SDL_GetTicks();

    (void)userdata;
    if (f_File != NULL) {
        SDL_IOprintf(
            f_File,
            "[%3u:%02u.%03u] %s\n",
            (unsigned)(ms / 60000),
            (unsigned)(ms / 1000 % 60),
            (unsigned)(ms % 1000),
            message
        );
        SDL_FlushIO(f_File);
    }

    f_DefaultOutput(f_DefaultUserdata, category, priority, message);
}

#ifdef _WIN32
static HANDLE f_RedirectedOutput;

static void SDLCALL WriteRedirectedLine(
    void *userdata,
    int category,
    SDL_LogPriority priority,
    const char *message
) {
    DWORD written;

    (void)userdata;
    (void)category;
    (void)priority;
    (void)WriteFile(f_RedirectedOutput, message, (DWORD)SDL_strlen(message), &written, NULL);
    (void)WriteFile(f_RedirectedOutput, "\r\n", 2, &written, NULL);
}
#endif

void UseRedirectedLogOutput(void) {
#ifdef _WIN32
    HANDLE output = GetStdHandle(STD_ERROR_HANDLE);
    DWORD mode;

    if (output != NULL && output != INVALID_HANDLE_VALUE && !GetConsoleMode(output, &mode)) {
        f_RedirectedOutput = output;
        SDL_SetLogOutputFunction(WriteRedirectedLine, NULL);
    }
#endif
}

static char *JoinPath(const char *directory, const char *name) {
    char *path = NULL;

    if (SDL_asprintf(&path, "%s%s", directory, name) < 0) {
        return NULL;
    }

    return path;
}

bool StartLogFile(void) {
    char *directory = SDL_GetPrefPath(LOG_ORGANIZATION, LOG_APPLICATION);
    char *path;
    char *previousPath;

    SDL_assert(f_File == NULL);
    if (directory == NULL) {
        return false;
    }

    path = JoinPath(directory, LOG_FILE_NAME);
    previousPath = JoinPath(directory, PREVIOUS_LOG_FILE_NAME);
    SDL_free(directory);
    if (path != NULL && previousPath != NULL) {
        // Windows won't rename over a file, nor a file that another copy of
        // the program has open; then that copy keeps its log
        SDL_RemovePath(previousPath);
        if (SDL_RenamePath(path, previousPath) || !SDL_GetPathInfo(path, NULL)) {
            f_File = SDL_IOFromFile(path, "w");
        }
    }

    SDL_free(previousPath);
    SDL_free(path);
    if (f_File == NULL) {
        return false;
    }

    SDL_GetLogOutputFunction(&f_DefaultOutput, &f_DefaultUserdata);
    SDL_SetLogOutputFunction(WriteLogLine, NULL);
    return true;
}

void StopLogFile(void) {
    if (f_File == NULL) {
        return;
    }

    SDL_SetLogOutputFunction(f_DefaultOutput, f_DefaultUserdata);
    SDL_CloseIO(f_File);
    f_File = NULL;
}
