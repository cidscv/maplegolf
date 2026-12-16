/*
 * The player's settings, and the text file that holds them.
 */

#include "config.h"

#include <SDL3/SDL.h>
#include <string.h>

// Room for a problem's message, and for the name of a key, button or axis
#define PROBLEM_SIZE 256
#define NAME_SIZE 64
// How much of a line's key or value a problem quotes
#define QUOTE_LIMIT 40
#define PAD_PREFIX "pad:"
#define MOUSE_PREFIX "mouse:"

typedef enum SettingKind {
    SETTING_TEXT,
    SETTING_BOOL,
    SETTING_INT,
    SETTING_WINDOW_SIZE,
    SETTING_WINDOW_POSITION,
    SETTING_CHOICE,
    SETTING_CONTROL
} SettingKind;

// A setting's place in the file and in Config
typedef struct Setting {
    const char *section;
    const char *key;
    SettingKind kind;
    size_t offset; // Of its field in Config, or its PadControl's number
    int min; // For SETTING_INT, its least and greatest values
    int max; // For SETTING_TEXT, its field's size
    const char *comment; // Lines to explain it, or NULL
    // For SETTING_CHOICE, the names of its enum's values in order, then NULL
    const char *const *names;
} Setting;

// A stretch of the text, not ended by a NUL
typedef struct Span {
    const char *start;
    size_t length;
} Span;

// The text that FormatConfig builds; once memory runs out, it stays NULL
typedef struct TextBuilder {
    char *text;
    size_t length;
    size_t capacity;
} TextBuilder;

// The names of the gamepad's buttons, by their places rather than their
// letters, which differ from one maker to the next
static const char *const f_ButtonNames[] = {
    "south",
    "east",
    "west",
    "north",
    "back",
    "guide",
    "start",
    "leftstick",
    "rightstick",
    "leftshoulder",
    "rightshoulder",
    "dpup",
    "dpdown",
    "dpleft",
    "dpright",
    "misc1",
    "paddle1",
    "paddle2",
    "paddle3",
    "paddle4",
    "touchpad",
    "misc2",
    "misc3",
    "misc4",
    "misc5",
    "misc6",
};
SDL_COMPILE_TIME_ASSERT(button_names, SDL_arraysize(f_ButtonNames) == SDL_GAMEPAD_BUTTON_COUNT);

// The mouse's buttons and wheel, in PadMouseInput's order
static const char *const f_MouseNames[] = {
    "left",
    "middle",
    "right",
    "x1",
    "x2",
    "wheelup",
    "wheeldown",
};

SDL_COMPILE_TIME_ASSERT(mouse_names, SDL_arraysize(f_MouseNames) == PAD_MOUSE_INPUT_COUNT);

static const char *const f_AxisNames[] = {
    "leftx",
    "lefty",
    "rightx",
    "righty",
    "lefttrigger",
    "righttrigger",
};
SDL_COMPILE_TIME_ASSERT(axis_names, SDL_arraysize(f_AxisNames) == SDL_GAMEPAD_AXIS_COUNT);

// The keys whose names SDL gives as commas, which separate a control's
// sources, go by these
static const struct {
    SDL_Scancode key;
    const char *name;
} f_KeyAliases[] = {
    {SDL_SCANCODE_COMMA, "Comma"},
    {SDL_SCANCODE_KP_COMMA, "Keypad Comma"},
};

// A choice's field holds its value's index, which takes an int's size
static const char *const f_PresentNames[] = {"mailbox", "vsync", "immediate", NULL};
SDL_COMPILE_TIME_ASSERT(present_size, sizeof(PresentChoice) == sizeof(int));
static const char *const f_AntialiasingNames[] = {"off", "2x", "4x", "8x", NULL};
SDL_COMPILE_TIME_ASSERT(antialiasing_size, sizeof(AntialiasingChoice) == sizeof(int));
static const char *const f_FitNames[] = {"aspect", "integer", "stretch", NULL};
static const char *const f_AspectNames[] = {"4:3", "16:10", "16:9", "21:9", "auto", NULL};
static const char *const f_GrainNames[] = {"original", "fine", "off", NULL};
SDL_COMPILE_TIME_ASSERT(grain_size, sizeof(GrainChoice) == sizeof(int));
SDL_COMPILE_TIME_ASSERT(aspect_size, sizeof(AspectChoice) == sizeof(int));
SDL_COMPILE_TIME_ASSERT(fit_size, sizeof(FitChoice) == sizeof(int));

