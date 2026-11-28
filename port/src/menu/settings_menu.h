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

// The choices, numbered as the platform's Config numbers its own
typedef struct MenuSettings {
    int renderScale; // 0 to fit the display, or a multiple of the N64's lines
    int renderHeight; // Lines to render, or 0 for renderScale's
    int antialiasing; // Off, 2x, 4x, 8x
    int present; // Mailbox, vsync, immediate
    int fit; // Aspect, integer, stretch
    int frameRate; // 0 for the display's refresh rate, or frames a second
    int aspect; // 4:3, 16:10, 16:9, 21:9, the display's
    bool isFullscreen;
    bool pausesWhenUnfocused;
    int volume; // From 0 to 100
} MenuSettings;

// Sets ImGui up to draw on the window's images. Returns false if it can't,
// which leaves the game without the menu.
bool InitSettingsMenu(SDL_Window *window, SDL_GPUDevice *device);
void ShutdownSettingsMenu(void);

// Opens the menu on the settings in effect. Those that the program took
// when it started, and applies only then, are marked where they differ.
void OpenSettingsMenu(const MenuSettings *current, const MenuSettings *started);
void CloseSettingsMenu(void);
bool IsSettingsMenuOpen(void);

// Gives the menu an event while it's open
void HandleSettingsMenuEvent(const SDL_Event *event);

// Lays the menu out and draws it over the window's image, while it's open
void DrawSettingsMenu(
    SDL_GPUCommandBuffer *commands,
    SDL_GPUTexture *swapchain,
    uint32_t width,
    uint32_t height
);

// Copies the settings into settings and returns true if the player changed
// any since the last call, or else returns false
bool TakeSettingsMenuChanges(MenuSettings *settings);

#ifdef __cplusplus
}
#endif

#endif
