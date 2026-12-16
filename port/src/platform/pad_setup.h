/*
 * Controller setup: makes an SDL gamepad layout for a controller that SDL
 * doesn't know, or one that the player wants laid out another way, from
 * the player pressing each of the N64's controls on it in turn.
 *
 * The layout puts each N64 control where the default bindings look for it,
 * as if the controller were shaped like an N64's: A on the south face
 * button, B on the west, Z on the left trigger, Start on Start, L and R on
 * the shoulders, the C buttons on the right stick, the D-pad on the D-pad
 * and the stick on the left stick. Each direction of a stick is its own
 * half of an axis, so a stick that reads upside down still plays the right
 * way, and an analog stick stays analog, without SDL's or the bindings'
 * guesses about its range.
 *
 * Layouts are lines of SDL's gamecontrollerdb.txt format, kept in a file
 * of that name beside the settings, which a player may add lines to by
 * hand. Each line names its platform, as SDL needs, since a controller's
 * GUID differs between systems.
 */

#ifndef PORT_PLATFORM_PAD_SETUP_H
#define PORT_PLATFORM_PAD_SETUP_H

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stddef.h>

#include "pad_mapping.h"

// A line of the layout file, at most
#define PAD_LAYOUT_LINE_MAX 1024

typedef enum PadSetupInputKind {
    PAD_SETUP_INPUT_NONE, // Skipped
    PAD_SETUP_INPUT_BUTTON,
    PAD_SETUP_INPUT_HAT, // hatValue is the one SDL_HAT_* direction
    PAD_SETUP_INPUT_AXIS_PLUS, // An axis that rests at its middle, pushed up
    PAD_SETUP_INPUT_AXIS_MINUS, // The same, pushed down
    PAD_SETUP_INPUT_AXIS_WHOLE, // An axis that rests at one end, as a trigger
    PAD_SETUP_INPUT_AXIS_WHOLE_INVERTED, // The same, resting at its top
} PadSetupInputKind;

// One of a controller's own buttons, hats or axes, as SDL's joystick
// numbers them
typedef struct PadSetupInput {
    int kind; // A PadSetupInputKind
    int index;
    int hatValue;
} PadSetupInput;

// --- Layouts, without a device ---

// What a joystick event, from a device whose axes rest at restingAxes,
// pushes: a button going down, a hat going one way, or an axis going more
// than half way from its rest. Gives false for anything else, as a button
// let go or an axis near its rest.
bool ReadPadSetupInput(
    const SDL_Event *event,
    const Sint16 *restingAxes,
    int axisCount,
    PadSetupInput *input
);

// Writes the layout line for a controller from the input that the player
// gave for each of the N64's controls, in PadControl's order, with the
// skipped ones PAD_SETUP_INPUT_NONE. The name's commas become spaces.
// Gives false if the line doesn't fit in size.
bool WritePadLayout(
    const char *guid,
    const char *name,
    const char *platform,
    const PadSetupInput inputs[PAD_N64_CONTROL_COUNT],
    char *line,
    size_t size
);

// Puts a layout line in the file at path, in place of any line for the same
// GUID and platform; with line NULL, takes that GUID's line out. Creates the
// file if there's none. Gives false, with SDL's error set, if it can't.
bool StorePadLayout(const char *path, const char *guid, const char *platform, const char *line);

// --- The layouts in use ---

// Hands SDL the built-in layouts, for controllers that SDL doesn't know,
// and then the player's own from the file at path, which win; NULL takes
// the file beside the settings. Remembers the path for the setup's saves.
void LoadPadLayouts(const char *path);

// Whether the player's file has a layout for this controller
bool HasSavedPadLayout(SDL_JoystickID id);

// Takes this controller's layout out of the player's file; it plays by the
// built-in or SDL's own layout the next time that the program starts.
// Gives false if it can't.
bool ForgetPadLayout(SDL_JoystickID id);

// --- Setting a controller up ---

typedef enum PadSetupStatus {
    PAD_SETUP_IDLE, // No setup has run
    PAD_SETUP_WAITING, // Waiting for the step's control
    PAD_SETUP_DONE, // The layout is in use and saved
    PAD_SETUP_FAILED, // The layout couldn't be made or used; see message
    PAD_SETUP_CANCELLED,
} PadSetupStatus;

typedef struct PadSetupState {
    int status; // A PadSetupStatus
    int step; // The PadControl being waited for
    SDL_JoystickID id;
    char name[64];
    char message[160]; // What happened, once it's over
} PadSetupState;

// Starts setting up a connected controller, from the N64's A on
bool BeginPadSetup(SDL_JoystickID id);

// Takes an event while a setup waits: the controller's own buttons, hats
// and axes give the step's control, and any controller's input is kept
// from everything else; Escape cancels, and the controller's going away
// ends the setup. Gives whether it took the event.
bool HandlePadSetupEvent(const SDL_Event *event);

// Leaves the step's control unbound, for a controller without it
void SkipPadSetupStep(void);
void CancelPadSetup(void);

// Whether a setup waits for the player
bool IsPadSetupWaiting(void);
void DescribePadSetup(PadSetupState *state);

#endif
