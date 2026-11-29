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

struct MainMenu {
    bool isOpen;
    bool isFocusDue; // To put the controller's cursor on the first button
    MainMenuChoice choice;
    char version[64];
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
void DrawCentredText(ImDrawList *drawList, float width, float y, float size, ImU32 color, const char *text) {
    ImFont *font = ImGui::GetFont();
    const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    const ImVec2 at((width - extent.x) * 0.5f, y);
    const float shadow = SDL_max(1.0f, size / 24.0f);

    drawList->AddText(font, size, ImVec2(at.x + shadow, at.y + shadow), IM_COL32(0, 0, 0, 110), text);
    drawList->AddText(font, size, at, color, text);
}

// A button of the menu's column; true when it's chosen
bool MenuButton(const char *label, float scale, bool isEnabled) {
    bool isChosen;

    ImGui::BeginDisabled(!isEnabled);
    // The style's scale, for the window's height, sizes the text
    ImGui::PushFont(nullptr, BUTTON_TEXT_SIZE);
    isChosen = ImGui::Button(label, ImVec2(BUTTON_WIDTH * scale, BUTTON_HEIGHT * scale));
    ImGui::PopFont();
    ImGui::EndDisabled();
    return isChosen;
}

void LayOutButtons(float width, float height, float scale) {
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize;

    ImGui::SetNextWindowPos(ImVec2(width * 0.5f, height * 0.40f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, BUTTON_GAP * scale));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 8.0f * scale);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.08f, 0.16f, 0.30f, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.36f, 0.62f, 0.95f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.24f, 0.46f, 0.78f, 1.0f));
    if (ImGui::Begin("Main menu", nullptr, flags)) {
        // The cursor starts on the first button, shown, so that a controller
        // can choose at once; the mouse hides it, as ImGui does
        if (f_MainMenu.isFocusDue) {
            ImGui::SetKeyboardFocusHere();
            ImGui::SetNavCursorVisible(true);
            f_MainMenu.isFocusDue = false;
        }

        if (MenuButton("Single player", scale, true)) {
            f_MainMenu.choice = MAIN_MENU_CHOICE_SINGLE_PLAYER;
        }

        ImGui::SetItemDefaultFocus();
        if (MenuButton("Multiplayer", scale, false)) {
            f_MainMenu.choice = MAIN_MENU_CHOICE_MULTIPLAYER;
        }

        ImGui::SetItemTooltip("Online play's lobby comes next");
        if (MenuButton("Settings", scale, true)) {
            f_MainMenu.choice = MAIN_MENU_CHOICE_SETTINGS;
        }

        if (MenuButton("Quit", scale, true)) {
            f_MainMenu.choice = MAIN_MENU_CHOICE_QUIT;
        }
    }

    ImGui::End();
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
    DrawCentredText(drawList, w, h * 0.13f, TITLE_SIZE * scale, IM_COL32(255, 255, 255, 255), "Mario Golf");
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
    f_MainMenu.isFocusDue = true;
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
