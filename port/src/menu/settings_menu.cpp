// The settings menu, drawn with Dear ImGui. See settings_menu.h.

#include "settings_menu.h"

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlgpu3.h"
#include "main_menu.h"
#include "menu_internal.h"
// For SetFocusID, which puts the cursor on a tab
#include "imgui_internal.h"

namespace {

// The window's height in pixels that the menu's sizes are designed at; a
// taller window draws them larger, in proportion
constexpr float DESIGN_HEIGHT = 720.0f;
// The menu's size, as a share of the window's
constexpr float MENU_WIDTH_SHARE = 0.6f;
constexpr float MENU_HEIGHT_SHARE = 0.75f;
// How dark the game behind the menu goes
constexpr float DIMMING_ALPHA = 0.55f;

struct Menu {
    bool isReady;
    bool isOpen;
    bool hasChanges;
    bool hasQuitButtons; // Once the game runs
    // During an online game, which goes on while the menu is open, and
    // which the settings that change the game's play can't change
    bool isOnline;
    bool isFocusDue; // To put the controller's cursor on the first tab
    SettingsMenuRequest request;
    // Online, the quit that waits for the player to confirm it, as it ends
    // the game for everyone; or NONE
    SettingsMenuRequest unconfirmedRequest;
    bool isConfirmFocusDue; // To put the cursor on the confirmation's Stay
    char notice[160]; // Shown over the game, menu or not, or empty
    bool isUnlockAsked; // The Cheats page asks to confirm unlocking
    bool isUnlockConfirmed; // For the program to take
    bool isEverythingUnlocked; // The save has all that unlocking grants
    MenuSettings settings;
    MenuBindings defaultBindings;
    // The control that the next key, button or push binds, or -1
    int capturedControl;
    float scale; // The scale that the style was last sized for
    ImGuiStyle baseStyle;
};

Menu f_Menu;

// A choice in a list, with the value that it stands for
struct Choice {
    const char *name;
    int value;
};

const Choice RESOLUTIONS[] = {
    {"Fit the window", 0},
    {"480p", 480},
    {"720p", 720},
    {"1080p", 1080},
    {"1440p", 1440},
    {"2160p (4K)", 2160},
};

const Choice FRAME_RATES[] = {
    {"The display's refresh rate", 0},
    {"30 (the game's own)", 30},
    {"60", 60},
    {"120", 120},
    {"144", 144},
    {"165", 165},
    {"240", 240},
};

const Choice ASPECTS[] = {
    {"4:3 (the N64's)", 0},
    {"16:10", 1},
    {"16:9", 2},
    {"21:9", 3},
    {"The display's", 4},
};

const Choice ANTIALIASING[] = {
    {"Off", 0},
    {"2x", 1},
    {"4x", 2},
    {"8x", 3},
};

const Choice PRESENTS[] = {
    {"Low latency (mailbox)", 0},
    {"Vsync", 1},
    {"Immediate (may tear)", 2},
};

const Choice GRAINS[] = {
    {"Original", 0},
    {"Fine", 1},
    {"Off", 2},
};

const Choice FITS[] = {
    {"Keep the shape", 0},
    {"Whole multiples, for even pixels", 1},
    {"Stretch to the window", 2},
};

// Lists the choices in a combo box, with the value's name shown, or other
// for a value that isn't among them. Returns true when one is picked.
template <size_t Count>
bool ChooseFrom(const char *label, const Choice (&choices)[Count], int *value, const char *other) {
    const char *shown = other;
    bool isPicked = false;

    for (const Choice &choice : choices) {
        if (choice.value == *value) {
            shown = choice.name;
        }
    }

    if (ImGui::BeginCombo(label, shown)) {
        for (const Choice &choice : choices) {
            const bool isSelected = choice.value == *value;

            if (ImGui::Selectable(choice.name, isSelected)) {
                isPicked = *value != choice.value;
                *value = choice.value;
            }

            if (isSelected) {
                ImGui::SetItemDefaultFocus();
            }
        }

        ImGui::EndCombo();
    }

    return isPicked;
}

// A label in the first column of a settings table, and the second column
// for its control, which fills it
void BeginRow(const char *label) {
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(-FLT_MIN);
}

bool BeginSettingsTable(const char *id) {
    if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp)) {
        return false;
    }

    ImGui::TableSetupColumn("Setting", ImGuiTableColumnFlags_WidthStretch, 0.4f);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.6f);
    return true;
}

