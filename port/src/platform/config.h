/*
 * The player's settings, and the text file that holds them: lines of
 * "key = value" under "[section]" headers, with "#" or ";" starting a
 * comment line. FormatConfig writes every setting with its explanation,
 * and ParseConfig reads them back.
 *
 * A control's value lists up to PAD_SOURCES_PER_CONTROL sources, separated
 * by commas: a key by SDL's name for it (X, Return, Left Shift, Up), with
 * Comma and Keypad Comma for the keys whose names are commas; "pad:" and
 * a gamepad button's name (pad:south, pad:start, pad:dpup); or "pad:", a
 * sign and a gamepad axis's name, for one half of the axis (pad:-lefty,
 * pad:+righttrigger). An empty value unbinds the control.
 */

#ifndef PORT_PLATFORM_CONFIG_H
#define PORT_PLATFORM_CONFIG_H

#include <stdbool.h>
#include <stddef.h>

#include "pad_mapping.h"

// Room for the ROM's path and its NUL
#define CONFIG_PATH_SIZE 4096
#define CONFIG_SCALE_MAX 8
// The greatest height to render at, in pixels: 18 times the N64's 240, for
// 8K displays
#define CONFIG_RESOLUTION_MIN 240
#define CONFIG_RESOLUTION_MAX 4320
// The fastest frame rate to draw at
#define CONFIG_FRAME_RATE_MAX 360
// The most frames drawn between two of the game's, as the renderer keeps
#define CONFIG_TWEEN_MAX 8
#define CONFIG_VOLUME_MAX 100
// The window's least and greatest width and height, besides 0
#define CONFIG_WINDOW_SIZE_MIN 160
#define CONFIG_WINDOW_SIZE_MAX 16384
// How far from the origin the window may be placed
#define CONFIG_WINDOW_POSITION_LIMIT 65536
// Room for an online address, name:port, and its NUL
#define CONFIG_ADDRESS_SIZE 256
// Room for the name that a player goes by online, and its NUL
#define CONFIG_NAME_SIZE 17
#define CONFIG_DEFAULT_PORT 27064
#define CONFIG_DEFAULT_INPUT_DELAY 3
#define CONFIG_INPUT_DELAY_MAX 30

typedef enum PresentChoice {
    PRESENT_MAILBOX, // The newest frame at each refresh, or else VSYNC
    PRESENT_VSYNC, // Every frame, each waiting for a refresh
    PRESENT_IMMEDIATE // At once, which may tear, or else MAILBOX
} PresentChoice;

// How many samples a pixel the GPU draws with, smoothing edges; a device
// that lacks them draws with the most that it has
typedef enum AntialiasingChoice {
    ANTIALIASING_OFF, // One sample, as the N64's own pixels
    ANTIALIASING_2X,
    ANTIALIASING_4X,
    ANTIALIASING_8X
} AntialiasingChoice;

// The screen's shape: the N64's 4:3, or wider, with the 3D view reaching
// further to each side
typedef enum AspectChoice {
    ASPECT_4_3,
    ASPECT_16_10,
    ASPECT_16_9,
    ASPECT_21_9,
    ASPECT_AUTO // The display's, from 4:3 to ASPECT_WIDEST
} AspectChoice;

// The widest screen, past which the RSP's clipping would show
#define ASPECT_WIDEST_WIDTH 5
#define ASPECT_WIDEST_HEIGHT 2

// How the ground's grain, the noise over its texture, is drawn
typedef enum GrainChoice {
    GRAIN_ORIGINAL, // As the N64 drew it, which a high resolution shows coarse
    GRAIN_FINE, // At a quarter of its size
    GRAIN_OFF
} GrainChoice;

// How the N64's screen fills the window
typedef enum FitChoice {
    FIT_ASPECT, // As large as fits at its 4:3 shape
    FIT_INTEGER, // At a whole multiple of its 320x240, for even pixels
    FIT_STRETCH // The whole window
} FitChoice;

// The port's Game Boy Color golfers, which the character creator edits
#define CONFIG_GOLFER_COUNT 4
#define CONFIG_GOLFER_NAME_SIZE 11 // Ten letters and the NUL
#define CONFIG_GOLFER_DRIVE_MIN 150
#define CONFIG_GOLFER_DRIVE_MAX 400

