// The main menu, drawn with Dear ImGui. See main_menu.h.

#include "main_menu.h"

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "menu_internal.h"

namespace {

// The window's height in pixels that the sizes below are designed at
constexpr float DESIGN_HEIGHT = 720.0f;
constexpr float TITLE_SIZE = 64.0f;
constexpr float SUBTITLE_SIZE = 22.0f;
constexpr float BUTTON_WIDTH = 320.0f;
constexpr float BUTTON_HEIGHT = 52.0f;
constexpr float BUTTON_TEXT_SIZE = 24.0f;
constexpr float BUTTON_GAP = 12.0f;

// The background's sky, from its top down to the horizon, and the grass
// below it, as 0xAABBGGRR
constexpr ImU32 SKY_TOP = IM_COL32(40, 110, 200, 255);
constexpr ImU32 SKY_HORIZON = IM_COL32(150, 205, 245, 255);
constexpr ImU32 GRASS_NEAR = IM_COL32(40, 120, 45, 255);
constexpr ImU32 GRASS_FAR = IM_COL32(85, 170, 70, 255);
// Where the horizon is, as a share of the window's height
constexpr float HORIZON_SHARE = 0.62f;

// The Multiplayer and lobby pages' panel, in design pixels
constexpr float PANEL_WIDTH = 560.0f;
constexpr float PANEL_TEXT_SIZE = 20.0f;
constexpr float PANEL_BUTTON_HEIGHT = 40.0f;
constexpr float CODE_TEXT_SIZE = 56.0f;
// The share of the window's height that the panel may take, from its top
constexpr float PANEL_TOP_SHARE = 0.30f;
constexpr float PANEL_HEIGHT_SHARE = 0.64f;
// How long the lobby says that the code was copied
constexpr Uint64 COPIED_MS = 2000;
// The input delays that the page offers, in the game's frames
constexpr int INPUT_DELAY_SHOWN_MAX = 10;
constexpr ImVec4 PROBLEM_COLOR(1.0f, 0.55f, 0.45f, 1.0f);
constexpr ImVec4 NOTICE_COLOR(1.0f, 0.85f, 0.45f, 1.0f);

enum class Page {
    Home,
    Multiplayer,
    Lobby,
    Golfers, // The character creator
};

// The character creator's choices, in the settings' orders
const char *const GOLFER_BODIES[] = {"Kid", "Sherry", "Azalea", "Joe"};
const char *const GOLFER_CLUBS[] = {
    "Plum",
    "Charlie",
    "Maple",
    "Baby Mario",
    "Luigi",
    "Peach",
    "Sonny",
    "Wario",
    "Harry",
    "Mario",
    "Yoshi",
    "Donkey Kong",
    "Bowser",
    "Metal Mario",
};
// The character creator's panel starts higher, for its many rows
constexpr float GOLFERS_TOP_SHARE = 0.22f;
constexpr float GOLFERS_HEIGHT_SHARE = 0.74f;

struct MainMenu {
    bool isOpen;
    // The button that the controller's cursor goes to next, shown, so that a
    // controller can choose at once, or nullptr; the mouse hides the
    // cursor, as ImGui does
    const char *focusLabel;
    MainMenuChoice choice;
    char version[64];
    Page page;
    MainMenuOnline online;
    char builtInRelay[MAIN_MENU_ADDRESS_SIZE];
    MainMenuLobby lobby;
    // The Multiplayer page's button last chosen, for the cursor to go back to
    const char *chosenLabel;
    char problem[256]; // Why the last try to play online failed, or empty
    Uint64 copiedAt; // When the lobby's code was copied, or 0
    MainMenuGolfer golfers[MAIN_MENU_GOLFER_COUNT];
    MainMenuGolfer defaultGolfers[MAIN_MENU_GOLFER_COUNT];
};

MainMenu f_MainMenu;

void DrawBackground(ImDrawList *drawList, float width, float height) {
    const float horizon = height * HORIZON_SHARE;

    drawList->AddRectFilledMultiColor(
        ImVec2(0.0f, 0.0f),
        ImVec2(width, horizon),
        SKY_TOP,
        SKY_TOP,
        SKY_HORIZON,
        SKY_HORIZON
    );
    drawList->AddRectFilledMultiColor(
        ImVec2(0.0f, horizon),
        ImVec2(width, height),
        GRASS_FAR,
        GRASS_FAR,
        GRASS_NEAR,
        GRASS_NEAR
    );
}

// Text centred across the window, with a soft shadow, at a size in design
// pixels
void DrawCentredText(
    ImDrawList *drawList,
    float width,
    float y,
    float size,
    ImU32 color,
    const char *text
) {
    ImFont *font = ImGui::GetFont();
    const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    const ImVec2 at((width - extent.x) * 0.5f, y);
    const float shadow = SDL_max(1.0f, size / 24.0f);

    drawList
        ->AddText(font, size, ImVec2(at.x + shadow, at.y + shadow), IM_COL32(0, 0, 0, 110), text);
    drawList->AddText(font, size, at, color, text);
}

// Puts the cursor on the button with a label, if it's due
void FocusIfDue(const char *label, bool isEnabled) {
    if (isEnabled &&
        f_MainMenu.focusLabel != nullptr &&
        SDL_strcmp(f_MainMenu.focusLabel, label) == 0) {
        ImGui::SetKeyboardFocusHere();
        ImGui::SetNavCursorVisible(true);
        f_MainMenu.focusLabel = nullptr;
    }
}

// A button of the home page's column; true when it's chosen
bool MenuButton(const char *label, float scale, bool isEnabled) {
    bool isChosen;

    FocusIfDue(label, isEnabled);
    ImGui::BeginDisabled(!isEnabled);
    // The style's scale, for the window's height, sizes the text
    ImGui::PushFont(nullptr, BUTTON_TEXT_SIZE);
    isChosen = ImGui::Button(label, ImVec2(BUTTON_WIDTH * scale, BUTTON_HEIGHT * scale));
    ImGui::PopFont();
    ImGui::EndDisabled();
    return isChosen;
}

// A button across the panel; true when it's chosen
bool PanelButton(const char *label, float scale, bool isEnabled) {
    bool isChosen;

    FocusIfDue(label, isEnabled);
    ImGui::BeginDisabled(!isEnabled);
    isChosen = ImGui::Button(label, ImVec2(-FLT_MIN, PANEL_BUTTON_HEIGHT * scale));
    ImGui::EndDisabled();
    return isChosen;
}

void GoTo(Page page, const char *focusLabel) {
    f_MainMenu.page = page;
    f_MainMenu.focusLabel = focusLabel;
}

// Chooses to play online from the Multiplayer page
void ChooseOnline(MainMenuChoice choice, const char *label) {
    f_MainMenu.choice = choice;
    f_MainMenu.chosenLabel = label;
    f_MainMenu.problem[0] = '\0';
}

// Whether Escape, or the controller's B, asks to go back, and not to stop
// typing
bool IsBackPressed() {
    return !ImGui::GetIO().WantTextInput &&
        (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false));
}