void LayOutVideo(MenuSettings *settings) {
    bool isChanged = false;
    int resolution = (settings->renderHeight > 0) ? settings->renderHeight :
        (settings->renderScale == 0)              ? 0 :
                                                    -1;
    char custom[48];

    if (!BeginSettingsTable("video")) {
        return;
    }

    if (resolution < 0) {
        SDL_snprintf(custom, sizeof(custom), "%dx the N64's", settings->renderScale);
    }
    else {
        SDL_snprintf(custom, sizeof(custom), "%dp", settings->renderHeight);
    }

    BeginRow("Resolution");
    if (ChooseFrom("##resolution", RESOLUTIONS, &resolution, custom)) {
        settings->renderHeight = resolution;
        settings->renderScale = 0;
        isChanged = true;
    }

    BeginRow("Aspect ratio");
    isChanged |= ChooseFrom("##aspect", ASPECTS, &settings->aspect, "Other");

    BeginRow("Frame rate");
    char rate[32];
    SDL_snprintf(rate, sizeof(rate), "%d", settings->frameRate);
    isChanged |= ChooseFrom("##frame rate", FRAME_RATES, &settings->frameRate, rate);

    BeginRow("Ground grain");
    isChanged |= ChooseFrom("##grain", GRAINS, &settings->groundGrain, "Other");
    ImGui::SetItemTooltip(
        "The grain over the grass: the N64's, finer for a high resolution, or none"
    );

    BeginRow("Fullscreen");
    isChanged |= ImGui::Checkbox("##fullscreen", &settings->isFullscreen);

    BeginRow("Antialiasing");
    isChanged |= ChooseFrom("##antialiasing", ANTIALIASING, &settings->antialiasing, "Other");

    BeginRow("Presenting");
    isChanged |= ChooseFrom("##present", PRESENTS, &settings->present, "Other");

    BeginRow("Fitting the window");
    isChanged |= ChooseFrom("##fit", FITS, &settings->fit, "Other");

    ImGui::EndTable();
    f_Menu.hasChanges |= isChanged;
}

void LayOutAudio(MenuSettings *settings) {
    if (!BeginSettingsTable("audio")) {
        return;
    }

    BeginRow("Volume");
    f_Menu.hasChanges |= ImGui::SliderInt("##volume", &settings->volume, 0, 100, "%d%%");
    ImGui::EndTable();
}

void LayOutGeneral(MenuSettings *settings) {
    if (!BeginSettingsTable("general")) {
        return;
    }

    BeginRow("Pause when the window loses focus");
    ImGui::BeginDisabled(f_Menu.isOnline);
    f_Menu.hasChanges |= ImGui::Checkbox("##pause", &settings->pausesWhenUnfocused);
    ImGui::EndDisabled();
    if (f_Menu.isOnline) {
        ImGui::SetItemTooltip("An online game never pauses");
    }

    ImGui::EndTable();
}

// A checkbox's row, with its explanation beneath
void EnhancementRow(const char *label, const char *id, bool *value, const char *explanation) {
    BeginRow(label);
    ImGui::BeginDisabled(f_Menu.isOnline);
    f_Menu.hasChanges |= ImGui::Checkbox(id, value);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", explanation);
}

void LayOutEnhancements(MenuSettings *settings) {
    if (f_Menu.isOnline) {
        ImGui::TextWrapped("In an online game, every player plays by the host's enhancements.");
    }

    if (!BeginSettingsTable("enhancements")) {
        return;
    }

    EnhancementRow("Always night", "##night", &settings->isAlwaysNight, "From the next hole");
    EnhancementRow(
        "Clear skies",
        "##skies",
        &settings->hasClearSkies,
        "No wind or rain, from the next hole"
    );
    EnhancementRow(
        "Easy shot",
        "##easy",
        &settings->hasEasyShot,
        "The swing's last press makes itself, perfectly"
    );
    EnhancementRow(
        "Tap-in",
        "##tapin",
        &settings->hasTapIn,
        "With the putter, within 5 feet, one press holes it"
    );
    EnhancementRow(
        "Skip the ball's flight",
        "##skip",
        &settings->canSkipFlight,
        "A, as the ball flies, skips to where it stops"
    );
    ImGui::EndTable();
}