#define FIELD(name) offsetof(Config, name)
static const char *const f_GolferBodyNames[] = {"kid", "sherry", "azalea", "joe", NULL};
// In the stock characters' order, which their club sets follow
static const char *const f_GolferClubNames[] = {
    "plum",
    "charlie",
    "maple",
    "baby_mario",
    "luigi",
    "peach",
    "sonny",
    "wario",
    "harry",
    "mario",
    "yoshi",
    "donkey_kong",
    "bowser",
    "metal_mario",
    NULL,
};
// A golfer's section's settings
#define GOLFER(section, index, nameComment) \
    {(section), \
        "name", \
        SETTING_TEXT, \
        FIELD(golfers[index].name), \
        0, \
        CONFIG_GOLFER_NAME_SIZE, \
        (nameComment)}, \
        {(section), \
            "body", \
            SETTING_CHOICE, \
            FIELD(golfers[index].body), \
            0, \
            0, \
            NULL, \
            f_GolferBodyNames}, \
        {(section), "lefty", SETTING_BOOL, FIELD(golfers[index].isLefty), 0, 0, NULL}, \
        {(section), \
            "clubs_like", \
            SETTING_CHOICE, \
            FIELD(golfers[index].clubs), \
            0, \
            0, \
            NULL, \
            f_GolferClubNames}, \
        {(section), \
            "drive", \
            SETTING_INT, \
            FIELD(golfers[index].drive), \
            CONFIG_GOLFER_DRIVE_MIN, \
            CONFIG_GOLFER_DRIVE_MAX, \
            NULL}, \
        {(section), "launch", SETTING_INT, FIELD(golfers[index].launch), -5, 5, NULL}, \
        {(section), "spin", SETTING_INT, FIELD(golfers[index].spin), -100, 100, NULL}, \
        {(section), "lie", SETTING_INT, FIELD(golfers[index].lie), -4, 4, NULL}, { \
        (section), "mishit", SETTING_INT, FIELD(golfers[index].mishit), -3, 4, NULL \
    }
#define CONTROL(key, control) {"controls", (key), SETTING_CONTROL, (control), 0, 0, NULL}
// A controller's own stick's section's settings, which the file has only
// while a controller uses it
#define STICK(section, index, comment) \
    {(section), \
        "controller", \
        SETTING_TEXT, \
        FIELD(sticks[index].guid), \
        0, \
        PAD_GUID_SIZE, \
        (comment)}, \
        {(section), "name", SETTING_TEXT, FIELD(sticks[index].name), 0, PAD_NAME_SIZE, NULL}, \
        {(section), \
            "dead_zone", \
            SETTING_INT, \
            FIELD(sticks[index].shape.deadZone), \
            0, \
            PAD_AXIS_MAX - 1, \
            NULL}, \
        {(section), \
            "full_throw", \
            SETTING_INT, \
            FIELD(sticks[index].shape.fullThrow), \
            1, \
            PAD_AXIS_MAX, \
            NULL}, \
        {(section), \
            "range", \
            SETTING_INT, \
            FIELD(sticks[index].shape.range), \
            1, \
            PAD_STICK_RANGE_MAX, \
            NULL}, \
        {(section), \
            "one_to_one", \
            SETTING_BOOL, \
            FIELD(sticks[index].shape.isOneToOne), \
            0, \
            0, \
            NULL}, \
    { \
        (section), "raphnetraw", SETTING_BOOL, FIELD(sticks[index].readsDirectly), 0, 0, NULL \
    }
#define STICK_COMMENT \
    "A controller's own stick, in place of the [controls] stick's: the\n" \
    "controller's SDL GUID, as the log names it; its name, for you to know\n" \
    "it; its dead zone, full throw and range, as there; and one_to_one, true\n" \
    "to pass an N64 adapter's own stick values through, each axis whole to\n" \
    "80, which ignores those three; and raphnetraw, true to read a raphnet\n" \
    "adapter's N64 controller straight, buttons and stick, past the bindings"