// A name takes printable ASCII, which every player's font has
int FilterNameCharacter(ImGuiInputTextCallbackData *data) {
    return (data->EventChar >= 0x20 && data->EventChar <= 0x7E) ? 0 : 1;
}

// A room's code takes letters, which it makes capitals
int FilterCodeLetter(ImGuiInputTextCallbackData *data) {
    if (data->EventChar < 128 && SDL_isalpha((int)data->EventChar)) {
        data->EventChar = (ImWchar)SDL_toupper((int)data->EventChar);
        return 0;
    }

    return 1;
}

// Takes a room's code from the clipboard: its letters, as capitals
void PasteCode() {
    char *text = SDL_GetClipboardText();
    size_t length = 0;

    if (text == nullptr) {
        return;
    }

    for (const char *at = text; *at != '\0' && length + 1 < sizeof(f_MainMenu.online.roomCode);
        at++) {
        if ((unsigned char)*at < 128 && SDL_isalpha(*at)) {
            f_MainMenu.online.roomCode[length++] = (char)SDL_toupper(*at);
        }
    }

    f_MainMenu.online.roomCode[length] = '\0';
    SDL_free(text);
}

void LayOutHome(float scale) {
    if (MenuButton("Single player", scale, true)) {
        f_MainMenu.choice = MAIN_MENU_CHOICE_SINGLE_PLAYER;
    }

    if (MenuButton("Multiplayer", scale, true)) {
        const bool hasRelay =
            f_MainMenu.online.relayAddress[0] != '\0' || f_MainMenu.builtInRelay[0] != '\0';

        f_MainMenu.problem[0] = '\0';
        GoTo(Page::Multiplayer, hasRelay ? "Host a game" : "Back");
    }

    if (MenuButton("Character creator", scale, true)) {
        GoTo(Page::Golfers, "Back##golfers");
    }

    if (MenuButton("Settings", scale, true)) {
        f_MainMenu.choice = MAIN_MENU_CHOICE_SETTINGS;
    }

    if (MenuButton("Quit", scale, true)) {
        f_MainMenu.choice = MAIN_MENU_CHOICE_QUIT;
    }
}

