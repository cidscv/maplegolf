#ifndef MAIN_MENU_H
#define MAIN_MENU_H

/*
 * The main menu, which the program shows before the game starts: to play
 * alone, to play online, to change the settings, or to quit. It draws with
 * Dear ImGui, as the settings menu does, which opens over it.
 *
 * Multiplayer opens its own page, to host a game or join one, through a
 * relay server by a room's code, or straight by address. While the session
 * gathers, the menu shows its lobby: the room's code and who has joined,
 * which the program keeps up to date.
 */

#include <SDL3/SDL.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Room for an address, name:port, and its NUL
#define MAIN_MENU_ADDRESS_SIZE 256
// Room for a player's name and its NUL
#define MAIN_MENU_NAME_SIZE 17
// Room for a room's code and its NUL
#define MAIN_MENU_CODE_SIZE 6
#define MAIN_MENU_PLAYER_MAX 4

typedef enum MainMenuChoice {
    MAIN_MENU_CHOICE_NONE, // Nothing chosen yet
    MAIN_MENU_CHOICE_SINGLE_PLAYER,
    MAIN_MENU_CHOICE_SETTINGS,
    MAIN_MENU_CHOICE_QUIT,
    // On the Multiplayer page, with what the page holds
    MAIN_MENU_CHOICE_HOST_ROOM, // Through the relay
    MAIN_MENU_CHOICE_JOIN_ROOM, // Through the relay, by the room's code
    MAIN_MENU_CHOICE_HOST_DIRECT, // On a port of this computer
    MAIN_MENU_CHOICE_JOIN_DIRECT, // At the host's address
    // In the lobby
    MAIN_MENU_CHOICE_START_ONLINE, // For a host: start with who's there
    MAIN_MENU_CHOICE_LEAVE_LOBBY,
} MainMenuChoice;

// What the Multiplayer page holds, which the program keeps in its settings
typedef struct MainMenuOnline {
    char playerName[MAIN_MENU_NAME_SIZE]; // Empty for none
    char relayAddress[MAIN_MENU_ADDRESS_SIZE]; // Empty for the build's own
    char roomCode[MAIN_MENU_CODE_SIZE];
    char directAddress[MAIN_MENU_ADDRESS_SIZE];
    int directPort;
    bool isInputDelayAuto; // Chosen from the players' round trips
    int inputDelay;
} MainMenuOnline;

// The lobby, as the program last heard
typedef struct MainMenuLobby {
    bool isHost;
    bool isRelayed;
    // For a host, whether the others can join yet; for a guest, whether
    // it's reached the host
    bool isOpen;
    char roomCode[MAIN_MENU_CODE_SIZE]; // Through a relay, once known
    // The relay server, or the host's address for a guest, or empty
    char where[MAIN_MENU_ADDRESS_SIZE];
    int port; // For a host straight, the port it listens on
    int playerCount; // The host included; 0 while unknown
    int playerIndex; // The local player's place, the host's 0
    // Each player's round trip to the relay or the host, in milliseconds,
    // or -1 while unknown
    int roundTrips[MAIN_MENU_PLAYER_MAX];
    int inputDelay; // That the game would start with, or -1 while unknown
    bool isInputDelayAuto; // For a host: whether it's chosen from the trips
    char names[MAIN_MENU_PLAYER_MAX][MAIN_MENU_NAME_SIZE]; // Each, or empty
    // Coming back to the room after a session, before the relay says as
    // what; and, as a guest, waiting for the room's host to come
    bool isReturning;
    bool isWaitingForHost;
    char notice[512]; // Why the last session ended, or empty
} MainMenuLobby;

// Opens the menu, with the version shown at its foot
void OpenMainMenu(const char *version);
void CloseMainMenu(void);
bool IsMainMenuOpen(void);

// Gives the menu an event while it's open and the settings aren't
void HandleMainMenuEvent(const SDL_Event *event);

// What the player chose since the last call, once
MainMenuChoice TakeMainMenuChoice(void);

// Fills in the Multiplayer page, with the relay server the build has, or
// an empty one, for the relay's field to suggest
void SetMainMenuOnline(const MainMenuOnline *online, const char *builtInRelay);
// What the Multiplayer page holds now
void GetMainMenuOnline(MainMenuOnline *online);

// Shows the lobby, or updates it
void ShowMainMenuLobby(const MainMenuLobby *lobby);
// Goes from the lobby back to the Multiplayer page, telling why if the
// problem isn't NULL
void LeaveMainMenuLobby(const char *problem);

#ifdef __cplusplus
}
#endif

#endif