void LayOutCheats() {
    const bool canUnlock =
        f_Menu.hasQuitButtons && !f_Menu.isOnline && !f_Menu.isEverythingUnlocked;

    ImGui::TextWrapped(
        "Unlocks every character and course in your save, Mario's Star too, and the Ring Shot "
        "stars "
        "and birdie badges that go with them. It can't be undone. The Game Boy Color characters "
        "come "
        "later, with the character creator."
    );
    ImGui::Spacing();
    if (!f_Menu.isUnlockAsked) {
        ImGui::BeginDisabled(!canUnlock);
        if (ImGui::Button("Unlock everything...")) {
            f_Menu.isUnlockAsked = true;
        }

        ImGui::EndDisabled();
        if (!canUnlock) {
            ImGui::SetItemTooltip(
                f_Menu.isEverythingUnlocked ? "Everything is already unlocked in this save" :
                    f_Menu.isOnline         ? "Not in an online game" :
                                              "Start the game first"
            );
        }

        return;
    }

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Unlock everything in this save, for good?");
    ImGui::SameLine();
    if (ImGui::Button("Unlock")) {
        f_Menu.isUnlockAsked = false;
        f_Menu.isUnlockConfirmed = true;
        // Done as the game goes on, so taken as done
        f_Menu.isEverythingUnlocked = true;
    }

    ImGui::SameLine();
    if (ImGui::Button("Not now")) {
        f_Menu.isUnlockAsked = false;
    }
}

// The N64's controls, in PadControl's order
const char *const CONTROL_NAMES[MENU_CONTROL_COUNT] = {
    "A",
    "B",
    "Z",
    "Start",
    "L",
    "R",
    "C Up",
    "C Down",
    "C Left",
    "C Right",
    "D-pad Up",
    "D-pad Down",
    "D-pad Left",
    "D-pad Right",
    "Stick Up",
    "Stick Down",
    "Stick Left",
    "Stick Right",
};

// How far an axis has to go for a push to bind it
constexpr int CAPTURE_AXIS_THRESHOLD = MENU_AXIS_MAX / 2;

const char *ButtonName(int button) {
    switch (button) {
        case SDL_GAMEPAD_BUTTON_SOUTH:
            return "Pad A (bottom)";
        case SDL_GAMEPAD_BUTTON_EAST:
            return "Pad B (right)";
        case SDL_GAMEPAD_BUTTON_WEST:
            return "Pad X (left)";
        case SDL_GAMEPAD_BUTTON_NORTH:
            return "Pad Y (top)";
        case SDL_GAMEPAD_BUTTON_BACK:
            return "Pad Back";
        case SDL_GAMEPAD_BUTTON_GUIDE:
            return "Pad Guide";
        case SDL_GAMEPAD_BUTTON_START:
            return "Pad Start";
        case SDL_GAMEPAD_BUTTON_LEFT_STICK:
            return "Left stick press";
        case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
            return "Right stick press";
        case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
            return "Left shoulder";
        case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
            return "Right shoulder";
        case SDL_GAMEPAD_BUTTON_DPAD_UP:
            return "Pad D-pad Up";
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
            return "Pad D-pad Down";
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
            return "Pad D-pad Left";
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
            return "Pad D-pad Right";
        default: {
            const char *name = SDL_GetGamepadStringForButton((SDL_GamepadButton)button);

            return (name != nullptr) ? name : "Pad button";
        }
    }
}

// An axis pushed one way; SDL's sticks go positive rightward and down
const char *AxisName(int axis, bool isPlus) {
    switch (axis) {
        case SDL_GAMEPAD_AXIS_LEFTX:
            return isPlus ? "Left stick Right" : "Left stick Left";
        case SDL_GAMEPAD_AXIS_LEFTY:
            return isPlus ? "Left stick Down" : "Left stick Up";
        case SDL_GAMEPAD_AXIS_RIGHTX:
            return isPlus ? "Right stick Right" : "Right stick Left";
        case SDL_GAMEPAD_AXIS_RIGHTY:
            return isPlus ? "Right stick Down" : "Right stick Up";
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
            return "Left trigger";
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
            return "Right trigger";
        default:
            return "Pad axis";
    }
}