void LayOutMultiplayer(float scale) {
    MainMenuOnline &online = f_MainMenu.online;
    const bool hasRelay = online.relayAddress[0] != '\0' || f_MainMenu.builtInRelay[0] != '\0';
    const bool hasCode = SDL_strlen(online.roomCode) == MAIN_MENU_CODE_SIZE - 1;

    ImGui::SeparatorText("Play online");
    ImGui::TextWrapped(
        "Host a game and give the others its room code, or join a game by its code."
    );
    ImGui::Spacing();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Your name");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint(
        "##name",
        "Shown to the other players",
        online.playerName,
        sizeof(online.playerName),
        ImGuiInputTextFlags_CallbackCharFilter,
        FilterNameCharacter
    );
    ImGui::TextUnformatted("Relay server");
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint(
        "##relay",
        (f_MainMenu.builtInRelay[0] != '\0') ? f_MainMenu.builtInRelay : "name, or name:port",
        online.relayAddress,
        sizeof(online.relayAddress)
    );
    ImGui::SetItemTooltip(
        "A relay server's name or address, at UDP port %d unless it ends in :port. A relay that "
        "you run yourself listens on %d too, unless you start it with another.",
        MAIN_MENU_DEFAULT_PORT,
        MAIN_MENU_DEFAULT_PORT
    );
    if (PanelButton("Host a game", scale, hasRelay)) {
        ChooseOnline(MAIN_MENU_CHOICE_HOST_ROOM, "Host a game");
    }

    if (!hasRelay) {
        ImGui::SetItemTooltip("Type a relay server's address, or play without one under Advanced");
    }

    ImGui::Spacing();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Room code");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(
        ImGui::CalcTextSize("WWWWWW").x + (ImGui::GetStyle().FramePadding.x * 2.0f)
    );
    ImGui::InputTextWithHint(
        "##code",
        "BCDFG",
        online.roomCode,
        sizeof(online.roomCode),
        ImGuiInputTextFlags_CallbackCharFilter,
        FilterCodeLetter
    );
    ImGui::SameLine();
    if (ImGui::Button("Paste")) {
        PasteCode();
    }

    if (PanelButton("Join a game", scale, hasRelay && hasCode)) {
        ChooseOnline(MAIN_MENU_CHOICE_JOIN_ROOM, "Join a game");
    }

    ImGui::Spacing();
    if (ImGui::CollapsingHeader("Advanced")) {
        ImGui::Checkbox("Golf mode", &online.isGolfMode);
        ImGui::SetItemTooltip(
            "For a host: the player taking their shot plays with no input delay, for the swing's "
            "timing, and the others, who watch, with more. Their games show the shot a moment "
            "later."
        );
        ImGui::Checkbox("Choose the input delay from the players' pings", &online.isInputDelayAuto);
        ImGui::SetItemTooltip(
            "For a host: the game's frames between a press and what it does, which hides the trip "
            "between the players, chosen as the game starts. More is smoother over long distances."
        );
        ImGui::BeginDisabled(online.isInputDelayAuto);
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
        ImGui::SliderInt("Input delay", &online.inputDelay, 0, INPUT_DELAY_SHOWN_MAX, "%d frames");
        ImGui::EndDisabled();
        ImGui::SeparatorText("Without the relay");
        ImGui::TextWrapped(
            "The host forwards this UDP port on their router to their computer; the others type "
            "the host's public address."
        );
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
        if (ImGui::InputInt("Port", &online.directPort)) {
            online.directPort = SDL_clamp(online.directPort, 1, 65535);
        }

        ImGui::SameLine();
        ImGui::TextDisabled("%d by default", MAIN_MENU_DEFAULT_PORT);

        if (PanelButton("Host on this port", scale, true)) {
            ChooseOnline(MAIN_MENU_CHOICE_HOST_DIRECT, "Host on this port");
        }

        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputTextWithHint(
            "##address",
            "The host's address, or address:port",
            online.directAddress,
            sizeof(online.directAddress)
        );
        ImGui::SetItemTooltip(
            "The host's public address, at the port above unless it ends in :port."
        );
        if (PanelButton("Join at this address", scale, online.directAddress[0] != '\0')) {
            ChooseOnline(MAIN_MENU_CHOICE_JOIN_DIRECT, "Join at this address");
        }
    }

    if (f_MainMenu.problem[0] != '\0') {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, PROBLEM_COLOR);
        ImGui::TextWrapped("%s", f_MainMenu.problem);
        ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    if (PanelButton("Back", scale, true) || IsBackPressed()) {
        GoTo(Page::Home, "Multiplayer");
    }
}

