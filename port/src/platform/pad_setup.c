/*
 * Controller setup: SDL gamepad layouts made from the player's presses.
 */

#include "pad_setup.h"

#include <SDL3/SDL.h>
#include <string.h>

#define LAYOUT_ORGANIZATION "mariogolf64"
#define LAYOUT_APPLICATION "mariogolf64"
#define LAYOUT_FILE_NAME "gamecontrollerdb.txt"
#define TEMPORARY_SUFFIX ".new"
// How far an axis goes from its rest to count as pushed, and back within to
// count as let go
#define PUSH_THRESHOLD 16384
#define RELEASE_THRESHOLD 8000
// An axis resting further than this from its middle rests at one end, as a
// trigger does
#define END_REST 16000
#define SAVED_LAYOUT_MAX 64
#define GUID_TEXT_SIZE 33

// What the layout calls the gamepad's part that each N64 control goes to:
// see pad_setup.h for why these
static const char *const f_Targets[PAD_N64_CONTROL_COUNT] = {
    [PAD_CONTROL_A] = "a",
    [PAD_CONTROL_B] = "x",
    [PAD_CONTROL_Z] = "lefttrigger",
    [PAD_CONTROL_START] = "start",
    [PAD_CONTROL_L] = "leftshoulder",
    [PAD_CONTROL_R] = "rightshoulder",
    [PAD_CONTROL_C_UP] = "-righty",
    [PAD_CONTROL_C_DOWN] = "+righty",
    [PAD_CONTROL_C_LEFT] = "-rightx",
    [PAD_CONTROL_C_RIGHT] = "+rightx",
    [PAD_CONTROL_D_UP] = "dpup",
    [PAD_CONTROL_D_DOWN] = "dpdown",
    [PAD_CONTROL_D_LEFT] = "dpleft",
    [PAD_CONTROL_D_RIGHT] = "dpright",
    [PAD_CONTROL_STICK_UP] = "-lefty",
    [PAD_CONTROL_STICK_DOWN] = "+lefty",
    [PAD_CONTROL_STICK_LEFT] = "-leftx",
    [PAD_CONTROL_STICK_RIGHT] = "+leftx",
};

// The controls' names, for the log
static const char *const f_ControlNames[PAD_N64_CONTROL_COUNT] = {
    [PAD_CONTROL_A] = "A",
    [PAD_CONTROL_B] = "B",
    [PAD_CONTROL_Z] = "Z",
    [PAD_CONTROL_START] = "Start",
    [PAD_CONTROL_L] = "L",
    [PAD_CONTROL_R] = "R",
    [PAD_CONTROL_C_UP] = "C Up",
    [PAD_CONTROL_C_DOWN] = "C Down",
    [PAD_CONTROL_C_LEFT] = "C Left",
    [PAD_CONTROL_C_RIGHT] = "C Right",
    [PAD_CONTROL_D_UP] = "D-pad Up",
    [PAD_CONTROL_D_DOWN] = "D-pad Down",
    [PAD_CONTROL_D_LEFT] = "D-pad Left",
    [PAD_CONTROL_D_RIGHT] = "D-pad Right",
    [PAD_CONTROL_STICK_UP] = "Stick Up",
    [PAD_CONTROL_STICK_DOWN] = "Stick Down",
    [PAD_CONTROL_STICK_LEFT] = "Stick Left",
    [PAD_CONTROL_STICK_RIGHT] = "Stick Right",
};

// raphnet's N64 adapters, by their USB product IDs in each firmware's
// modes that take an N64 controller (raphnet's gc_n64_usb-v3 and its
// raphnetraw plugins list them), which all report alike as a joystick: the
// N64's A, B, Z, Start, L, R, C Up, Down, Left and Right and D-pad Up,
// Down, Left and Right as buttons 0 to 13, and its stick, held to 80 each
// way, as axes 0 and 1 (mappings.c and usbpad.c there). A GameCube
// controller on a GC/N64 adapter has its buttons where the N64's like them
// are, its Y and X as C Left and C Down, and its C stick as axes 2 and 3.
#define RAPHNET_VENDOR 0x289B
static const Uint16 f_RaphnetProducts[] = {
    0x0017,
    0x001D,
    0x0020,
    0x0022,
    0x0030,
    0x0032,
    0x0033,
    0x0035,
    0x0036,
    0x0038,
    0x0039,
    0x003B,
    0x003C,
    0x0060,
    0x0061,
    0x0063,
    0x0064,
};
static const char f_RaphnetLayout[] =
    "raphnet N64 adapter,a:b0,x:b1,lefttrigger:b2,start:b3,leftshoulder:b4,"
    "rightshoulder:b5,-righty:b6,+righty:b7,-rightx:b8,+rightx:b9,dpup:b10,"
    "dpdown:b11,dpleft:b12,dpright:b13,leftx:a0,lefty:a1,-rightx:-a2,"
    "+rightx:+a2,-righty:-a3,+righty:+a3,";