// A source's name, as the player knows it
void NameSource(const MenuSource &source, char *name, size_t size) {
    switch (source.kind) {
        case MENU_SOURCE_KEY: {
            const char *key = SDL_GetScancodeName((SDL_Scancode)source.code);

            SDL_snprintf(name, size, "Key %s", (key[0] != '\0') ? key : "?");
            break;
        }
        case MENU_SOURCE_BUTTON:
            SDL_strlcpy(name, ButtonName(source.code), size);
            break;
        case MENU_SOURCE_AXIS_PLUS:
        case MENU_SOURCE_AXIS_MINUS:
            SDL_strlcpy(name, AxisName(source.code, source.kind == MENU_SOURCE_AXIS_PLUS), size);
            break;
        default:
            name[0] = '\0';
            break;
    }
}

// Binds a source to the control being captured, after its others, or in
// place of its last if it has no room; one that it has already stays as is
void BindCaptured(MenuSource source) {
    MenuSource *sources = f_Menu.settings.bindings.sources[f_Menu.capturedControl];
    int i;

    f_Menu.capturedControl = -1;
    for (i = 0; i < MENU_SOURCES_PER_CONTROL; i++) {
        if (sources[i].kind == source.kind && sources[i].code == source.code) {
            return;
        }

        if (sources[i].kind == MENU_SOURCE_NONE) {
            break;
        }
    }

    sources[SDL_min(i, MENU_SOURCES_PER_CONTROL - 1)] = source;
    f_Menu.hasChanges = true;
}

// Takes an event as the source to bind, while one is being captured.
// Escape cancels. Returns whether it took the event.
bool CaptureSource(const SDL_Event *event) {
    MenuSource source = {MENU_SOURCE_NONE, 0};

    switch (event->type) {
        case SDL_EVENT_KEY_DOWN:
            if (event->key.repeat) {
                return true;
            }

            if (event->key.scancode == SDL_SCANCODE_ESCAPE) {
                f_Menu.capturedControl = -1;
                return true;
            }

            source.kind = MENU_SOURCE_KEY;
            source.code = (uint16_t)event->key.scancode;
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            source.kind = MENU_SOURCE_BUTTON;
            source.code = event->gbutton.button;
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (event->gaxis.value > CAPTURE_AXIS_THRESHOLD) {
                source.kind = MENU_SOURCE_AXIS_PLUS;
            }
            else if (event->gaxis.value < -CAPTURE_AXIS_THRESHOLD) {
                source.kind = MENU_SOURCE_AXIS_MINUS;
            }
            else {
                return true;
            }

            source.code = event->gaxis.axis;
            break;
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_TEXT_INPUT:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
            return true;
        default:
            return false;
    }

    BindCaptured(source);
    return true;
}

void LayOutControls(MenuSettings *settings) {
    MenuBindings *bindings = &settings->bindings;
    int deadZone = (bindings->deadZone * 100 + (MENU_AXIS_MAX / 2)) / MENU_AXIS_MAX;
    int control;

    ImGui::TextWrapped(
        "The keyboard and the first controller play player 1. Add binds the next key, "
        "button or push of a stick or trigger; Escape cancels."
    );
    // At the top, where it's found at once, as a mistake may make the
    // controls hard to use
    if (ImGui::Button("Reset the controls to their defaults")) {
        *bindings = f_Menu.defaultBindings;
        f_Menu.capturedControl = -1;
        f_Menu.hasChanges = true;
    }

    ImGui::Spacing();
    if (ImGui::BeginTable(
            "controls",
            3,
            ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg
        )) {
        ImGui::TableSetupColumn("Control", ImGuiTableColumnFlags_WidthStretch, 0.22f);
        ImGui::TableSetupColumn("Bound to", ImGuiTableColumnFlags_WidthStretch, 0.58f);
        ImGui::TableSetupColumn("Change", ImGuiTableColumnFlags_WidthStretch, 0.2f);
        for (control = 0; control < MENU_CONTROL_COUNT; control++) {
            MenuSource *sources = bindings->sources[control];
            char text[256] = "";
            int i;

            ImGui::PushID(control);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(CONTROL_NAMES[control]);
            ImGui::TableNextColumn();
            if (f_Menu.capturedControl == control) {
                ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "Press a key or button...");
            }
            else {
                for (i = 0; i < MENU_SOURCES_PER_CONTROL && sources[i].kind != MENU_SOURCE_NONE;
                    i++) {
                    char name[64];

                    NameSource(sources[i], name, sizeof(name));
                    if (i != 0) {
                        SDL_strlcat(text, ", ", sizeof(text));
                    }

                    SDL_strlcat(text, name, sizeof(text));
                }

                ImGui::TextWrapped("%s", (text[0] != '\0') ? text : "(none)");
            }

            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Add")) {
                f_Menu.capturedControl = control;
            }

            ImGui::SameLine();
            if (ImGui::SmallButton("Clear")) {
                SDL_zeroa(bindings->sources[control]);
                f_Menu.hasChanges = true;
            }

            ImGui::PopID();
        }

        ImGui::EndTable();
    }

    ImGui::Spacing();
    if (BeginSettingsTable("stick")) {
        BeginRow("Stick dead zone");
        // The dead zone stays short of the stick's full throw
        if (ImGui::SliderInt("##dead zone", &deadZone, 0, 50, "%d%%")) {
            bindings->deadZone = SDL_min((deadZone * MENU_AXIS_MAX) / 100, bindings->fullThrow - 1);
            f_Menu.hasChanges = true;
        }

        ImGui::EndTable();
    }
}

