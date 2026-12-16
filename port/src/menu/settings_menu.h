#ifndef SETTINGS_MENU_H
#define SETTINGS_MENU_H

/*
 * The settings menu, which F1 or a controller's Back and Start open over
 * the game, paused. It draws with Dear ImGui after the game's frame, on
 * the window's own image. Its settings are plain values, apart from the
 * platform's Config, which main.c copies them from and back into.
 */

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The controls' bindings, laid out as the platform's PadBindings: for each
// of the N64's controls, in PadControl's order, its sources, each a
// PadSourceKind and its SDL code, with the unused ones of kind 0 last; and
// the stick's dead zone, full throw and range
#define MENU_CONTROL_COUNT 19
// The N64 controller's own, which come first
#define MENU_N64_CONTROL_COUNT 18
// The controls, as the platform's PadControl numbers them
#define MENU_CONTROL_A 0
#define MENU_CONTROL_B 1
#define MENU_CONTROL_Z 2
#define MENU_CONTROL_START 3
#define MENU_CONTROL_L 4
#define MENU_CONTROL_R 5
#define MENU_CONTROL_C_UP 6
#define MENU_CONTROL_C_DOWN 7
#define MENU_CONTROL_C_LEFT 8
#define MENU_CONTROL_C_RIGHT 9
#define MENU_CONTROL_D_UP 10
#define MENU_CONTROL_D_DOWN 11
#define MENU_CONTROL_D_LEFT 12
#define MENU_CONTROL_D_RIGHT 13
#define MENU_CONTROL_STICK_UP 14
#define MENU_CONTROL_STICK_DOWN 15
#define MENU_CONTROL_STICK_LEFT 16
#define MENU_CONTROL_STICK_RIGHT 17
#define MENU_CONTROL_STICK_SLOW 18
#define MENU_SOURCES_PER_CONTROL 4
#define MENU_SOURCE_NONE 0
#define MENU_SOURCE_KEY 1
#define MENU_SOURCE_BUTTON 2
#define MENU_SOURCE_AXIS_PLUS 3
#define MENU_SOURCE_AXIS_MINUS 4
#define MENU_SOURCE_MOUSE 5 // code: left, middle, right, x1, x2, wheel up, wheel down
#define MENU_AXIS_MAX 32767

typedef struct MenuSource {
    uint16_t kind;
    uint16_t code;
} MenuSource;

typedef struct MenuBindings {
    MenuSource sources[MENU_CONTROL_COUNT][MENU_SOURCES_PER_CONTROL];
    int deadZone;
    int fullThrow;
    int range;
    int slowStickPercent; // The stick's tilt while the slow stick is held
    bool isMouseAiming; // Whether the mouse aims a turn's shot
    int mouseTurn; // Its turn for each pixel, in hundredths of a degree
    int wheelHold; // The game's frames that a wheel's notch holds, aiming
} MenuBindings;

#define MENU_SLOW_STICK_MIN 10
#define MENU_SLOW_STICK_MAX 90
#define MENU_MOUSE_TURN_MIN 1
#define MENU_MOUSE_TURN_MAX 100
#define MENU_WHEEL_HOLD_MIN 1
#define MENU_WHEEL_HOLD_MAX 15

// The N64 stick's full throw, which range goes up to
#define MENU_STICK_RANGE_MAX 80

// A stick's shape, as the bindings' is, and one-to-one, which passes an
// N64 adapter's own values through in place of the rest
typedef struct MenuStickShape {
    int deadZone;
    int fullThrow;
    int range;
    bool isOneToOne;
} MenuStickShape;

// A controller whose stick has its own shape, by its SDL GUID's text; an
// empty GUID marks an unused one
#define MENU_STICK_MAX 8
#define MENU_GUID_SIZE 33

typedef struct MenuStick {
    char controller[MENU_GUID_SIZE];
    char name[64];
    MenuStickShape shape;
    bool readsDirectly; // A raphnet adapter's controller, read straight
} MenuStick;

// The choices, numbered as the platform's Config numbers its own
typedef struct MenuSettings {
    int renderScale; // 0 to fit the display, or a multiple of the N64's lines
    int renderHeight; // Lines to render, or 0 for renderScale's
    int antialiasing; // Off, 2x, 4x, 8x
    int present; // Mailbox, vsync, immediate
    int fit; // Aspect, integer, stretch
    int frameRate; // 0 for the display's refresh rate, or frames a second
    int aspect; // 4:3, 16:10, 16:9, 21:9, the display's
    int groundGrain; // Original, fine, off
    bool isFullscreen;
    bool pausesWhenUnfocused;
    int volume; // From 0 to 100
    // Enhancements, which change how the game plays
    bool isAlwaysNight;
    bool hasClearSkies;
    bool hasEasyShot;
    bool hasTapIn;
    bool canSkipFlight;
    MenuBindings bindings;
    MenuStick sticks[MENU_STICK_MAX];
} MenuSettings;

// Sets ImGui up to draw on the window's images. Returns false if it can't,
// which leaves the game without the menu. Without a window, it draws on
// images of SETTINGS_MENU_OFFSCREEN_FORMAT and takes no input, as for a
// picture of it.
#define SETTINGS_MENU_OFFSCREEN_FORMAT SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
bool InitSettingsMenu(SDL_Window *window, SDL_GPUDevice *device);

// Turns the open menu to its Controls page at its next frame
void ShowSettingsMenuControls(void);

// For a picture of the Controls page: as it is, testing the controls, or
// waiting for A's binding
#define MENU_PICTURE_NORMAL 0
#define MENU_PICTURE_TESTING 1
#define MENU_PICTURE_BINDING 2
#define MENU_PICTURE_KEYBOARD 3
void SetSettingsMenuPictureState(int state);