typedef struct PadSetup {
    PadSetupState state;
    SDL_Joystick *joystick;
    Sint16 *restingAxes;
    int axisCount;
    PadSetupInput inputs[PAD_N64_CONTROL_COUNT];
    PadSetupInput held; // What the last step took, until it's let go
} PadSetup;

static PadSetup f_Setup;
static char *f_Path; // The player's layout file
// The GUIDs that the player's file has layouts for, on this platform
static char f_SavedGuids[SAVED_LAYOUT_MAX][GUID_TEXT_SIZE];
static int f_SavedCount;

// --- Layouts, without a device ---

bool ReadPadSetupInput(
    const SDL_Event *event,
    const Sint16 *restingAxes,
    int axisCount,
    PadSetupInput *input
) {
    SDL_zerop(input);
    switch (event->type) {
        case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
            input->kind = PAD_SETUP_INPUT_BUTTON;
            input->index = event->jbutton.button;
            return true;
        case SDL_EVENT_JOYSTICK_HAT_MOTION:
            // One direction alone, as a diagonal is two
            switch (event->jhat.value) {
                case SDL_HAT_UP:
                case SDL_HAT_RIGHT:
                case SDL_HAT_DOWN:
                case SDL_HAT_LEFT:
                    input->kind = PAD_SETUP_INPUT_HAT;
                    input->index = event->jhat.hat;
                    input->hatValue = event->jhat.value;
                    return true;
                default:
                    return false;
            }
        case SDL_EVENT_JOYSTICK_AXIS_MOTION: {
            const int axis = event->jaxis.axis;
            int rest;
            int push;

            if (axis >= axisCount) {
                return false;
            }

            rest = restingAxes[axis];
            push = (int)event->jaxis.value - rest;
            if (SDL_abs(push) <= PUSH_THRESHOLD) {
                return false;
            }

            input->index = axis;
            if (rest < -END_REST) {
                input->kind = PAD_SETUP_INPUT_AXIS_WHOLE;
            }
            else if (rest > END_REST) {
                input->kind = PAD_SETUP_INPUT_AXIS_WHOLE_INVERTED;
            }
            else {
                input->kind = (push > 0) ? PAD_SETUP_INPUT_AXIS_PLUS : PAD_SETUP_INPUT_AXIS_MINUS;
            }

            return true;
        }
        default:
            return false;
    }
}

// The input as the layout writes it
static void NameInput(const PadSetupInput *input, char *text, size_t size) {
    switch (input->kind) {
        case PAD_SETUP_INPUT_BUTTON:
            SDL_snprintf(text, size, "b%d", input->index);
            break;
        case PAD_SETUP_INPUT_HAT:
            SDL_snprintf(text, size, "h%d.%d", input->index, input->hatValue);
            break;
        case PAD_SETUP_INPUT_AXIS_PLUS:
            SDL_snprintf(text, size, "+a%d", input->index);
            break;
        case PAD_SETUP_INPUT_AXIS_MINUS:
            SDL_snprintf(text, size, "-a%d", input->index);
            break;
        case PAD_SETUP_INPUT_AXIS_WHOLE:
            SDL_snprintf(text, size, "a%d", input->index);
            break;
        case PAD_SETUP_INPUT_AXIS_WHOLE_INVERTED:
            SDL_snprintf(text, size, "a%d~", input->index);
            break;
        default:
            text[0] = '\0';
            break;
    }
}