// Who has joined, with the empty places
void LayOutPlayers() {
    const MainMenuLobby &lobby = f_MainMenu.lobby;

    ImGui::SeparatorText("Players");
    if (lobby.playerCount == 0) {
        ImGui::TextDisabled("Waiting to hear from the host");
        return;
    }

    if (!ImGui::BeginTable("players", 2, ImGuiTableFlags_SizingStretchProp)) {
        return;
    }

    for (int i = 0; i < MAIN_MENU_PLAYER_MAX; i++) {
        const char *role = "";

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        if (i >= lobby.playerCount) {
            ImGui::TextDisabled("Player %d  -  open", i + 1);
            continue;
        }

        if (i == 0) {
            role = (lobby.playerIndex == 0) ? "  -  host, you" : "  -  host";
        }
        else if (i == lobby.playerIndex) {
            role = "  -  you";
        }

        if (lobby.names[i][0] != '\0') {
            ImGui::Text("%d. %s%s", i + 1, lobby.names[i], role);
        }
        else {
            ImGui::Text("Player %d%s", i + 1, role);
        }

        ImGui::TableNextColumn();
        if (lobby.roundTrips[i] >= 0) {
            ImGui::TextDisabled("%d ms", lobby.roundTrips[i]);
        }
        else {
            ImGui::TextDisabled("...");
        }
    }

    ImGui::EndTable();
    if (lobby.inputDelay >= 0) {
        ImGui::TextDisabled(
            "Input delay: %d frames%s%s",
            lobby.inputDelay,
            (lobby.isHost && lobby.isInputDelayAuto) ? ", from the pings" : "",
            (lobby.isHost && lobby.isGolfMode) ? "; golf mode, none on your shot" : ""
        );
    }
}

