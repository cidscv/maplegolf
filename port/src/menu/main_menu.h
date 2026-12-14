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
// The UDP port of a relay server, and of a host without one, unless given
#define MAIN_MENU_DEFAULT_PORT 27064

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
    // Left the character creator, whose golfers GetMainMenuGolfers gives
    MAIN_MENU_CHOICE_GOLFERS_DONE,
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
    bool isGolfMode; // The player taking their turn has no input delay
} MainMenuOnline;

// The Game Boy Color golfers that the character creator edits, as the
// settings keep them
#define MAIN_MENU_GOLFER_COUNT 4
#define MAIN_MENU_GOLFER_NAME_SIZE 11 // Ten letters and the NUL
#define MAIN_MENU_GOLFER_DRIVE_MIN 150
#define MAIN_MENU_GOLFER_DRIVE_MAX 400

typedef struct MainMenuGolfer {
    char name[MAIN_MENU_GOLFER_NAME_SIZE];
    int body; // Kid, Sherry, Azalea, Joe
    bool isLefty;
    int clubs; // The stock character whose clubs the golfer's follow
    int drive; // In yards
    int launch; // -5 to 5 degrees
    int spin; // -100, a fade, to 100, a draw
    int lie; // -4 to 4
    int mishit; // -3 to 4
} MainMenuGolfer;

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
    bool isGolfMode; // For a host: whether the session will have golf mode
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

// Fills in the character creator, with the golfers that its reset puts back
void SetMainMenuGolfers(
    const MainMenuGolfer golfers[MAIN_MENU_GOLFER_COUNT],
    const MainMenuGolfer defaults[MAIN_MENU_GOLFER_COUNT]
);
// What the character creator holds now
void GetMainMenuGolfers(MainMenuGolfer golfers[MAIN_MENU_GOLFER_COUNT]);

// Shows the lobby, or updates it
void ShowMainMenuLobby(const MainMenuLobby *lobby);
// Goes from the lobby back to the Multiplayer page, telling why if the
// problem isn't NULL
void LeaveMainMenuLobby(const char *problem);

#ifdef __cplusplus
}
#endif

#endif