typedef struct GolferConfig {
    char name[CONFIG_GOLFER_NAME_SIZE];
    int body; // 0 to 3: Kid, Sherry, Azalea, Joe
    bool isLefty;
    int clubs; // 0 to 13: the stock character whose clubs the golfer's follow
    int drive; // In yards
    int launch; // Degrees added to each club's launch, -5 to 5
    int spin; // -100, a fade, to 100, a draw
    int lie; // -4 to 4: how well the golfer plays from the rough and sand
    int mishit; // -3 to 4: higher, the fewer and smaller mishits
} GolferConfig;

typedef struct Config {
    char romPath[CONFIG_PATH_SIZE]; // Empty to look for the default
    int renderScale; // 0 to fit the display, or 1 to CONFIG_SCALE_MAX
    // The height to render at in pixels, from CONFIG_RESOLUTION_MIN to
    // CONFIG_RESOLUTION_MAX, or 0 to take renderScale's
    int renderHeight;
    bool isFullscreen;
    PresentChoice present;
    AntialiasingChoice antialiasing;
    FitChoice fit;
    // Frames a second to draw, between the game's 30: 0 for the display's
    // refresh rate, or 30 to draw only the game's
    int frameRate;
    AspectChoice aspect;
    GrainChoice groundGrain;
    int windowWidth; // 0 for the default, or within the limits above
    int windowHeight;
    bool hasWindowPosition; // Whether windowX and windowY place it
    int windowX;
    int windowY;
    bool pausesWhenUnfocused;
    int volume; // From 0 to CONFIG_VOLUME_MAX
    // Online: the relay server, empty for the build's own; the address last
    // joined straight; the port to host on straight; and the input delay
    char playerName[CONFIG_NAME_SIZE]; // Empty for none
    char relayAddress[CONFIG_ADDRESS_SIZE];
    char directAddress[CONFIG_ADDRESS_SIZE];
    int directPort;
    bool isInputDelayAuto; // Whether a host chooses it from the round trips
    int inputDelay;
    // For a host: whether the player taking their turn has no input delay
    bool isGolfMode;
    // Enhancements, which change how the game plays
    bool isAlwaysNight;
    bool hasClearSkies;
    bool hasEasyShot;
    bool hasTapIn;
    bool canSkipFlight;
    // Whether Kid, Sherry, Azalea and Joe play, always but for tests
    bool hasGbcGolfers;
    GolferConfig golfers[CONFIG_GOLFER_COUNT];
    PadBindings bindings;
    // Controllers whose sticks have shapes of their own, in place of the
    // bindings'; the unused ones have empty GUIDs
    PadStickProfile sticks[PAD_STICK_PROFILE_MAX];
} Config;

// Told of each line that ParseConfig can't use, from 1, or 0 for the file
// as a whole
typedef void (*ConfigProblemHandler)(void *context, int line, const char *problem);

void SetDefaultConfig(Config *config);

// Puts a golfer back as the port first made them
void SetDefaultGolfer(int slot, GolferConfig *golfer);

// Reads the settings that the text gives into config, which keeps the
// rest. A line that it can't use changes nothing, and goes to the handler,
// which may be NULL; so does a stick whose dead zone the text leaves at or
// past its full throw, whose shape then stays as it was, for the bindings'
// stick and each controller's own. Returns how many
// problems it reported.
int ParseConfig(
    const char *text,
    size_t size,
    Config *config,
    ConfigProblemHandler handler,
    void *context
);

// The text of every setting, which ParseConfig reads back the same, or
// NULL when memory runs out; the caller frees it with SDL_free
char *FormatConfig(const Config *config);

// A controls profile's text, the [controls] section alone, which
// ParseControlsProfile reads back the same, or NULL when memory runs out;
// the caller frees it with SDL_free
char *FormatControlsProfile(const PadBindings *bindings);

// Reads a profile's controls, over the defaults, and how many of its lines
// it couldn't use, counting a stick whose dead zone isn't less than its
// full throw, which keeps the default stick, as ParseConfig does; gives
// false only if the stick that it leaves can't be used
bool ParseControlsProfile(const char *text, size_t size, PadBindings *bindings, int *problems);

#endif