static const Setting f_Settings[] = {
    {"game",
        "rom",
        SETTING_TEXT,
        FIELD(romPath),
        0,
        CONFIG_PATH_SIZE,
        "The ROM to play when none is named on the command line; empty to look\n"
        "for baserom.us.z64 beside the program and in the current folder"},
    {"game",
        "pause_when_unfocused",
        SETTING_BOOL,
        FIELD(pausesWhenUnfocused),
        0,
        0,
        "Whether the game pauses while another window has the focus"},
    {"video",
        "scale",
        SETTING_INT,
        FIELD(renderScale),
        0,
        CONFIG_SCALE_MAX,
        "How many times the N64's 320x240 to draw at, from 1 to 8, or 0 to draw\n"
        "at the display's height, or with fit = integer, the most that fits it.\n"
        "resolution takes precedence when it isn't 0."},
    {"video",
        "resolution",
        SETTING_INT,
        FIELD(renderHeight),
        0,
        CONFIG_RESOLUTION_MAX,
        "The height to draw at, in pixels, from 240 to 4320, such as 1080, 1440\n"
        "or 2160, with the width at the N64's 4:3; or 0 to follow scale"},
    {"video", "fullscreen", SETTING_BOOL, FIELD(isFullscreen), 0, 0, "Whether to start fullscreen"},
    {"video",
        "present",
        SETTING_CHOICE,
        FIELD(present),
        0,
        0,
        "mailbox shows the newest frame at each refresh, vsync shows every frame\n"
        "and may wait, and immediate shows each at once and may tear",
        f_PresentNames},
    {"video",
        "antialiasing",
        SETTING_CHOICE,
        FIELD(antialiasing),
        0,
        0,
        "off, 2x, 4x or 8x: how many samples a pixel to draw edges with, or the\n"
        "most that the GPU has",
        f_AntialiasingNames},
    {"video",
        "fit",
        SETTING_CHOICE,
        FIELD(fit),
        0,
        0,
        "aspect fills as much of the window as the N64's 4:3 shape allows,\n"
        "integer shows it at a whole multiple of 320x240 so that its pixels are\n"
        "even, and stretch fills the whole window",
        f_FitNames},
    {"video",
        "frame_rate",
        SETTING_INT,
        FIELD(frameRate),
        0,
        CONFIG_FRAME_RATE_MAX,
        "Frames a second to draw, up to 360, or 0 for the display's refresh rate;\n"
        "30 draws only the game's own frames. The game plays at its own pace either\n"
        "way.",
        NULL},
    {"video",
        "aspect",
        SETTING_CHOICE,
        FIELD(aspect),
        0,
        0,
        "4:3, 16:10, 16:9, 21:9 or auto: the screen's shape. Wider than the N64's\n"
        "4:3, the 3D view shows more to each side; auto takes the display's.",
        f_AspectNames},
    {"video",
        "ground_grain",
        SETTING_CHOICE,
        FIELD(groundGrain),
        0,
        0,
        "original, fine or off: the grain over the ground's texture. The N64's\n"
        "shows coarse at a high resolution; fine draws it at a quarter of its size.",
        f_GrainNames},
    {"window",
        "width",
        SETTING_WINDOW_SIZE,
        FIELD(windowWidth),
        0,
        0,
        "The window's size, from 160 to 16384, or 0 for the default; on a\n"
        "display that scales, in its units rather than pixels. The game\n"
        "remembers the window's size and place here when it ends."},
    {"window", "height", SETTING_WINDOW_SIZE, FIELD(windowHeight), 0, 0, NULL},
    {"window",
        "position",
        SETTING_WINDOW_POSITION,
        0,
        0,
        0,
        "Where the window's top left goes, as x, y; empty to let the system\n"
        "place it"},
    {"audio", "volume", SETTING_INT, FIELD(volume), 0, CONFIG_VOLUME_MAX, "From 0, silent, to 100"},
    {"enhancements",
        "always_night",
        SETTING_BOOL,
        FIELD(isAlwaysNight),
        0,
        0,
        "Every hole in the night's colors, as a sudden death's, from the next hole.\n"
        "Online, every player plays by the host's enhancements."},
    {"enhancements",
        "clear_skies",
        SETTING_BOOL,
        FIELD(hasClearSkies),
        0,
        0,
        "No wind and no rain, from the next hole"},
    {"enhancements",
        "easy_shot",
        SETTING_BOOL,
        FIELD(hasEasyShot),
        0,
        0,
        "The swing's last press, its impact, makes itself on the mark"},
    {"enhancements",
        "tap_in",
        SETTING_BOOL,
        FIELD(hasTapIn),
        0,
        0,
        "With the putter, within 5 feet of the cup, one press holes the ball"},
    {"enhancements",
        "gbc_golfers",
        SETTING_BOOL,
        FIELD(hasGbcGolfers),
        0,
        0,
        "The Game Boy Color golfers, Kid, Sherry, Azalea and Joe, on the\n"
        "character select, with the port's stats; false for none, as for the tests'\n"
        "recordings"},
    {"enhancements",
        "skip_flight",
        SETTING_BOOL,
        FIELD(canSkipFlight),
        0,
        0,
        "A, as the ball flies, skips to where it stops, or to near the cup"},
    {"online",
        "name",
        SETTING_TEXT,
        FIELD(playerName),
        0,
        CONFIG_NAME_SIZE,
        "The name that the other players see, up to 16 letters, digits and\n"
        "punctuation; empty for your player number"},
    {"online",
        "relay",
        SETTING_TEXT,
        FIELD(relayAddress),
        0,
        CONFIG_ADDRESS_SIZE,
        "The relay server that online games meet through, by a room's code, as\n"
        "name or name:port; empty for the one the game was built with"},
    {"online",
        "address",
        SETTING_TEXT,
        FIELD(directAddress),
        0,
        CONFIG_ADDRESS_SIZE,
        "The host's address last joined straight, without the relay"},
    {"online",
        "port",
        SETTING_INT,
        FIELD(directPort),
        1,
        65535,
        "The UDP port that a host listens on when the others join it straight"},
    {"online",
        "auto_input_delay",
        SETTING_BOOL,
        FIELD(isInputDelayAuto),
        0,
        0,
        "For a host: whether to choose the input delay from the players' round\n"
        "trips, as the game starts, rather than take input_delay"},
    {"online",
        "input_delay",
        SETTING_INT,
        FIELD(inputDelay),
        0,
        CONFIG_INPUT_DELAY_MAX,
        "For a host: the game's frames, a 30th of a second each, between a\n"
        "press and its effect, which hides the trip between the players"},
    {"online",
        "golf_mode",
        SETTING_BOOL,
        FIELD(isGolfMode),
        0,
        0,
        "For a host: golf mode, in which the player taking their turn has no\n"
        "input delay, and the others, who watch, have more"},
    GOLFER(
        "golfer1",
        0,
        "The Game Boy Color golfers, which the character creator edits: a name of\n"
        "up to 10 letters; the body, kid, sherry, azalea or joe; lefty; whose clubs\n"
        "theirs follow, plum, charlie, maple, baby_mario, luigi, peach, sonny,\n"
        "wario, harry, mario, yoshi, donkey_kong, bowser or metal_mario; the drive,\n"
        "150 to 400 yards; launch, -5 to 5 degrees; spin, -100, a fade, to 100, a\n"
        "draw; lie, -4 to 4, how well from the rough and sand; and mishit, -3 to 4,\n"
        "higher for fewer and smaller mishits"
    ),
    GOLFER("golfer2", 1, NULL),
    GOLFER("golfer3", 2, NULL),
    GOLFER("golfer4", 3, NULL),
    CONTROL("a", PAD_CONTROL_A),
    CONTROL("b", PAD_CONTROL_B),
    CONTROL("z", PAD_CONTROL_Z),
    CONTROL("start", PAD_CONTROL_START),
    CONTROL("l", PAD_CONTROL_L),
    CONTROL("r", PAD_CONTROL_R),
    CONTROL("c_up", PAD_CONTROL_C_UP),
    CONTROL("c_down", PAD_CONTROL_C_DOWN),
    CONTROL("c_left", PAD_CONTROL_C_LEFT),
    CONTROL("c_right", PAD_CONTROL_C_RIGHT),
    CONTROL("d_up", PAD_CONTROL_D_UP),
    CONTROL("d_down", PAD_CONTROL_D_DOWN),
    CONTROL("d_left", PAD_CONTROL_D_LEFT),
    CONTROL("d_right", PAD_CONTROL_D_RIGHT),
    CONTROL("stick_up", PAD_CONTROL_STICK_UP),
    CONTROL("stick_down", PAD_CONTROL_STICK_DOWN),
    CONTROL("stick_left", PAD_CONTROL_STICK_LEFT),
    CONTROL("stick_right", PAD_CONTROL_STICK_RIGHT),
    CONTROL("stick_slow", PAD_CONTROL_STICK_SLOW),
    {"controls",
        "stick_dead_zone",
        SETTING_INT,
        FIELD(bindings.stick.deadZone),
        0,
        PAD_AXIS_MAX - 1,
        "How far the stick goes, out of 32767, before it moves the N64's, which\n"
        "must be less than its full throw"},
    {"controls",
        "stick_full_throw",
        SETTING_INT,
        FIELD(bindings.stick.fullThrow),
        1,
        PAD_AXIS_MAX,
        "How far, out of 32767, it goes to move the N64's all the way"},
    {"controls",
        "stick_range",
        SETTING_INT,
        FIELD(bindings.stick.range),
        1,
        PAD_STICK_RANGE_MAX,
        "How far the N64's stick goes all the way, from 1 to 80"},
    {"controls",
        "slow_stick_tilt",
        SETTING_INT,
        FIELD(bindings.slowStickPercent),
        PAD_SLOW_STICK_MIN,
        PAD_SLOW_STICK_MAX,
        "The stick's tilt while stick_slow is held, as a percentage"},
    {"controls",
        "mouse_aim",
        SETTING_BOOL,
        FIELD(bindings.isMouseAiming),
        0,
        0,
        "Whether the mouse, going left and right, aims a turn's shot"},
    {"controls",
        "mouse_aim_speed",
        SETTING_INT,
        FIELD(bindings.mouseTurn),
        PAD_MOUSE_TURN_MIN,
        PAD_MOUSE_TURN_MAX,
        "How far it turns the aim for each pixel, in hundredths of a degree"},
    {"controls",
        "mouse_wheel_hold",
        SETTING_INT,
        FIELD(bindings.wheelHold),
        PAD_WHEEL_HOLD_MIN,
        PAD_WHEEL_HOLD_MAX,
        "While aiming, the game's frames for which each of the mouse wheel's\n"
        "notches holds its control, as for C Up and C Down to move the camera"},
    STICK("stick1", 0, STICK_COMMENT),
    STICK("stick2", 1, STICK_COMMENT),
    STICK("stick3", 2, STICK_COMMENT),
    STICK("stick4", 3, STICK_COMMENT),
    STICK("stick5", 4, STICK_COMMENT),
    STICK("stick6", 5, STICK_COMMENT),
    STICK("stick7", 6, STICK_COMMENT),
    STICK("stick8", 7, STICK_COMMENT),
};