void LayOutLobby(float scale) {
    const MainMenuLobby &lobby = f_MainMenu.lobby;
    const char *leave = lobby.isHost ? "Cancel" : "Leave";

    // Back after a session, why it ended
    if (lobby.notice[0] != '\0') {
        ImGui::PushStyleColor(ImGuiCol_Text, NOTICE_COLOR);
        ImGui::TextWrapped("%s", lobby.notice);
        ImGui::PopStyleColor();
    }

    if (lobby.isReturning) {
        ImGui::SeparatorText("Coming back");
        ImGui::TextWrapped("Coming back to room %s on %s...", lobby.roomCode, lobby.where);
    }
    else if (lobby.isHost && lobby.isRelayed) {
        ImGui::SeparatorText("Hosting");
        if (!lobby.isOpen) {
            ImGui::TextWrapped("Opening a room on %s...", lobby.where);
        }
        else {
            ImGui::TextUnformatted("Give the others this room code:");
            ImGui::PushFont(nullptr, CODE_TEXT_SIZE);
            ImGui::TextUnformatted(lobby.roomCode);
            ImGui::PopFont();
            ImGui::SameLine();
            ImGui::SetCursorPosY(
                ImGui::GetCursorPosY() + ((CODE_TEXT_SIZE - PANEL_TEXT_SIZE) * scale * 0.5f)
            );
            if (ImGui::Button("Copy")) {
                (void)SDL_SetClipboardText(lobby.roomCode);
                f_MainMenu.copiedAt = SDL_GetTicks();
            }

            if (f_MainMenu.copiedAt != 0 && SDL_GetTicks() - f_MainMenu.copiedAt < COPIED_MS) {
                ImGui::SameLine();
                ImGui::TextDisabled("Copied");
            }
        }
    }
    else if (lobby.isHost) {
        ImGui::SeparatorText("Hosting");
        ImGui::TextWrapped(
            "Hosting on UDP port %d. The others join at this computer's public address, with the "
            "port forwarded to it on the router.",
            lobby.port
        );
    }
    else {
        ImGui::SeparatorText("Joining");
        if (lobby.isWaitingForHost) {
            ImGui::TextWrapped("In room %s. Waiting for its host to come back...", lobby.roomCode);
        }
        else if (lobby.isRelayed && !lobby.isOpen) {
            ImGui::TextWrapped("Joining room %s on %s...", lobby.roomCode, lobby.where);
        }
        else if (lobby.isRelayed) {
            ImGui::TextWrapped(
                "In room %s. Waiting for the host to start the game.",
                lobby.roomCode
            );
        }
        else if (!lobby.isOpen) {
            ImGui::TextWrapped("Joining %s...", lobby.where);
        }
        else {
            ImGui::TextWrapped("Joined %s. Waiting for the host to start the game.", lobby.where);
        }
    }

    LayOutPlayers();
    ImGui::Spacing();
    if (lobby.isHost) {
        if (PanelButton("Start the game", scale, lobby.playerCount > 1)) {
            f_MainMenu.choice = MAIN_MENU_CHOICE_START_ONLINE;
        }

        if (lobby.playerCount <= 1) {
            ImGui::SetItemTooltip("Waiting for another player to join");
        }
    }

    if (PanelButton(leave, scale, true) || IsBackPressed()) {
        f_MainMenu.choice = MAIN_MENU_CHOICE_LEAVE_LOBBY;
    }
}

// The explanation of the character creator's row being laid out
const char *f_GolferRowExplanation;

