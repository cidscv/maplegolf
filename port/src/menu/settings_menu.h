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
#define MENU_CONTROL_COUNT 18
#define MENU_SOURCES_PER_CONTROL 4
#define MENU_SOURCE_NONE 0
#define MENU_SOURCE_KEY 1
#define MENU_SOURCE_BUTTON 2
#define MENU_SOURCE_AXIS_PLUS 3
#define MENU_SOURCE_AXIS_MINUS 4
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
} MenuBindings;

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
} MenuSettings;

// Sets ImGui up to draw on the window's images. Returns false if it can't,
// which leaves the game without the menu.
bool InitSettingsMenu(SDL_Window *window, SDL_GPUDevice *device);

// The bindings that the Controls page's reset puts back
void SetSettingsMenuDefaultBindings(const MenuBindings *bindings);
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