SDL_COMPILE_TIME_ASSERT(stick_sections, PAD_STICK_PROFILE_MAX == 8);

static const char f_FileComment[] =
    "Mario Golf's settings. Lines that start with # are comments. The game\n"
    "rewrites this file to remember its window, keeping the settings but not\n"
    "comments of your own.";

static const char f_ProfileComment[] =
    "A controls profile of Mario Golf's: the [controls] section of its\n"
    "settings, which the settings menu's Controls page saves and loads.";

static const char f_ControlsComment[] =
    "Each N64 control takes up to 4 sources, separated by commas: a key by\n"
    "its name (X, Return, Left Shift, Up, Comma), pad: and a gamepad button\n"
    "(pad:south, pad:east, pad:west, pad:north, pad:start, pad:back,\n"
    "pad:leftshoulder, pad:rightshoulder, pad:dpup, pad:leftstick, ...), or\n"
    "pad:, + or -, and a gamepad axis, for one half of it (pad:-lefty,\n"
    "pad:+righttrigger); or mouse: and left, middle, right, x1, x2, wheelup\n"
    "or wheeldown. An empty value unbinds the control. stick_slow, held, tilts\n"
    "the stick only part of the way.";

// --- Settings ---

// Phones' GPUs pay more for each sample than desktops' do, so they draw
// with one by default
#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)
#    define DEFAULT_ANTIALIASING ANTIALIASING_OFF
#else
#    define DEFAULT_ANTIALIASING ANTIALIASING_4X
#endif

// The golfers as the port first made them: Kid an all-rounder with clubs
// like Yoshi's, Sherry for control with Peach's, Azalea for finesse with
// Baby Mario's, and Joe, left-handed, for power with Wario's
static const GolferConfig f_DefaultGolfers[CONFIG_GOLFER_COUNT] = {
    {"Kid", 0, false, 10, 250, 0, 0, 0, 1},
    {"Sherry", 1, false, 5, 240, 0, 8, 2, 2},
    {"Azalea", 2, false, 3, 235, 2, 0, 1, 4},
    {"Joe", 3, true, 7, 270, 0, -10, -1, -2},
};