// A tooltip over the last item, wrapped at a readable width
void WrappedTooltip(const char *text) {
    if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 28.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

// Shows the row's explanation over its control too, which a controller's
// cursor shows it for
void GolferTip() {
    if (f_GolferRowExplanation != nullptr) {
        WrappedTooltip(f_GolferRowExplanation);
    }
}

// A row of the character creator: its label, then its control
bool BeginGolferRow(const char *label, const char *explanation) {
    f_GolferRowExplanation = explanation;
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    if (explanation != nullptr) {
        WrappedTooltip(explanation);
    }

    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(-FLT_MIN);
    return true;
}

void LayOutGolfer(MainMenuGolfer *golfer, const MainMenuGolfer *defaults) {
    if (!ImGui::BeginTable("golfer", 2, ImGuiTableFlags_SizingStretchProp)) {
        return;
    }

    ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthStretch, 0.42f);
    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch, 0.58f);
    BeginGolferRow(
        "Name",
        "Up to 10 letters, as on the Game Boy. It shows on the character select."
    );
    ImGui::InputText(
        "##name",
        golfer->name,
        sizeof(golfer->name),
        ImGuiInputTextFlags_CallbackCharFilter,
        FilterNameCharacter
    );
    GolferTip();
    BeginGolferRow(
        "Body",
        "Which of the Game Boy Color's four golfers they look like. It changes only their looks."
    );
    ImGui::Combo("##body", &golfer->body, GOLFER_BODIES, IM_ARRAYSIZE(GOLFER_BODIES));
    GolferTip();
    BeginGolferRow(
        "Left-handed",
        "Swings from the other side, which mirrors every curve: a lefty's draw bends right."
    );
    ImGui::Checkbox("##lefty", &golfer->isLefty);
    GolferTip();
    BeginGolferRow(
        "Clubs like",
        "Which N64 golfer's set of 13 clubs theirs copy: the gaps between clubs and each club's "
        "launch, all stretched or shrunk to the drive below."
    );
    ImGui::Combo("##clubs", &golfer->clubs, GOLFER_CLUBS, IM_ARRAYSIZE(GOLFER_CLUBS));
    GolferTip();
    BeginGolferRow(
        "Drive",
        "How far the driver carries and rolls on a full, straight shot, in yards. Every other club "
        "but the putter scales with it; the wedges by half as much."
    );
    ImGui::SliderInt(
        "##drive",
        &golfer->drive,
        MAIN_MENU_GOLFER_DRIVE_MIN,
        MAIN_MENU_GOLFER_DRIVE_MAX,
        "%d yards"
    );
    GolferTip();
    BeginGolferRow(
        "Launch",
        "Degrees added to every club's launch angle. Each club still goes as far, but higher shots "
        "land steeper and roll less, which holds greens, and catch more of the wind; lower shots "
        "run on further and stay out of it."
    );
    ImGui::SliderInt("##launch", &golfer->launch, -5, 5, "%+d degrees");
    GolferTip();
    BeginGolferRow(
        "Spin",
        "How every shot bends in the air. Above 0 is a draw: for a right-hander, it starts right "
        "and curves left; below 0 is a fade, the other way. The club aims so the ball still lands "
        "on your line. It also sets the Draw / Fade meter on the character select."
    );
    ImGui::SliderInt("##spin", &golfer->spin, -100, 100, "%+d");
    GolferTip();
    BeginGolferRow(
        "Rough and sand",
        "How little a bad lie costs: from the rough, deep rough, bunkers or bare ground, the ball "
        "loses less power and goes less astray the higher this is."
    );
    ImGui::SliderInt("##lie", &golfer->lie, -4, 4, "%+d");
    GolferTip();
    BeginGolferRow(
        "Mishit resistance",
        "How forgiving the swing is. A late or early impact press sends the ball less off line the "
        "higher this is. It also scales the curve from setting the impact point left or right, so "
        "a forgiving golfer shapes shots on purpose less too."
    );
    ImGui::SliderInt("##mishit", &golfer->mishit, -3, 4, "%+d");
    GolferTip();
    ImGui::EndTable();
    if (ImGui::Button("Reset to default")) {
        *golfer = *defaults;
    }
}