bool WritePadLayout(
    const char *guid,
    const char *name,
    const char *platform,
    const PadSetupInput inputs[PAD_N64_CONTROL_COUNT],
    char *line,
    size_t size
) {
    char cleanName[64];
    size_t length;
    int control;

    SDL_strlcpy(
        cleanName,
        (name != NULL && name[0] != '\0') ? name : "Controller",
        sizeof(cleanName)
    );
    for (char *c = cleanName; *c != '\0'; c++) {
        if (*c == ',' || *c == '\r' || *c == '\n') {
            *c = ' ';
        }
    }

    length = (size_t)SDL_snprintf(line, size, "%s,%s,", guid, cleanName);
    for (control = 0; control < PAD_N64_CONTROL_COUNT && length < size; control++) {
        char input[16];

        NameInput(&inputs[control], input, sizeof(input));
        if (input[0] != '\0') {
            length += (size_t)
                SDL_snprintf(line + length, size - length, "%s:%s,", f_Targets[control], input);
        }
    }

    if (length < size) {
        length += (size_t)SDL_snprintf(line + length, size - length, "platform:%s,", platform);
    }

    return length < size;
}

// Whether a line of the file is the layout of this GUID on this platform
static bool IsLayoutFor(const char *line, size_t length, const char *guid, const char *platform) {
    const size_t guidLength = SDL_strlen(guid);
    char field[64];
    const char *found;

    if (length <= guidLength ||
        SDL_strncasecmp(line, guid, guidLength) != 0 ||
        line[guidLength] != ',') {
        return false;
    }

    SDL_snprintf(field, sizeof(field), "platform:%s,", platform);
    found = SDL_strstr(line, field);
    return found != NULL && (size_t)(found - line) < length;
}

bool StorePadLayout(const char *path, const char *guid, const char *platform, const char *line) {
    size_t oldSize = 0;
    char *old = SDL_LoadFile(path, &oldSize);
    char *temporary = NULL;
    SDL_IOStream *file;
    bool isWritten = true;

    if (SDL_asprintf(&temporary, "%s%s", path, TEMPORARY_SUFFIX) < 0) {
        SDL_free(old);
        return false;
    }

    file = SDL_IOFromFile(temporary, "wb");
    if (file == NULL) {
        SDL_free(old);
        SDL_free(temporary);
        return false;
    }

    if (old == NULL) {
        isWritten =
            SDL_IOprintf(
                file,
                "# Controller layouts for mariogolf64, in SDL's gamecontrollerdb.txt format.\n"
                "# Settings, Controls, Set up writes these; lines from SDL's community\n"
                "# database work here too.\n"
            ) > 0;
    }

    // Every other line as it was, then this layout's
    for (size_t start = 0; old != NULL && start < oldSize && isWritten;) {
        const char *end = memchr(old + start, '\n', oldSize - start);
        const size_t length = (end != NULL) ? (size_t)(end - (old + start)) : oldSize - start;

        if (!IsLayoutFor(old + start, length, guid, platform) && length > 0) {
            isWritten =
                SDL_WriteIO(file, old + start, length) == length && SDL_WriteIO(file, "\n", 1) == 1;
        }

        start += length + 1;
    }

    if (line != NULL && isWritten) {
        isWritten = SDL_IOprintf(file, "%s\n", line) > 0;
    }

    isWritten = SDL_CloseIO(file) && isWritten;
    if (isWritten) {
        isWritten = SDL_RenamePath(temporary, path);
    }

    if (!isWritten) {
        (void)SDL_RemovePath(temporary);
    }

    SDL_free(old);
    SDL_free(temporary);
    return isWritten;
}

// --- The layouts in use ---

static void GetGuidText(SDL_JoystickID id, char *text) {
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), text, GUID_TEXT_SIZE);
}

static int FindSavedGuid(const char *guid) {
    for (int i = 0; i < f_SavedCount; i++) {
        if (SDL_strcasecmp(f_SavedGuids[i], guid) == 0) {
            return i;
        }
    }

    return -1;
}

static void NoteSavedGuid(const char *guid) {
    if (FindSavedGuid(guid) < 0 && f_SavedCount < SAVED_LAYOUT_MAX) {
        SDL_strlcpy(f_SavedGuids[f_SavedCount++], guid, GUID_TEXT_SIZE);
    }
}

// Notes the GUIDs of the file's layouts for this platform
static void ReadSavedGuids(const char *text, size_t size) {
    char field[64];

    SDL_snprintf(field, sizeof(field), "platform:%s,", SDL_GetPlatform());
    for (size_t start = 0; start < size;) {
        const char *line = text + start;
        const char *end = memchr(line, '\n', size - start);
        const size_t length = (end != NULL) ? (size_t)(end - line) : size - start;
        const char *comma = memchr(line, ',', length);
        const char *found = SDL_strstr(line, field);

        if (comma != NULL &&
            (size_t)(comma - line) < GUID_TEXT_SIZE &&
            line[0] != '#' &&
            found != NULL &&
            found < line + length) {
            char guid[GUID_TEXT_SIZE];

            SDL_strlcpy(guid, line, (size_t)(comma - line) + 1);
            NoteSavedGuid(guid);
        }

        start += length + 1;
    }
}