void SetDefaultGolfer(int slot, GolferConfig *golfer) {
    if (slot >= 0 && slot < CONFIG_GOLFER_COUNT) {
        *golfer = f_DefaultGolfers[slot];
    }
}

void SetDefaultConfig(Config *config) {
    SDL_assert(config != NULL);
    SDL_zerop(config);
    config->renderScale = 0;
    config->renderHeight = 0;
    config->isFullscreen = false;
    config->present = PRESENT_MAILBOX;
    config->antialiasing = DEFAULT_ANTIALIASING;
    config->fit = FIT_ASPECT;
    config->aspect = ASPECT_4_3;
    config->pausesWhenUnfocused = true;
    config->volume = CONFIG_VOLUME_MAX;
    config->directPort = CONFIG_DEFAULT_PORT;
    config->isInputDelayAuto = true;
    config->isGolfMode = true;
    config->hasGbcGolfers = true;
    SDL_memcpy(config->golfers, f_DefaultGolfers, sizeof(config->golfers));
    config->inputDelay = CONFIG_DEFAULT_INPUT_DELAY;
    SetDefaultPadBindings(&config->bindings);
    // A controller's own stick starts as the bindings' does
    for (int i = 0; i < PAD_STICK_PROFILE_MAX; i++) {
        config->sticks[i].shape = config->bindings.stick;
    }
}

static void *SettingField(Config *config, const Setting *setting) {
    return (char *)config + setting->offset;
}

static const void *ConstSettingField(const Config *config, const Setting *setting) {
    return (const char *)config + setting->offset;
}

// --- Spans ---

static bool IsLineSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

static Span TrimSpan(Span span) {
    while (span.length > 0 && IsLineSpace(span.start[0])) {
        span.start++;
        span.length--;
    }

    while (span.length > 0 && IsLineSpace(span.start[span.length - 1])) {
        span.length--;
    }

    return span;
}

static bool IsSpanIgnoringCase(Span span, const char *text) {
    return SDL_strlen(text) == span.length && SDL_strncasecmp(span.start, text, span.length) == 0;
}

// Copies the span to a NUL-ended name, or gives false when it holds a NUL
// or doesn't fit
static bool CopySpan(Span span, char *name, size_t size) {
    if (span.length >= size || memchr(span.start, '\0', span.length) != NULL) {
        return false;
    }

    SDL_memcpy(name, span.start, span.length);
    name[span.length] = '\0';
    return true;
}

// --- Values ---

static bool ParseInt(Span span, int min, int max, int *value) {
    char digits[16];
    char *end;
    long long number;

    if (!CopySpan(span, digits, sizeof(digits)) || digits[0] == '\0') {
        return false;
    }

    number = SDL_strtoll(digits, &end, 10);
    if (*end != '\0' || number < min || number > max) {
        return false;
    }

    *value = (int)number;
    return true;
}

static bool ParseBool(Span span, bool *value) {
    if (IsSpanIgnoringCase(span, "true") ||
        IsSpanIgnoringCase(span, "yes") ||
        IsSpanIgnoringCase(span, "on")) {
        *value = true;
        return true;
    }

    if (IsSpanIgnoringCase(span, "false") ||
        IsSpanIgnoringCase(span, "no") ||
        IsSpanIgnoringCase(span, "off")) {
        *value = false;
        return true;
    }

    return false;
}

// Finds a name in a table, ignoring case, and gives its index or -1
static int FindName(Span span, const char *const *names, int count) {
    int i;

    for (i = 0; i < count; i++) {
        if (IsSpanIgnoringCase(span, names[i])) {
            return i;
        }
    }

    return -1;
}

// Sets a choice's field to the index of the name that the span gives
static bool ParseChoice(Span span, const char *const *names, void *field) {
    int i;

    for (i = 0; names[i] != NULL; i++) {
        if (IsSpanIgnoringCase(span, names[i])) {
            SDL_memcpy(field, &i, sizeof(i));
            return true;
        }
    }

    return false;
}

static bool ParseWindowSize(Span span, int *value) {
    int size;

    if (!ParseInt(span, 0, CONFIG_WINDOW_SIZE_MAX, &size) ||
        (size != 0 && size < CONFIG_WINDOW_SIZE_MIN)) {
        return false;
    }

    *value = size;
    return true;
}

// Takes the item before the first comma, trimmed, leaving the rest after
// it; with no comma, takes all that's left and says it was the last
static Span TakeItem(Span *rest, bool *isLast) {
    const char *comma = memchr(rest->start, ',', rest->length);
    Span item = *rest;

    *isLast = (comma == NULL);
    if (comma != NULL) {
        item.length = (size_t)(comma - rest->start);
        rest->start = comma + 1;
        rest->length -= item.length + 1;
    }
    else {
        rest->start += rest->length;
        rest->length = 0;
    }

    return TrimSpan(item);
}

static bool ParseWindowPosition(Span span, Config *config) {
    const int limit = CONFIG_WINDOW_POSITION_LIMIT;
    Span rest = span;
    bool isLast;
    Span x;
    Span y;
    int windowX;
    int windowY;

    if (span.length == 0) {
        config->hasWindowPosition = false;
        config->windowX = 0;
        config->windowY = 0;
        return true;
    }

    // With no comma, y is empty, and can't be read
    x = TakeItem(&rest, &isLast);
    y = TakeItem(&rest, &isLast);
    if (!isLast || !ParseInt(x, -limit, limit, &windowX) || !ParseInt(y, -limit, limit, &windowY)) {
        return false;
    }

    config->hasWindowPosition = true;
    config->windowX = windowX;
    config->windowY = windowY;
    return true;
}