// The character creator: the Game Boy Color golfers' names and stats
void LayOutGolfers(float scale) {
    ImGui::SeparatorText("Character creator");
    ImGui::TextWrapped(
        "The Game Boy Color golfers, on the character select's bottom row. Changes take effect "
        "when a game starts; online, everyone plays with the host's."
    );
    if (ImGui::BeginTabBar("golfers")) {
        for (int i = 0; i < MAIN_MENU_GOLFER_COUNT; i++) {
            char label[48];

            SDL_snprintf(label, sizeof(label), "Slot %d", i + 1);
            if (ImGui::BeginTabItem(label)) {
                ImGui::PushID(i);
                LayOutGolfer(&f_MainMenu.golfers[i], &f_MainMenu.defaultGolfers[i]);
                ImGui::PopID();
                ImGui::EndTabItem();
            }
        }

        ImGui::EndTabBar();
    }

    ImGui::Spacing();
    if (PanelButton("Back##golfers", scale, true) || IsBackPressed()) {
        f_MainMenu.choice = MAIN_MENU_CHOICE_GOLFERS_DONE;
        GoTo(Page::Home, "Character creator");
    }
}

// The Multiplayer and lobby pages' panel, below the title
void LayOutPanel(float width, float height, float scale) {
    const bool isGolfers = f_MainMenu.page == Page::Golfers;
    // The character creator scrolls, should its rows not fit
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize | (isGolfers ? 0 : ImGuiWindowFlags_NoScrollbar);
    const float panelWidth = SDL_min(PANEL_WIDTH * scale, width);

    ImGui::SetNextWindowPos(
        ImVec2(width * 0.5f, height * (isGolfers ? GOLFERS_TOP_SHARE : PANEL_TOP_SHARE)),
        ImGuiCond_Always,
        ImVec2(0.5f, 0.0f)
    );
    ImGui::SetNextWindowSizeConstraints(
        ImVec2(panelWidth, 0.0f),
        ImVec2(panelWidth, height * (isGolfers ? GOLFERS_HEIGHT_SHARE : PANEL_HEIGHT_SHARE))
    );
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f * scale);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.04f, 0.07f, 0.13f, 0.90f));
    // Lighter than the home page's, to stand out on the panel
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.30f, 0.52f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.24f, 0.42f, 0.70f, 1.0f));
    if (ImGui::Begin("Online", nullptr, flags)) {
        ImGui::PushFont(nullptr, PANEL_TEXT_SIZE);
        if (f_MainMenu.page == Page::Multiplayer) {
            LayOutMultiplayer(scale);
        }
        else if (isGolfers) {
            LayOutGolfers(scale);
        }
        else {
            LayOutLobby(scale);
        }

        ImGui::PopFont();
    }

    ImGui::End();
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar();
}

void LayOutButtons(float width, float height, float scale) {
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize;

    // The home page's buttons stand apart in a column; the panel's sit closer
    const ImVec2 spacing = (f_MainMenu.page == Page::Home) ? ImVec2(0.0f, BUTTON_GAP * scale) :
                                                             ImVec2(8.0f * scale, 8.0f * scale);

    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, spacing);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f * scale);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.08f, 0.16f, 0.30f, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.36f, 0.62f, 0.95f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.24f, 0.46f, 0.78f, 1.0f));
    if (f_MainMenu.page == Page::Home) {
        ImGui::SetNextWindowPos(
            ImVec2(width * 0.5f, height * 0.40f),
            ImGuiCond_Always,
            ImVec2(0.5f, 0.0f)
        );
        if (ImGui::Begin("Main menu", nullptr, flags)) {
            LayOutHome(scale);
        }

        ImGui::End();
    }
    else {
        LayOutPanel(width, height, scale);
    }

    // A label that wasn't drawn, or was disabled, isn't waited for
    f_MainMenu.focusLabel = nullptr;
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar(2);
}

} // namespace

