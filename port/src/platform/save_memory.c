/*
 * The save memory's file. A store writes a new file beside the old and
 * then renames it into place, so that the save survives a crash or a full
 * disk in the middle of one.
 */

#include "save_memory.h"

#include <SDL3/SDL.h>

#include "port/nusys_host.h"

#define SAVE_ORGANIZATION "mariogolf64"
#define SAVE_APPLICATION "mariogolf64"
#define SAVE_FILE_NAME "mariogolf64.sra"
#define TEMPORARY_SUFFIX ".new"

static SDL_Mutex *f_Lock; // Saves come from the game's threads
static char *f_Path;
static void *f_Image; // In place of the file's save, if f_HasImage
static uint32_t f_ImageSize;
static bool f_HasImage;

void SetSaveMemoryPath(const char *path) {
    if (f_Lock == NULL) {
        f_Lock = SDL_CreateMutex();
    }

    SDL_LockMutex(f_Lock);
    SDL_free(f_Path);
    f_Path = (path != NULL) ? SDL_strdup(path) : NULL;
    SDL_UnlockMutex(f_Lock);
}

char *FindDefaultSaveMemoryPath(void) {
    char *directory = SDL_GetPrefPath(SAVE_ORGANIZATION, SAVE_APPLICATION);
    char *path = NULL;

    if (directory == NULL) {
        SDL_Log("No directory for saves: %s", SDL_GetError());
        return NULL;
    }

    if (SDL_asprintf(&path, "%s%s", directory, SAVE_FILE_NAME) < 0) {
        path = NULL;
    }

    SDL_free(directory);
    return path;
}

// A save file of the wrong size came from elsewhere; the game's own checks
// would reject what it held, so it is ignored rather than half loaded
void PcLoadSaveMemory(u8 *image, u32 size) {
    size_t fileSize = 0;
    void *contents;

    SDL_assert(image != NULL);
    if (f_Lock == NULL) {
        return;
    }

    SDL_LockMutex(f_Lock);
    if (f_HasImage) {
        if (f_ImageSize == size) {
            SDL_memcpy(image, f_Image, size);
        }

        SDL_UnlockMutex(f_Lock);
        return;
    }

    contents = (f_Path != NULL) ? SDL_LoadFile(f_Path, &fileSize) : NULL;
    if (contents != NULL && fileSize == size) {
        SDL_memcpy(image, contents, size);
    }
    else if (contents != NULL) {
        SDL_Log(
            "Ignoring %s: it holds %" SDL_PRIu64 " bytes, not %u",
            f_Path,
            (Uint64)fileSize,
            size
        );
    }

    SDL_UnlockMutex(f_Lock);
    SDL_free(contents);
}

void *ReadSaveMemoryFile(uint32_t size, size_t *fileSize) {
    void *contents = NULL;

    *fileSize = 0;
    if (f_Lock == NULL) {
        return NULL;
    }

    SDL_LockMutex(f_Lock);
    if (f_Path != NULL) {
        contents = SDL_LoadFile(f_Path, fileSize);
    }

    SDL_UnlockMutex(f_Lock);
    if (contents != NULL && *fileSize != size) {
        SDL_free(contents);
        contents = NULL;
        *fileSize = 0;
    }

    return contents;
}

void UseSaveMemoryImage(const void *image, uint32_t size) {
    void *copy = (size != 0) ? SDL_malloc(size) : NULL;

    if (f_Lock == NULL) {
        f_Lock = SDL_CreateMutex();
    }

    if (copy != NULL) {
        SDL_memcpy(copy, image, size);
    }

    SDL_LockMutex(f_Lock);
    SDL_free(f_Image);
    f_Image = copy;
    f_ImageSize = (copy != NULL) ? size : 0;
    f_HasImage = true;
    SDL_UnlockMutex(f_Lock);
}

bool ChecksumSaveMemory(uint32_t size, uint32_t *crc) {
    size_t fileSize = 0;
    void *contents = NULL;
    bool isFound;

    SDL_assert(crc != NULL);
    if (f_Lock == NULL) {
        return false;
    }

    SDL_LockMutex(f_Lock);
    if (f_Path != NULL) {
        contents = SDL_LoadFile(f_Path, &fileSize);
    }

    SDL_UnlockMutex(f_Lock);
    isFound = contents != NULL && fileSize == size;
    if (isFound) {
        *crc = SDL_crc32(0, contents, fileSize);
    }

    SDL_free(contents);
    return isFound;
}

void PcStoreSaveMemory(const u8 *image, u32 size) {
    char *temporary = NULL;

    SDL_assert(image != NULL);
    if (f_Lock == NULL) {
        return;
    }

    SDL_LockMutex(f_Lock);
    if (f_Path != NULL && SDL_asprintf(&temporary, "%s%s", f_Path, TEMPORARY_SUFFIX) >= 0) {
        if (!SDL_SaveFile(temporary, image, size) || !SDL_RenamePath(temporary, f_Path)) {
            SDL_Log("Can't save to %s: %s", f_Path, SDL_GetError());
            (void)SDL_RemovePath(temporary);
        }

        SDL_free(temporary);
    }

    SDL_UnlockMutex(f_Lock);
}

bool PcBackUpGameBoySave(const u8 *save, u32 size) {
    char *directory = SDL_GetPrefPath(SAVE_ORGANIZATION, SAVE_APPLICATION);
    char *path = NULL;
    SDL_Time now = 0;
    SDL_DateTime time;
    bool isSaved = false;

    if (directory == NULL || !SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &time, true)) {
        SDL_Log("Can't back up the Game Boy cartridge's save: %s", SDL_GetError());
        SDL_free(directory);
        return false;
    }

    if (SDL_asprintf(
            &path,
            "%sgameboy-save-backup-%04d%02d%02d-%02d%02d%02d.sav",
            directory,
            time.year,
            time.month,
            time.day,
            time.hour,
            time.minute,
            time.second
        ) > 0) {
        isSaved = SDL_SaveFile(path, save, size);
        if (isSaved) {
            SDL_Log("Backed up the Game Boy cartridge's save to %s", path);
        }
        else {
            SDL_Log("Can't back up the Game Boy cartridge's save to %s: %s", path, SDL_GetError());
        }
    }

    SDL_free(path);
    SDL_free(directory);
    return isSaved;
}