// Reads a key's name, or one of the gamepad's buttons or half axes
static bool ParsePadSource(Span span, PadSource *source) {
    const size_t prefixLength = SDL_strlen(PAD_PREFIX);
    char name[NAME_SIZE];
    SDL_Scancode key;
    size_t i;
    int index;

    if (span.length > SDL_strlen(MOUSE_PREFIX) &&
        SDL_strncasecmp(span.start, MOUSE_PREFIX, SDL_strlen(MOUSE_PREFIX)) == 0) {
        const Span mouse = {
            span.start + SDL_strlen(MOUSE_PREFIX),
            span.length - SDL_strlen(MOUSE_PREFIX)
        };

        index = FindName(mouse, f_MouseNames, (int)SDL_arraysize(f_MouseNames));
        source->kind = PAD_SOURCE_MOUSE;
        source->code = (uint16_t)index;
        return index >= 0;
    }

    if (span.length > prefixLength && SDL_strncasecmp(span.start, PAD_PREFIX, prefixLength) == 0) {
        Span pad = {span.start + prefixLength, span.length - prefixLength};

        if (pad.start[0] == '+' || pad.start[0] == '-') {
            const Span axis = {pad.start + 1, pad.length - 1};

            index = FindName(axis, f_AxisNames, (int)SDL_arraysize(f_AxisNames));
            source->kind = (pad.start[0] == '+') ? PAD_SOURCE_AXIS_PLUS : PAD_SOURCE_AXIS_MINUS;
        }
        else {
            index = FindName(pad, f_ButtonNames, (int)SDL_arraysize(f_ButtonNames));
            source->kind = PAD_SOURCE_BUTTON;
        }

        source->code = (uint16_t)index;
        return index >= 0;
    }

    for (i = 0; i < SDL_arraysize(f_KeyAliases); i++) {
        if (IsSpanIgnoringCase(span, f_KeyAliases[i].name)) {
            source->kind = PAD_SOURCE_KEY;
            source->code = (uint16_t)f_KeyAliases[i].key;
            return true;
        }
    }

    if (!CopySpan(span, name, sizeof(name)) || SDL_strchr(name, ',') != NULL) {
        return false;
    }

    key = SDL_GetScancodeFromName(name);
    if (key == SDL_SCANCODE_UNKNOWN) {
        return false;
    }

    source->kind = PAD_SOURCE_KEY;
    source->code = (uint16_t)key;
    return true;
}

// Reads a control's sources, all or none; an empty item, as a comma at
// the end leaves, is no source
static bool ParseControl(Span span, PadBindings *bindings, PadControl control) {
    PadBindings parsed = *bindings;
    Span rest = span;
    bool isLast = (span.length == 0);

    ClearPadSources(&parsed, control);
    while (!isLast) {
        const Span item = TakeItem(&rest, &isLast);
        PadSource source;

        if (!ParsePadSource(item, &source) || !AddPadSource(&parsed, control, source)) {
            return false;
        }
    }

    SDL_memcpy(
        bindings->sources[control],
        parsed.sources[control],
        sizeof(parsed.sources[control])
    );
    return true;
}

// Sets a setting from its value, or gives false and changes nothing
static bool ParseSetting(const Setting *setting, Span value, Config *config) {
    switch (setting->kind) {
        case SETTING_TEXT:
            return CopySpan(value, SettingField(config, setting), (size_t)setting->max);
        case SETTING_BOOL:
            return ParseBool(value, SettingField(config, setting));
        case SETTING_INT:
            return ParseInt(value, setting->min, setting->max, SettingField(config, setting));
        case SETTING_WINDOW_SIZE:
            return ParseWindowSize(value, SettingField(config, setting));
        case SETTING_WINDOW_POSITION:
            return ParseWindowPosition(value, config);
        case SETTING_CHOICE:
            return ParseChoice(value, setting->names, SettingField(config, setting));
        case SETTING_CONTROL:
            return ParseControl(value, &config->bindings, (PadControl)setting->offset);
        default:
            return false;
    }
}

// --- Reading ---

// Tells the handler of a problem, quoting a stretch of the line
static int ReportProblem(
    ConfigProblemHandler handler,
    void *context,
    int line,
    const char *what,
    Span quoted
) {
    char problem[PROBLEM_SIZE];
    char quote[QUOTE_LIMIT + 1];
    size_t i;

    if (handler == NULL) {
        return 1;
    }

    // The quote keeps to printable ASCII, whatever the file holds
    for (i = 0; i < quoted.length && i < QUOTE_LIMIT; i++) {
        const unsigned char c = (unsigned char)quoted.start[i];

        quote[i] = (c >= 0x20 && c < 0x7F) ? (char)c : '?';
    }

    quote[i] = '\0';
    (void)SDL_snprintf(
        problem,
        sizeof(problem),
        "%s: %s%s",
        what,
        quote,
        (quoted.length > QUOTE_LIMIT) ? "..." : ""
    );
    handler(context, line, problem);
    return 1;
}

static const Setting *FindSetting(Span section, Span key) {
    size_t i;

    for (i = 0; i < SDL_arraysize(f_Settings); i++) {
        if (IsSpanIgnoringCase(section, f_Settings[i].section) &&
            IsSpanIgnoringCase(key, f_Settings[i].key)) {
            return &f_Settings[i];
        }
    }

    return NULL;
}