void LayOutMainMenu(uint32_t width, uint32_t height, bool isCovered) {
    const float w = (float)width;
    const float h = (float)height;
    const float scale = SDL_max(1.0f, h / DESIGN_HEIGHT);
    ImDrawList *drawList = ImGui::GetBackgroundDrawList();

    DrawBackground(drawList, w, h);
    DrawCentredText(
        drawList,
        w,
        h * 0.13f,
        TITLE_SIZE * scale,
        IM_COL32(255, 255, 255, 255),
        "Mario Golf"
    );
    DrawCentredText(
        drawList,
        w,
        h * 0.13f + TITLE_SIZE * scale * 1.1f,
        SUBTITLE_SIZE * scale,
        IM_COL32(255, 245, 200, 255),
        "PC port"
    );
    DrawCentredText(
        drawList,
        w,
        h - SUBTITLE_SIZE * scale * 1.6f,
        SUBTITLE_SIZE * scale * 0.75f,
        IM_COL32(255, 255, 255, 200),
        f_MainMenu.version
    );
    if (!isCovered) {
        LayOutButtons(w, h, scale);
    }
}

void OpenMainMenu(const char *version) {
    if (!AreMenusReady()) {
        return;
    }

    SDL_snprintf(f_MainMenu.version, sizeof(f_MainMenu.version), "%s", version);
    f_MainMenu.choice = MAIN_MENU_CHOICE_NONE;
    f_MainMenu.page = Page::Home;
    f_MainMenu.focusLabel = "Single player";
    f_MainMenu.isOpen = true;
}

void CloseMainMenu(void) {
    f_MainMenu.isOpen = false;
}

bool IsMainMenuOpen(void) {
    return f_MainMenu.isOpen;
}

void HandleMainMenuEvent(const SDL_Event *event) {
    if (f_MainMenu.isOpen) {
        ImGui_ImplSDL3_ProcessEvent(event);
    }
}

MainMenuChoice TakeMainMenuChoice(void) {
    const MainMenuChoice choice = f_MainMenu.choice;

    f_MainMenu.choice = MAIN_MENU_CHOICE_NONE;
    return choice;
}

void SetMainMenuOnline(const MainMenuOnline *online, const char *builtInRelay) {
    f_MainMenu.online = *online;
    SDL_strlcpy(f_MainMenu.builtInRelay, builtInRelay, sizeof(f_MainMenu.builtInRelay));
}

void SetMainMenuGolfers(
    const MainMenuGolfer golfers[MAIN_MENU_GOLFER_COUNT],
    const MainMenuGolfer defaults[MAIN_MENU_GOLFER_COUNT]
) {
    SDL_memcpy(f_MainMenu.golfers, golfers, sizeof(f_MainMenu.golfers));
    SDL_memcpy(f_MainMenu.defaultGolfers, defaults, sizeof(f_MainMenu.defaultGolfers));
}

void GetMainMenuGolfers(MainMenuGolfer golfers[MAIN_MENU_GOLFER_COUNT]) {
    SDL_memcpy(golfers, f_MainMenu.golfers, sizeof(f_MainMenu.golfers));
}

void GetMainMenuOnline(MainMenuOnline *online) {
    *online = f_MainMenu.online;
}

void ShowMainMenuLobby(const MainMenuLobby *lobby) {
    const bool canStart = lobby->isHost && lobby->playerCount > 1;
    const bool couldStart = f_MainMenu.lobby.isHost && f_MainMenu.lobby.playerCount > 1;

    if (f_MainMenu.page != Page::Lobby) {
        f_MainMenu.copiedAt = 0;
        GoTo(Page::Lobby, lobby->isHost ? "Cancel" : "Leave");
    }
    // Once the host can start, the cursor goes to the start
    else if (canStart && !couldStart) {
        f_MainMenu.focusLabel = "Start the game";
    }
    // Coming back, the game may turn out to host
    else if (lobby->isHost != f_MainMenu.lobby.isHost) {
        f_MainMenu.focusLabel = lobby->isHost ? "Cancel" : "Leave";
    }

    f_MainMenu.lobby = *lobby;
}

void LeaveMainMenuLobby(const char *problem) {
    SDL_strlcpy(
        f_MainMenu.problem,
        (problem != nullptr) ? problem : "",
        sizeof(f_MainMenu.problem)
    );
    GoTo(Page::Multiplayer, f_MainMenu.chosenLabel);
    SDL_zero(f_MainMenu.lobby);
}