// Sizes the style for the window's height, from the style that it started
// with, when the height changes
void SizeStyle(uint32_t height) {
    const float scale = SDL_max(1.0f, (float)height / DESIGN_HEIGHT);
    ImGuiStyle &style = ImGui::GetStyle();

    if (scale == f_Menu.scale) {
        return;
    }

    style = f_Menu.baseStyle;
    style.ScaleAllSizes(scale);
    style.FontScaleMain = scale;
    f_Menu.scale = scale;
}

// A line of news over the top of the game, which takes no input
void LayOutNotice(uint32_t width, uint32_t height) {
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav;

    ImGui::SetNextWindowPos(
        ImVec2((float)width * 0.5f, (float)height * 0.06f),
        ImGuiCond_Always,
        ImVec2(0.5f, 0.0f)
    );
    ImGui::SetNextWindowBgAlpha(0.8f);
    if (ImGui::Begin("Notice", nullptr, flags)) {
        ImGui::TextUnformatted(f_Menu.notice);
    }

    ImGui::End();
}

// Asks the program to quit, back to the main menu or altogether; online,
// once the player confirms it
void Request(SettingsMenuRequest request) {
    if (f_Menu.isOnline) {
        f_Menu.unconfirmedRequest = request;
        f_Menu.isConfirmFocusDue = true;
        return;
    }

    f_Menu.request = request;
    CloseSettingsMenu();
}

// Online, asks the player to confirm a quit, which ends the game for
// everyone, with the cursor on Stay
void LayOutConfirmation() {
    const bool isLeaving = f_Menu.unconfirmedRequest == SETTINGS_MENU_REQUEST_MAIN_MENU;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(
        isLeaving ? "Leave? The game stops, and the others go back to the lobby." :
                    "Quit? The game stops, and the others go back to the lobby."
    );
    ImGui::SameLine();
    if (ImGui::Button(isLeaving ? "Leave" : "Quit##confirmed")) {
        f_Menu.request = f_Menu.unconfirmedRequest;
        f_Menu.unconfirmedRequest = SETTINGS_MENU_REQUEST_NONE;
        CloseSettingsMenu();
    }

    ImGui::SameLine();
    if (f_Menu.isConfirmFocusDue) {
        ImGui::SetKeyboardFocusHere();
        ImGui::SetNavCursorVisible(true);
        f_Menu.isConfirmFocusDue = false;
    }

    if (ImGui::Button("Stay")) {
        f_Menu.unconfirmedRequest = SETTINGS_MENU_REQUEST_NONE;
    }
}