// The GUID that SDL gives a USB joystick, as SDL_CreateJoystickGUID makes
// it: the bus, then the vendor and the product, little-endian, each in the
// first two bytes of four
static SDL_GUID MakeUsbGuid(Uint16 vendor, Uint16 product) {
    SDL_GUID guid;

    SDL_zero(guid);
    guid.data[0] = 0x03; // SDL_HARDWARE_BUS_USB
    guid.data[4] = (Uint8)(vendor & 0xFF);
    guid.data[5] = (Uint8)(vendor >> 8);
    guid.data[8] = (Uint8)(product & 0xFF);
    guid.data[9] = (Uint8)(product >> 8);
    return guid;
}

static char *FindDefaultLayoutPath(void) {
    char *directory = SDL_GetPrefPath(LAYOUT_ORGANIZATION, LAYOUT_APPLICATION);
    char *path = NULL;

    if (directory == NULL) {
        return NULL;
    }

    if (SDL_asprintf(&path, "%s%s", directory, LAYOUT_FILE_NAME) < 0) {
        path = NULL;
    }

    SDL_free(directory);
    return path;
}

void LoadPadLayouts(const char *path) {
    size_t size = 0;
    char *text;
    int count;

    // A USB device's GUID is the same on every system that SDL reads it
    // through as a plain joystick, less the version, which SDL can ignore
    for (size_t i = 0; i < SDL_arraysize(f_RaphnetProducts); i++) {
        const SDL_GUID guid = MakeUsbGuid(RAPHNET_VENDOR, f_RaphnetProducts[i]);
        char text[GUID_TEXT_SIZE];
        char line[PAD_LAYOUT_LINE_MAX];

        SDL_GUIDToString(guid, text, sizeof(text));
        SDL_snprintf(line, sizeof(line), "%s,%s", text, f_RaphnetLayout);
        if (SDL_AddGamepadMapping(line) < 0) {
            SDL_Log("Can't use a built-in controller layout: %s", SDL_GetError());
        }
    }

    SDL_free(f_Path);
    f_Path = (path != NULL) ? SDL_strdup(path) : FindDefaultLayoutPath();
    f_SavedCount = 0;
    if (f_Path == NULL) {
        SDL_Log("No folder for controller layouts: %s", SDL_GetError());
        return;
    }

    text = SDL_LoadFile(f_Path, &size);
    if (text == NULL) {
        return;
    }

    ReadSavedGuids(text, size);
    SDL_free(text);
    count = SDL_AddGamepadMappingsFromFile(f_Path);
    if (count < 0) {
        SDL_Log("Can't read the controller layouts in %s: %s", f_Path, SDL_GetError());
    }
    else {
        SDL_Log("Controller layouts: %d from %s", count, f_Path);
    }
}

bool HasSavedPadLayout(SDL_JoystickID id) {
    char guid[GUID_TEXT_SIZE];

    GetGuidText(id, guid);
    return FindSavedGuid(guid) >= 0;
}

bool ForgetPadLayout(SDL_JoystickID id) {
    char guid[GUID_TEXT_SIZE];
    int found;

    GetGuidText(id, guid);
    found = FindSavedGuid(guid);
    if (f_Path == NULL || !StorePadLayout(f_Path, guid, SDL_GetPlatform(), NULL)) {
        SDL_Log("Can't forget the controller's layout: %s", SDL_GetError());
        return false;
    }

    if (found >= 0) {
        f_SavedCount--;
        SDL_memmove(
            f_SavedGuids[found],
            f_SavedGuids[found + 1],
            (size_t)(f_SavedCount - found) * GUID_TEXT_SIZE
        );
    }

    SDL_Log("Forgot the layout of controller %s", guid);
    return true;
}

// --- Setting a controller up ---

static void EndPadSetup(PadSetupStatus status) {
    if (f_Setup.joystick != NULL) {
        SDL_CloseJoystick(f_Setup.joystick);
        f_Setup.joystick = NULL;
    }

    SDL_free(f_Setup.restingAxes);
    f_Setup.restingAxes = NULL;
    f_Setup.axisCount = 0;
    f_Setup.state.status = status;
}