// The bindings that the Controls page's reset puts back
void SetSettingsMenuDefaultBindings(const MenuBindings *bindings);

// A connected controller, for the Controls page's list
#define MENU_CONTROLLER_MAX 8

typedef struct MenuController {
    uint32_t id; // SDL's joystick instance
    int port; // The port it plays, from 0, or -1 for one without a layout
    bool hasSavedLayout; // Whether the player's setup lays it out
    char name[64];
    char guid[MENU_GUID_SIZE];
    bool isRaphnet; // A raphnet adapter, which can be read straight
    int directState; // A MENU_DIRECT_*
} MenuController;

// How a raphnet adapter set to be read straight fares
#define MENU_DIRECT_OFF 0
#define MENU_DIRECT_READING 1
#define MENU_DIRECT_SILENT 2
#define MENU_DIRECT_UNOPENED 3

// Where a controller's stick is, each axis from -MENU_AXIS_MAX to
// MENU_AXIS_MAX with up positive, and where a shape puts the N64's
typedef struct MenuStickReading {
    int hostX;
    int hostY;
    int stickX;
    int stickY;
} MenuStickReading;

// A controller's setup, as the Controls page shows it
#define MENU_SETUP_IDLE 0
#define MENU_SETUP_WAITING 1
#define MENU_SETUP_DONE 2
#define MENU_SETUP_FAILED 3
#define MENU_SETUP_CANCELLED 4

typedef struct MenuControllerSetup {
    int status; // A MENU_SETUP_*
    int control; // The control being waited for, in the bindings' order
    uint32_t id;
    char name[64];
    char message[160]; // What happened, once it's over
} MenuControllerSetup;

// What the first player's controls play now, by bindings that the page
// gives: a bit for each control pressed, in the bindings' order, with the
// stick's directions pushed past a quarter of its throw, and the stick
typedef struct MenuPadView {
    uint32_t pressedControls;
    int stickX; // The N64's, up to MENU_STICK_RANGE_MAX each way
    int stickY;
} MenuPadView;

// A controls profile's name, at most, with its terminator
#define MENU_PROFILE_NAME_SIZE 41
#define MENU_PROFILE_MAX 64

// What the Controls page asks of the platform for the controllers' setup
typedef struct MenuControllerCalls {
    int (*list)(MenuController *controllers, int max);
    void (*beginSetup)(uint32_t id);
    void (*skipStep)(void);
    void (*cancelSetup)(void);
    void (*describeSetup)(MenuControllerSetup *setup);
    void (*forgetLayout)(uint32_t id);
    // Reads a controller's stick by the shape, id 0 for the first player's
    // gamepad and keyboard; false if it plays no player
    bool (*readStick)(uint32_t id, const MenuStickShape *shape, MenuStickReading *reading);
    // What a controller plays now by the bindings, id 0 for the keyboard
    void (*previewPad)(uint32_t id, const MenuBindings *bindings, MenuPadView *view);
    // The controls profiles: their names, in order, up to max, and the
    // bindings and stick that each holds; false if one can't be done
    int (*listProfiles)(char (*names)[MENU_PROFILE_NAME_SIZE], int max);
    bool (*loadProfile)(const char *name, MenuBindings *bindings);
    bool (*saveProfile)(const char *name, const MenuBindings *bindings);
    bool (*deleteProfile)(const char *name);
} MenuControllerCalls;

// Gives the Controls page its controllers; without it, the page lists none
void SetSettingsMenuControllerCalls(const MenuControllerCalls *calls);
void ShutdownSettingsMenu(void);

// Opens the menu on the settings in effect
void OpenSettingsMenu(const MenuSettings *current);
void CloseSettingsMenu(void);
bool IsSettingsMenuOpen(void);

// Gives the menu an event while it's open
void HandleSettingsMenuEvent(const SDL_Event *event);

// Lays the menus out and draws them over the window's image, while the
// settings menu or the main menu is open
void DrawSettingsMenu(
    SDL_GPUCommandBuffer *commands,
    SDL_GPUTexture *swapchain,
    uint32_t width,
    uint32_t height
);

// What the player asked of the program from the menu, as it closed
typedef enum SettingsMenuRequest {
    SETTINGS_MENU_REQUEST_NONE,
    SETTINGS_MENU_REQUEST_MAIN_MENU, // To quit the game, back to the main menu
    SETTINGS_MENU_REQUEST_QUIT,
} SettingsMenuRequest;

// Shows buttons to quit the game, which the menu has once the game runs
void SetSettingsMenuQuitButtons(bool isShown);

// Online, the game goes on while the menu is open: the menu says so, locks
// the settings that change the game's play, and asks the player to confirm
// leaving, which ends the game for everyone
void SetSettingsMenuOnline(bool isOnline);

// Shows a line of news over the top of the game, whether a menu is open or
// not, until it's set again; NULL or empty shows none
void SetMenuNotice(const char *notice);

// What the player asked for since the last call, once
SettingsMenuRequest TakeSettingsMenuRequest(void);

// Whether the player confirmed, since the last call, that the game should
// unlock everything in its save, once
bool TakeSettingsMenuUnlock(void);

// Whether the save already has everything that unlocking grants, which
// the Cheats page then doesn't offer
void SetSettingsMenuEverythingUnlocked(bool isUnlocked);

// Copies the settings into settings and returns true if the player changed
// any since the last call, or else returns false
bool TakeSettingsMenuChanges(MenuSettings *settings);

#ifdef __cplusplus
}
#endif

#endif
