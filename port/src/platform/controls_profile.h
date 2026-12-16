/*
 * Controls profiles: named sets of the controls' bindings and the stick's
 * shape, each a file of config.ini's [controls] section, in a folder
 * beside the settings, which the settings menu saves, lists, loads and
 * deletes.
 */

#ifndef PORT_PLATFORM_CONTROLS_PROFILE_H
#define PORT_PLATFORM_CONTROLS_PROFILE_H

#include <stdbool.h>
#include <stddef.h>

#include "pad_mapping.h"

#define CONTROLS_PROFILE_NAME_SIZE 41
#define CONTROLS_PROFILE_MAX 64

// Uses the folder at directory, with its trailing separator, from now on;
// NULL takes the one beside the settings
void SetControlsProfileFolder(const char *directory);

// Whether a name can be a profile's: 1 to 40 letters, digits, spaces,
// hyphens, underscores and brackets, starting with no space
bool IsControlsProfileNameValid(const char *name);

// The profiles' names, in order, up to max; gives how many
int ListControlsProfiles(char (*names)[CONTROLS_PROFILE_NAME_SIZE], int max);

// Each gives false, with the problem logged and SDL's error set, if it can't
bool SaveControlsProfile(const char *name, const PadBindings *bindings);
bool LoadControlsProfile(const char *name, PadBindings *bindings);
bool DeleteControlsProfile(const char *name);

#endif