static bool IsSection(Span name) {
    size_t i;

    for (i = 0; i < SDL_arraysize(f_Settings); i++) {
        if (IsSpanIgnoringCase(name, f_Settings[i].section)) {
            return true;
        }
    }

    return false;
}

int ParseConfig(
    const char *text,
    size_t size,
    Config *config,
    ConfigProblemHandler handler,
    void *context
) {
    const StickShape stickBefore = config->bindings.stick;
    PadStickProfile sticksBefore[PAD_STICK_PROFILE_MAX];
    const char *end = text + size;
    const char *next = text;
    Span section = {NULL, 0};
    bool isSectionKnown = false;
    int problems = 0;
    int line = 0;

    SDL_assert((text != NULL || size == 0) && config != NULL);
    SDL_memcpy(sticksBefore, config->sticks, sizeof(sticksBefore));
    while (next < end) {
        const char *lineEnd = memchr(next, '\n', (size_t)(end - next));
        Span span;
        const char *equals;

        lineEnd = (lineEnd != NULL) ? lineEnd : end;
        span.start = next;
        span.length = (size_t)(lineEnd - next);
        span = TrimSpan(span);
        next = (lineEnd < end) ? lineEnd + 1 : end;
        line++;
        if (span.length == 0 || span.start[0] == '#' || span.start[0] == ';') {
            continue;
        }

        if (span.start[0] == '[') {
            if (span.start[span.length - 1] != ']' || span.length < 2) {
                problems += ReportProblem(handler, context, line, "Not a section", span);
                section.start = NULL;
                section.length = 0;
                isSectionKnown = true;
                continue;
            }

            section.start = span.start + 1;
            section.length = span.length - 2;
            section = TrimSpan(section);
            isSectionKnown = IsSection(section);
            if (!isSectionKnown) {
                problems += ReportProblem(handler, context, line, "No such section", section);
            }

            continue;
        }

        // An unknown section's lines are its header's problem alone
        if (!isSectionKnown && section.start != NULL) {
            continue;
        }

        equals = memchr(span.start, '=', span.length);
        if (equals == NULL) {
            problems += ReportProblem(handler, context, line, "Not a setting", span);
        }
        else {
            const Span key = TrimSpan((Span) {span.start, (size_t)(equals - span.start)});
            const Span value =
                TrimSpan((Span) {equals + 1, (size_t)(span.start + span.length - equals - 1)});
            const Setting *setting = FindSetting(section, key);

            if (setting == NULL) {
                problems += ReportProblem(handler, context, line, "No such setting", key);
            }
            else if (!ParseSetting(setting, value, config)) {
                problems += ReportProblem(handler, context, line, "Can't use the value", span);
            }
        }
    }

    if (!IsStickShapeValid(&config->bindings.stick)) {
        config->bindings.stick = stickBefore;
        problems += ReportProblem(
            handler,
            context,
            0,
            "The stick's dead zone must be less than its full throw",
            (Span) {"", 0}
        );
    }

    for (int i = 0; i < PAD_STICK_PROFILE_MAX; i++) {
        if (config->sticks[i].guid[0] != '\0' && !IsStickShapeValid(&config->sticks[i].shape)) {
            config->sticks[i] = sticksBefore[i];
            problems += ReportProblem(
                handler,
                context,
                0,
                "A controller's stick's dead zone must be less than its full throw",
                (Span) {"", 0}
            );
        }
    }

    return problems;
}

// --- Writing ---

static void AppendText(TextBuilder *builder, const char *format, ...) SDL_PRINTF_VARARG_FUNC(2);

static void AppendText(TextBuilder *builder, const char *format, ...) {
    va_list arguments;
    int length;

    if (builder->text == NULL) {
        return;
    }

    va_start(arguments, format);
    length = SDL_vsnprintf(
        builder->text + builder->length,
        builder->capacity - builder->length,
        format,
        arguments
    );
    va_end(arguments);
    if (length < 0) {
        SDL_free(builder->text);
        builder->text = NULL;
        return;
    }

    if ((size_t)length >= builder->capacity - builder->length) {
        const size_t capacity = (builder->length + (size_t)length + 1) * 2;
        char *grown = SDL_realloc(builder->text, capacity);

        if (grown == NULL) {
            SDL_free(builder->text);
            builder->text = NULL;
            return;
        }

        builder->text = grown;
        builder->capacity = capacity;
        va_start(arguments, format);
        (void)SDL_vsnprintf(
            builder->text + builder->length,
            builder->capacity - builder->length,
            format,
            arguments
        );
        va_end(arguments);
    }

    builder->length += (size_t)length;
}

// Writes each line of a comment after a "# "
static void AppendComment(TextBuilder *builder, const char *comment) {
    const char *line = comment;

    while (line != NULL && *line != '\0') {
        const char *lineEnd = SDL_strchr(line, '\n');
        const size_t length = (lineEnd != NULL) ? (size_t)(lineEnd - line) : SDL_strlen(line);

        AppendText(builder, "# %.*s\n", (int)length, line);
        line = (lineEnd != NULL) ? lineEnd + 1 : NULL;
    }
}

static const char *NameKey(SDL_Scancode key) {
    size_t i;

    for (i = 0; i < SDL_arraysize(f_KeyAliases); i++) {
        if (f_KeyAliases[i].key == key) {
            return f_KeyAliases[i].name;
        }
    }

    return SDL_GetScancodeName(key);
}