void LayOutMenu(uint32_t width, uint32_t height) {
    const ImVec2 size((float)width * MENU_WIDTH_SHARE, (float)height * MENU_HEIGHT_SHARE);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize;

    ImGui::GetBackgroundDrawList()->AddRectFilled(
        ImVec2(0.0f, 0.0f),
        ImVec2((float)width, (float)height),
        ImGui::GetColorU32(ImVec4(0.0f, 0.0f, 0.0f, DIMMING_ALPHA))
    );
    ImGui::SetNextWindowPos(
        ImVec2((float)width * 0.5f, (float)height * 0.5f),
        ImGuiCond_Always,
        ImVec2(0.5f, 0.5f)
    );
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    if (f_Menu.isFocusDue) {
        ImGui::SetNextWindowFocus();
    }

    if (ImGui::Begin("Settings", nullptr, flags)) {
        const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;

        if (ImGui::BeginChild("pages", ImVec2(0.0f, -footer))) {
            if (ImGui::BeginTabBar("tabs")) {
                // The menu opens on the first tab, with the cursor on it,
                // shown, so that a controller or the keys choose at once;
                // the mouse hides it, as ImGui does
                const bool isVideoShown = ImGui::BeginTabItem(
                    "Video",
                    nullptr,
                    f_Menu.isFocusDue ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None
                );

                if (f_Menu.isFocusDue) {
                    ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
                    ImGui::SetNavCursorVisible(true);
                    f_Menu.isFocusDue = false;
                }

                if (isVideoShown) {
                    LayOutVideo(&f_Menu.settings);
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("Audio")) {
                    LayOutAudio(&f_Menu.settings);
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("General")) {
                    LayOutGeneral(&f_Menu.settings);
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("Enhancements")) {
                    LayOutEnhancements(&f_Menu.settings);
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("Cheats")) {
                    LayOutCheats();
                    ImGui::EndTabItem();
                }

                if (ImGui::BeginTabItem("Controls")) {
                    LayOutControls(&f_Menu.settings);
                    ImGui::EndTabItem();
                }

                ImGui::EndTabBar();
            }
        }

        ImGui::EndChild();
        ImGui::Separator();
        if (f_Menu.unconfirmedRequest != SETTINGS_MENU_REQUEST_NONE) {
            LayOutConfirmation();
        }
        else if (f_Menu.hasQuitButtons) {
            if (ImGui::Button(f_Menu.isOnline ? "Leave game" : "Quit to main menu")) {
                Request(SETTINGS_MENU_REQUEST_MAIN_MENU);
            }

            ImGui::SameLine();
            if (ImGui::Button("Quit")) {
                Request(SETTINGS_MENU_REQUEST_QUIT);
            }

            if (f_Menu.isOnline) {
                ImGui::SameLine();
                ImGui::TextDisabled("The game goes on while the menu is open");
            }
        }
        else {
            ImGui::TextDisabled("Saved when the menu closes");
        }

        ImGui::SameLine();
        {
            const float button =
                ImGui::CalcTextSize("Close").x + (ImGui::GetStyle().FramePadding.x * 2.0f);

            ImGui::SetCursorPosX(
                ImGui::GetCursorPosX() + SDL_max(0.0f, ImGui::GetContentRegionAvail().x - button)
            );
        }

        if (ImGui::Button("Close")) {
            CloseSettingsMenu();
        }
    }

    ImGui::End();
}

} // namespace

bool AreMenusReady() {
    return f_Menu.isReady;
}

bool InitSettingsMenu(SDL_Window *window, SDL_GPUDevice *device) {
    ImGui_ImplSDLGPU3_InitInfo info;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
    io.Fonts->AddFontDefaultVector();
    ImGui::StyleColorsDark();
    ImGui::GetStyle().WindowRounding = 6.0f;
    ImGui::GetStyle().FrameRounding = 4.0f;
    f_Menu.baseStyle = ImGui::GetStyle();
    f_Menu.scale = 0.0f;

    info.Device = device;
    info.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(device, window);
    info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
    if (!ImGui_ImplSDL3_InitForSDLGPU(window)) {
        ImGui::DestroyContext();
        return false;
    }

    if (!ImGui_ImplSDLGPU3_Init(&info)) {
        ImGui_ImplSDL3_Shutdown();
        ImGui::DestroyContext();
        return false;
    }

    f_Menu.isReady = true;
    return true;
}

void ShutdownSettingsMenu(void) {
    if (!f_Menu.isReady) {
        return;
    }

    ImGui_ImplSDLGPU3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    f_Menu.isReady = false;
    f_Menu.isOpen = false;
}

void SetSettingsMenuDefaultBindings(const MenuBindings *bindings) {
    f_Menu.defaultBindings = *bindings;
}

