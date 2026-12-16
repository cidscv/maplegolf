/*
 * Controls profiles, as files of the [controls] section.
 */

#include "controls_profile.h"

#include <SDL3/SDL.h>

#include "config.h"

#define PROFILE_ORGANIZATION "mariogolf64"
#define PROFILE_APPLICATION "mariogolf64"
#define PROFILE_FOLDER "controls"
#define PROFILE_EXTENSION ".ini"

static char *f_Folder; // With its trailing separator, or NULL for the default

void SetControlsProfileFolder(const char *directory) {
    SDL_free(f_Folder);
    f_Folder = (directory != NULL) ? SDL_strdup(directory) : NULL;
}

// The folder, freed with SDL_free, created first if isCreated
static char *FindFolder(bool isCreated) {
    char *folder = NULL;

    if (f_Folder != NULL) {
        folder = SDL_strdup(f_Folder);
    }
    else {
        char *preferences = SDL_GetPrefPath(PROFILE_ORGANIZATION, PROFILE_APPLICATION);

        if (preferences == NULL ||
            SDL_asprintf(&folder, "%s%s/", preferences, PROFILE_FOLDER) < 0) {
            folder = NULL;
        }

        SDL_free(preferences);
    }

    if (folder != NULL && isCreated && !SDL_CreateDirectory(folder)) {
        SDL_free(folder);
        folder = NULL;
    }

    return folder;
}

bool IsControlsProfileNameValid(const char *name) {
    size_t length;

    if (name == NULL || name[0] == '\0' || name[0] == ' ') {
        return false;
    }

    length = SDL_strlen(name);
    if (length >= CONTROLS_PROFILE_NAME_SIZE) {
        return false;
    }

    for (size_t i = 0; i < length; i++) {
        const char c = name[i];

        if (!SDL_isalnum((unsigned char)c) &&
            c != ' ' &&
            c != '-' &&
            c != '_' &&
            c != '(' &&
            c != ')') {
            return false;
        }
    }

    return true;
}

// The profile's file, freed with SDL_free, or NULL for a bad name; its
// folder is created first if isCreated
static char *FindProfilePath(const char *name, bool isCreated) {
    char *folder;
    char *path = NULL;

    if (!IsControlsProfileNameValid(name)) {
        SDL_SetError("\"%s\" can't be a profile's name", (name != NULL) ? name : "");
        return NULL;
    }

    folder = FindFolder(isCreated);
    if (folder != NULL && SDL_asprintf(&path, "%s%s%s", folder, name, PROFILE_EXTENSION) < 0) {
        path = NULL;
    }

    SDL_free(folder);
    return path;
}

static int CompareNames(const void *a, const void *b) {
    return SDL_strcasecmp(a, b);
}

int ListControlsProfiles(char (*names)[CONTROLS_PROFILE_NAME_SIZE], int max) {
    char *folder = FindFolder(false);
    char **found;
    int foundCount = 0;
    int count = 0;

    if (folder == NULL) {
        return 0;
    }

    found = SDL_GlobDirectory(folder, "*" PROFILE_EXTENSION, 0, &foundCount);
    for (int i = 0; found != NULL && i < foundCount && count < max; i++) {
        const size_t length = SDL_strlen(found[i]);
        const size_t extension = SDL_strlen(PROFILE_EXTENSION);
        char name[CONTROLS_PROFILE_NAME_SIZE];

        if (length <= extension || length - extension >= sizeof(name)) {
            continue;
        }

        SDL_strlcpy(name, found[i], length - extension + 1);
        if (IsControlsProfileNameValid(name)) {
            SDL_strlcpy(names[count++], name, CONTROLS_PROFILE_NAME_SIZE);
        }
    }

    SDL_free(found);
    SDL_free(folder);
    SDL_qsort(names, (size_t)count, CONTROLS_PROFILE_NAME_SIZE, CompareNames);
    return count;
}

bool SaveControlsProfile(const char *name, const PadBindings *bindings) {
    char *path = FindProfilePath(name, true);
    char *text;
    bool isSaved = false;

    if (path == NULL) {
        SDL_Log("Can't save the controls profile: %s", SDL_GetError());
        return false;
    }

    text = FormatControlsProfile(bindings);
    if (text != NULL) {
        isSaved = SDL_SaveFile(path, text, SDL_strlen(text));
    }

    if (isSaved) {
        SDL_Log("Saved the controls profile %s", path);
    }
    else {
        SDL_Log("Can't save the controls profile %s: %s", path, SDL_GetError());
    }

    SDL_free(text);
    SDL_free(path);
    return isSaved;
}

bool LoadControlsProfile(const char *name, PadBindings *bindings) {
    char *path = FindProfilePath(name, false);
    size_t size = 0;
    char *text;
    int problems = 0;
    bool isLoaded = false;

    if (path == NULL) {
        SDL_Log("Can't load the controls profile: %s", SDL_GetError());
        return false;
    }

    text = SDL_LoadFile(path, &size);
    if (text != NULL) {
        isLoaded = ParseControlsProfile(text, size, bindings, &problems);
        if (!isLoaded) {
            SDL_SetError("its stick's dead zone isn't less than its full throw");
        }
        else if (problems > 0) {
            SDL_Log("The controls profile %s had %d line(s) it couldn't use", path, problems);
        }
    }

    if (!isLoaded) {
        SDL_Log("Can't load the controls profile %s: %s", path, SDL_GetError());
    }

    SDL_free(text);
    SDL_free(path);
    return isLoaded;
}

bool DeleteControlsProfile(const char *name) {
    char *path = FindProfilePath(name, false);
    // SDL counts a file that isn't there as removed
    const bool isDeleted = path != NULL && SDL_GetPathInfo(path, NULL) && SDL_RemovePath(path);

    if (!isDeleted) {
        SDL_Log(
            "Can't delete the controls profile %s: %s",
            (name != NULL) ? name : "",
            SDL_GetError()
        );
    }

    SDL_free(path);
    return isDeleted;
}