static void AppendPadSource(TextBuilder *builder, PadSource source) {
    switch (source.kind) {
        case PAD_SOURCE_KEY:
            AppendText(builder, "%s", NameKey((SDL_Scancode)source.code));
            break;
        case PAD_SOURCE_BUTTON:
            SDL_assert(source.code < SDL_arraysize(f_ButtonNames));
            AppendText(builder, PAD_PREFIX "%s", f_ButtonNames[source.code]);
            break;
        case PAD_SOURCE_AXIS_PLUS:
        case PAD_SOURCE_AXIS_MINUS:
            SDL_assert(source.code < SDL_arraysize(f_AxisNames));
            AppendText(
                builder,
                PAD_PREFIX "%c%s",
                (source.kind == PAD_SOURCE_AXIS_PLUS) ? '+' : '-',
                f_AxisNames[source.code]
            );
            break;
        case PAD_SOURCE_MOUSE:
            SDL_assert(source.code < SDL_arraysize(f_MouseNames));
            AppendText(builder, MOUSE_PREFIX "%s", f_MouseNames[source.code]);
            break;
        default:
            break;
    }
}

// The name of the value that a choice's field holds
static const char *ChoiceName(const char *const *names, const void *field) {
    int index;
    int i;

    SDL_memcpy(&index, field, sizeof(index));
    for (i = 0; names[i] != NULL; i++) {
        if (i == index) {
            return names[i];
        }
    }

    SDL_assert(!"a choice's field holds no name's index");
    return names[0];
}

static void AppendSettingValue(TextBuilder *builder, const Setting *setting, const Config *config) {
    const void *field = ConstSettingField(config, setting);
    int i;

    switch (setting->kind) {
        case SETTING_TEXT:
            AppendText(builder, "%s", (const char *)field);
            break;
        case SETTING_BOOL:
            AppendText(builder, "%s", *(const bool *)field ? "true" : "false");
            break;
        case SETTING_INT:
        case SETTING_WINDOW_SIZE:
            AppendText(builder, "%d", *(const int *)field);
            break;
        case SETTING_WINDOW_POSITION:
            if (config->hasWindowPosition) {
                AppendText(builder, "%d, %d", config->windowX, config->windowY);
            }
            break;
        case SETTING_CHOICE:
            AppendText(builder, "%s", ChoiceName(setting->names, field));
            break;
        case SETTING_CONTROL:
            for (i = 0; i < PAD_SOURCES_PER_CONTROL; i++) {
                const PadSource source = config->bindings.sources[setting->offset][i];

                if (source.kind != PAD_SOURCE_NONE) {
                    AppendText(builder, "%s", (i > 0) ? ", " : "");
                    AppendPadSource(builder, source);
                }
            }
            break;
        default:
            break;
    }
}

// Whether a setting belongs to a controller's stick that no controller uses
static bool IsUnusedStickSetting(const Setting *setting, const Config *config) {
    const char *section = setting->section;
    int index;

    if (SDL_strncmp(section, "stick", 5) != 0 ||
        section[5] < '1' ||
        section[5] > '8' ||
        section[6] != '\0') {
        return false;
    }

    index = section[5] - '1';
    return config->sticks[index].guid[0] == '\0';
}

// The settings, or only one section's when only is not NULL, after a comment
static char *FormatSettings(const Config *config, const char *only, const char *comment) {
    TextBuilder builder;
    const char *section = "";
    size_t keyEnd;
    size_t i;

    SDL_assert(config != NULL);
    builder.capacity = 4096;
    builder.length = 0;
    builder.text = SDL_malloc(builder.capacity);
    AppendComment(&builder, comment);
    for (i = 0; i < SDL_arraysize(f_Settings); i++) {
        const Setting *setting = &f_Settings[i];

        if (IsUnusedStickSetting(setting, config) ||
            (only != NULL && SDL_strcmp(setting->section, only) != 0)) {
            continue;
        }

        if (SDL_strcmp(setting->section, section) != 0) {
            section = setting->section;
            AppendText(&builder, "\n[%s]\n", section);
            if (setting->kind == SETTING_CONTROL) {
                AppendComment(&builder, f_ControlsComment);
            }
        }

        if (setting->comment != NULL) {
            AppendComment(&builder, setting->comment);
        }

        AppendText(&builder, "%s = ", setting->key);
        keyEnd = builder.length;
        AppendSettingValue(&builder, setting, config);
        // An empty value has no space after its =
        if (builder.text != NULL && builder.length == keyEnd) {
            builder.length--;
        }

        AppendText(&builder, "\n");
    }

    return builder.text;
}

char *FormatConfig(const Config *config) {
    return FormatSettings(config, NULL, f_FileComment);
}

char *FormatControlsProfile(const PadBindings *bindings) {
    Config config;

    SDL_assert(bindings != NULL);
    SetDefaultConfig(&config);
    config.bindings = *bindings;
    return FormatSettings(&config, "controls", f_ProfileComment);
}

bool ParseControlsProfile(const char *text, size_t size, PadBindings *bindings, int *problems) {
    Config config;
    int count;

    SDL_assert(bindings != NULL);
    SetDefaultConfig(&config);
    count = ParseConfig(text, size, &config, NULL, NULL);
    if (problems != NULL) {
        *problems = count;
    }

    *bindings = config.bindings;
    return IsStickShapeValid(&bindings->stick);
}
