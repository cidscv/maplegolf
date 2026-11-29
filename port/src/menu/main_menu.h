#ifndef MAIN_MENU_H
#define MAIN_MENU_H

/*
 * The main menu, which the program shows before the game starts: to play
 * alone, to play online, to change the settings, or to quit. It draws with
 * Dear ImGui, as the settings menu does, which opens over it.
 */

#include <SDL3/SDL.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum MainMenuChoice {
    MAIN_MENU_CHOICE_NONE, // Nothing chosen yet
    MAIN_MENU_CHOICE_SINGLE_PLAYER,
    MAIN_MENU_CHOICE_MULTIPLAYER,
    MAIN_MENU_CHOICE_SETTINGS,
    MAIN_MENU_CHOICE_QUIT,
} MainMenuChoice;

// Opens the menu, with the version shown at its foot
void OpenMainMenu(const char *version);
void CloseMainMenu(void);
bool IsMainMenuOpen(void);

// Gives the menu an event while it's open and the settings aren't
void HandleMainMenuEvent(const SDL_Event *event);

// What the player chose since the last call, once
MainMenuChoice TakeMainMenuChoice(void);

#ifdef __cplusplus
}
#endif

#endif