void OpenSettingsMenu(const MenuSettings *current) {
    if (!f_Menu.isReady) {
        return;
    }

    f_Menu.capturedControl = -1;
    f_Menu.settings = *current;
    f_Menu.hasChanges = false;
    f_Menu.unconfirmedRequest = SETTINGS_MENU_REQUEST_NONE;
    f_Menu.isUnlockAsked = false;
    f_Menu.isFocusDue = true;
    f_Menu.isOpen = true;
}

void CloseSettingsMenu(void) {
    f_Menu.isOpen = false;
}

bool IsSettingsMenuOpen(void) {
    return f_Menu.isOpen;
}

void HandleSettingsMenuEvent(const SDL_Event *event) {
    if (!f_Menu.isOpen) {
        return;
    }

    // While a control waits for its binding, the input is the binding
    if (f_Menu.capturedControl >= 0 && CaptureSource(event)) {
        return;
    }

    // F1 and Escape close it, as do a controller's Back and Start
    if (event->type == SDL_EVENT_KEY_DOWN &&
        !event->key.repeat &&
        (event->key.scancode == SDL_SCANCODE_F1 || event->key.scancode == SDL_SCANCODE_ESCAPE)) {
        CloseSettingsMenu();
        return;
    }

    if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
        (event->gbutton.button == SDL_GAMEPAD_BUTTON_BACK ||
            event->gbutton.button == SDL_GAMEPAD_BUTTON_START)) {
        CloseSettingsMenu();
        return;
    }

    ImGui_ImplSDL3_ProcessEvent(event);
}

void DrawSettingsMenu(
    SDL_GPUCommandBuffer *commands,
    SDL_GPUTexture *swapchain,
    uint32_t width,
    uint32_t height
) {
    SDL_GPUColorTargetInfo target;
    SDL_GPURenderPass *pass;
    ImDrawData *drawData;

    if (!f_Menu.isReady ||
        (!f_Menu.isOpen && !IsMainMenuOpen() && f_Menu.notice[0] == '\0') ||
        commands == nullptr ||
        swapchain == nullptr) {
        return;
    }

    SizeStyle(height);
    ImGui_ImplSDLGPU3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    if (IsMainMenuOpen()) {
        LayOutMainMenu(width, height, f_Menu.isOpen);
    }

    if (f_Menu.isOpen) {
        LayOutMenu(width, height);
    }

    if (f_Menu.notice[0] != '\0') {
        LayOutNotice(width, height);
    }

    ImGui::Render();
    drawData = ImGui::GetDrawData();
    if (drawData->DisplaySize.x <= 0.0f || drawData->DisplaySize.y <= 0.0f) {
        return;
    }

    // The draw data's buffers go up before the pass that draws over the
    // game's frame, which it keeps
    ImGui_ImplSDLGPU3_PrepareDrawData(drawData, commands);
    SDL_zero(target);
    target.texture = swapchain;
    target.load_op = SDL_GPU_LOADOP_LOAD;
    target.store_op = SDL_GPU_STOREOP_STORE;
    pass = SDL_BeginGPURenderPass(commands, &target, 1, nullptr);
    if (pass == nullptr) {
        return;
    }

    ImGui_ImplSDLGPU3_RenderDrawData(drawData, commands, pass);
    SDL_EndGPURenderPass(pass);
}

void SetSettingsMenuQuitButtons(bool isShown) {
    f_Menu.hasQuitButtons = isShown;
}

void SetSettingsMenuEverythingUnlocked(bool isUnlocked) {
    f_Menu.isEverythingUnlocked = isUnlocked;
}

bool TakeSettingsMenuUnlock(void) {
    const bool isConfirmed = f_Menu.isUnlockConfirmed;

    f_Menu.isUnlockConfirmed = false;
    return isConfirmed;
}

void SetMenuNotice(const char *notice) {
    SDL_strlcpy(f_Menu.notice, (notice != nullptr) ? notice : "", sizeof(f_Menu.notice));
}

void SetSettingsMenuOnline(bool isOnline) {
    f_Menu.isOnline = isOnline;
}

SettingsMenuRequest TakeSettingsMenuRequest(void) {
    const SettingsMenuRequest request = f_Menu.request;

    f_Menu.request = SETTINGS_MENU_REQUEST_NONE;
    return request;
}

bool TakeSettingsMenuChanges(MenuSettings *settings) {
    const bool hasChanges = f_Menu.hasChanges;

    *settings = f_Menu.settings;
    f_Menu.hasChanges = false;
    return hasChanges;
}