bool BeginPadSetup(SDL_JoystickID id) {
    SDL_Joystick *joystick;
    int count;

    if (f_Setup.state.status == PAD_SETUP_WAITING) {
        CancelPadSetup();
    }

    joystick = SDL_OpenJoystick(id);
    if (joystick == NULL) {
        SDL_Log("Can't set controller %u up: %s", (unsigned)id, SDL_GetError());
        return false;
    }

    SDL_zero(f_Setup);
    f_Setup.joystick = joystick;
    count = SDL_max(SDL_GetNumJoystickAxes(joystick), 0);
    f_Setup.restingAxes = SDL_calloc((size_t)SDL_max(count, 1), sizeof(Sint16));
    if (f_Setup.restingAxes == NULL) {
        EndPadSetup(PAD_SETUP_IDLE);
        return false;
    }

    // Where each axis rests: where it was when it came, or else where it is
    for (int i = 0; i < count; i++) {
        Sint16 rest = 0;

        if (!SDL_GetJoystickAxisInitialState(joystick, i, &rest)) {
            rest = SDL_GetJoystickAxis(joystick, i);
        }

        f_Setup.restingAxes[i] = rest;
    }

    f_Setup.axisCount = count;
    f_Setup.state.status = PAD_SETUP_WAITING;
    f_Setup.state.step = 0;
    f_Setup.state.id = id;
    SDL_strlcpy(
        f_Setup.state.name,
        (SDL_GetJoystickName(joystick) != NULL) ? SDL_GetJoystickName(joystick) : "Controller",
        sizeof(f_Setup.state.name)
    );
    SDL_Log("Controller setup: began on %s", f_Setup.state.name);
    return true;
}

// Uses and saves the layout that the steps gave
static void FinishPadSetup(void) {
    char guid[GUID_TEXT_SIZE];
    char line[PAD_LAYOUT_LINE_MAX];
    bool hasInput = false;

    for (int control = 0; control < PAD_N64_CONTROL_COUNT; control++) {
        hasInput = hasInput || f_Setup.inputs[control].kind != PAD_SETUP_INPUT_NONE;
    }

    GetGuidText(f_Setup.state.id, guid);
    if (!hasInput) {
        SDL_strlcpy(
            f_Setup.state.message,
            "Every control was skipped, so nothing changed.",
            sizeof(f_Setup.state.message)
        );
        EndPadSetup(PAD_SETUP_FAILED);
        return;
    }

    if (!WritePadLayout(
            guid,
            f_Setup.state.name,
            SDL_GetPlatform(),
            f_Setup.inputs,
            line,
            sizeof(line)
        ) ||
        SDL_AddGamepadMapping(line) < 0) {
        SDL_snprintf(
            f_Setup.state.message,
            sizeof(f_Setup.state.message),
            "SDL couldn't use the layout: %s",
            SDL_GetError()
        );
        SDL_Log("Controller setup: %s", f_Setup.state.message);
        EndPadSetup(PAD_SETUP_FAILED);
        return;
    }

    // The log keeps the line, for a built-in layout
    SDL_Log("Controller setup: the layout of %s is %s", f_Setup.state.name, line);
    if (f_Path == NULL || !StorePadLayout(f_Path, guid, SDL_GetPlatform(), line)) {
        SDL_snprintf(
            f_Setup.state.message,
            sizeof(f_Setup.state.message),
            "%s is set up for now, but couldn't be saved: %s",
            f_Setup.state.name,
            SDL_GetError()
        );
        SDL_Log("Controller setup: %s", f_Setup.state.message);
    }
    else {
        NoteSavedGuid(guid);
        SDL_snprintf(
            f_Setup.state.message,
            sizeof(f_Setup.state.message),
            "%s is set up.",
            f_Setup.state.name
        );
    }

    EndPadSetup(PAD_SETUP_DONE);
}

static void AdvancePadSetup(void) {
    f_Setup.state.step++;
    if (f_Setup.state.step >= PAD_N64_CONTROL_COUNT) {
        FinishPadSetup();
    }
}

static bool IsSameInput(const PadSetupInput *a, const PadSetupInput *b) {
    return a->kind == b->kind && a->index == b->index && a->hatValue == b->hatValue;
}

// Whether the event lets go of what the last step took
static bool IsHeldInputLetGo(const SDL_Event *event) {
    const PadSetupInput *held = &f_Setup.held;

    switch (held->kind) {
        case PAD_SETUP_INPUT_BUTTON:
            return event->type == SDL_EVENT_JOYSTICK_BUTTON_UP &&
                event->jbutton.button == held->index;
        case PAD_SETUP_INPUT_HAT:
            return event->type == SDL_EVENT_JOYSTICK_HAT_MOTION &&
                event->jhat.hat == held->index &&
                (event->jhat.value & held->hatValue) == 0;
        case PAD_SETUP_INPUT_AXIS_PLUS:
        case PAD_SETUP_INPUT_AXIS_MINUS:
        case PAD_SETUP_INPUT_AXIS_WHOLE:
        case PAD_SETUP_INPUT_AXIS_WHOLE_INVERTED:
            return event->type == SDL_EVENT_JOYSTICK_AXIS_MOTION &&
                event->jaxis.axis == held->index &&
                held->index < f_Setup.axisCount &&
                SDL_abs((int)event->jaxis.value - f_Setup.restingAxes[held->index]) <
                RELEASE_THRESHOLD;
        default:
            return true;
    }
}

// Takes the controller's own input as the step's control
static void TakePadSetupInput(const SDL_Event *event) {
    PadSetupInput input;
    char name[16];

    if (f_Setup.held.kind != PAD_SETUP_INPUT_NONE) {
        if (IsHeldInputLetGo(event)) {
            SDL_zero(f_Setup.held);
        }

        return;
    }

    if (!ReadPadSetupInput(event, f_Setup.restingAxes, f_Setup.axisCount, &input)) {
        return;
    }

    // An input that an earlier step took is likely a stick's wobble or a
    // finger left down; the step waits on
    f_Setup.held = input;
    for (int control = 0; control < f_Setup.state.step; control++) {
        if (IsSameInput(&f_Setup.inputs[control], &input)) {
            return;
        }
    }

    NameInput(&input, name, sizeof(name));
    SDL_Log("Controller setup: %s is %s", f_ControlNames[f_Setup.state.step], name);
    f_Setup.inputs[f_Setup.state.step] = input;
    AdvancePadSetup();
}

bool HandlePadSetupEvent(const SDL_Event *event) {
    if (f_Setup.state.status != PAD_SETUP_WAITING) {
        return false;
    }

    switch (event->type) {
        case SDL_EVENT_KEY_DOWN:
            if (!event->key.repeat && event->key.scancode == SDL_SCANCODE_ESCAPE) {
                CancelPadSetup();
                return true;
            }

            return false;
        case SDL_EVENT_JOYSTICK_REMOVED:
            if (event->jdevice.which == f_Setup.state.id) {
                SDL_snprintf(
                    f_Setup.state.message,
                    sizeof(f_Setup.state.message),
                    "%s went away before the setup ended.",
                    f_Setup.state.name
                );
                EndPadSetup(PAD_SETUP_FAILED);
            }

            return false;
        case SDL_EVENT_JOYSTICK_AXIS_MOTION:
        case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
        case SDL_EVENT_JOYSTICK_BUTTON_UP:
        case SDL_EVENT_JOYSTICK_HAT_MOTION:
            // The setup's controller's own events, and not their gamepad
            // twins, as the layout is made of the former
            if (event->jdevice.which == f_Setup.state.id) {
                TakePadSetupInput(event);
            }

            return true;
        case SDL_EVENT_JOYSTICK_BALL_MOTION:
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_MOTION:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
        case SDL_EVENT_GAMEPAD_SENSOR_UPDATE:
            return true;
        default:
            return false;
    }
}

void SkipPadSetupStep(void) {
    if (f_Setup.state.status == PAD_SETUP_WAITING) {
        SDL_Log("Controller setup: skipped %s", f_ControlNames[f_Setup.state.step]);
        SDL_zero(f_Setup.inputs[f_Setup.state.step]);
        AdvancePadSetup();
    }
}

void CancelPadSetup(void) {
    if (f_Setup.state.status == PAD_SETUP_WAITING) {
        SDL_strlcpy(
            f_Setup.state.message,
            "The setup was cancelled; nothing changed.",
            sizeof(f_Setup.state.message)
        );
        SDL_Log("Controller setup: cancelled");
        EndPadSetup(PAD_SETUP_CANCELLED);
    }
}

bool IsPadSetupWaiting(void) {
    return f_Setup.state.status == PAD_SETUP_WAITING;
}

void DescribePadSetup(PadSetupState *state) {
    *state = f_Setup.state;
}
