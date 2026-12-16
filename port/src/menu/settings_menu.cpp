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

// Whose input a binding waits for
enum CaptureDevice {
    CAPTURE_ANY,
    CAPTURE_KEYS,
    CAPTURE_PADS
};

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
    // Whether the capture takes the place of the control's binding of the
    // same kind of device, and the source's on other controls, rather than
    // adding to them; and whether it goes on to the next control after
    bool isReplacing;
    bool isBindingAll;
    int heldAxis; // An axis that the capture took, until it's let go, or -1
    // The controls profiles, which the page lists again when due
    char profiles[MENU_PROFILE_MAX][MENU_PROFILE_NAME_SIZE];
    int profileCount;
    bool isProfileListDue;
    int chosenProfile; // In profiles, or -1
    char profileName[MENU_PROFILE_NAME_SIZE]; // Typed to save as
    bool isDeleteAsked;
    char profileNotice[128];
    // The platform's controllers and their setup, if it gave them
    MenuControllerCalls controllerCalls;
    bool hasControllerCalls;
    // A controller whose layout the player forgot, by name, or empty
    char forgottenName[64];
    // The controller whose stick the Controls page shapes, or 0 for every
    // controller's and the keyboard's
    uint32_t stickController;
    bool isStickFull; // A controller's own stick found no room
    uint32_t device; // The Controls page's controller, or 0 for the keyboard
    bool isDeviceDue; // To choose the first controller as the page opens
    CaptureDevice captureDevice;
    bool isTesting; // The controls play the page's picture alone
    double startHeldSince; // Start held while testing, from when, or 0
    bool hasWindow; // Else it draws offscreen, as for a picture of it
    bool isControlsPageDue; // To open on the Controls page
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
    "Slow stick",
};

// The mouse's wheel's turns, in the menu's mouse sources
constexpr uint16_t MOUSE_WHEEL_UP = 5;
constexpr uint16_t MOUSE_WHEEL_DOWN = 6;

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
        case MENU_SOURCE_MOUSE: {
            static const char *const MOUSE_NAMES[] = {
                "Left click",
                "Middle click",
                "Right click",
                "Mouse button 4",
                "Mouse button 5",
                "Wheel up",
                "Wheel down",
            };

            SDL_strlcpy(
                name,
                (source.code < SDL_arraysize(MOUSE_NAMES)) ? MOUSE_NAMES[source.code] : "Mouse",
                size
            );
            break;
        }
        default:
            name[0] = '\0';
            break;
    }
}

// Whether a source is the keyboard's or the mouse's, rather than a pad's
bool IsKeySource(const MenuSource &source) {
    return source.kind == MENU_SOURCE_KEY || source.kind == MENU_SOURCE_MOUSE;
}

// Takes a source off a control, closing up its others after it
void RemoveSource(MenuSource *sources, int index) {
    for (int i = index; i < MENU_SOURCES_PER_CONTROL - 1; i++) {
        sources[i] = sources[i + 1];
    }

    sources[MENU_SOURCES_PER_CONTROL - 1] = {MENU_SOURCE_NONE, 0};
}

// Ends a capture, or one of a run of them through every control
void EndCapture() {
    f_Menu.capturedControl = -1;
    f_Menu.isBindingAll = false;
}

// Binds a source to the control being captured. Replacing, it first takes
// the source off every other control, and the control's sources of the
// same kind of device off it; adding, it goes after the control's others,
// or in place of its last if it has no room, and one that it has already
// stays as is. A run through every control then goes on to the next.
void BindCaptured(MenuSource source) {
    MenuBindings *bindings = &f_Menu.settings.bindings;
    const int control = f_Menu.capturedControl;
    MenuSource *sources = bindings->sources[control];
    int i;

    if (f_Menu.isReplacing) {
        for (int other = 0; other < MENU_CONTROL_COUNT; other++) {
            MenuSource *otherSources = bindings->sources[other];

            for (i = MENU_SOURCES_PER_CONTROL - 1; i >= 0; i--) {
                const bool isSame =
                    otherSources[i].kind == source.kind && otherSources[i].code == source.code;
                const bool isSameDevice = otherSources[i].kind != MENU_SOURCE_NONE &&
                    IsKeySource(otherSources[i]) == IsKeySource(source);

                if ((other != control && isSame) || (other == control && isSameDevice)) {
                    RemoveSource(otherSources, i);
                }
            }
        }
    }

    for (i = 0; i < MENU_SOURCES_PER_CONTROL; i++) {
        if ((sources[i].kind == source.kind && sources[i].code == source.code) ||
            sources[i].kind == MENU_SOURCE_NONE) {
            break;
        }
    }

    sources[SDL_min(i, MENU_SOURCES_PER_CONTROL - 1)] = source;
    f_Menu.hasChanges = true;
    if (f_Menu.isBindingAll && control + 1 < MENU_N64_CONTROL_COUNT) {
        f_Menu.capturedControl = control + 1;
    }
    else {
        EndCapture();
    }
}

// Goes past the control being captured, in a run through every control
void SkipCapturedControl() {
    if (f_Menu.isBindingAll && f_Menu.capturedControl + 1 < MENU_N64_CONTROL_COUNT) {
        f_Menu.capturedControl++;
    }
    else {
        EndCapture();
    }
}

// Starts capturing a control's binding
void StartCapture(int control, bool isReplacing, bool isBindingAll) {
    f_Menu.captureDevice = (f_Menu.device == 0) ? CAPTURE_KEYS : CAPTURE_PADS;
    f_Menu.capturedControl = control;
    f_Menu.isReplacing = isReplacing;
    f_Menu.isBindingAll = isBindingAll;
    f_Menu.heldAxis = -1;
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
                EndCapture();
                return true;
            }

            // A controller's binding takes no key
            if (f_Menu.captureDevice == CAPTURE_PADS) {
                return true;
            }

            source.kind = MENU_SOURCE_KEY;
            source.code = (uint16_t)event->key.scancode;
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            // The keyboard's binding takes no controller's
            if (f_Menu.captureDevice == CAPTURE_KEYS) {
                return true;
            }

            source.kind = MENU_SOURCE_BUTTON;
            source.code = event->gbutton.button;
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
            if (f_Menu.captureDevice == CAPTURE_KEYS) {
                return true;
            }

            // An axis that the last capture took binds nothing more until
            // it's let go, so a stick held a moment doesn't bind twice
            if (event->gaxis.axis == f_Menu.heldAxis) {
                if (SDL_abs(event->gaxis.value) < CAPTURE_AXIS_THRESHOLD / 2) {
                    f_Menu.heldAxis = -1;
                }

                return true;
            }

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
            f_Menu.heldAxis = event->gaxis.axis;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            // A click on the menu's own buttons is the menu's, as to cancel
            if (f_Menu.captureDevice == CAPTURE_PADS ||
                event->button.button < SDL_BUTTON_LEFT ||
                event->button.button > SDL_BUTTON_X2 ||
                (event->button.button == SDL_BUTTON_LEFT && ImGui::IsAnyItemHovered())) {
                return false;
            }

            source.kind = MENU_SOURCE_MOUSE;
            source.code = (uint16_t)(event->button.button - SDL_BUTTON_LEFT);
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            if (f_Menu.captureDevice == CAPTURE_PADS || event->wheel.y == 0.0f) {
                return false;
            }

            source.kind = MENU_SOURCE_MOUSE;
            source.code =
                ((event->wheel.y > 0.0f) == (event->wheel.direction == SDL_MOUSEWHEEL_NORMAL)) ?
                MOUSE_WHEEL_UP :
                MOUSE_WHEEL_DOWN;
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

// The bindings of a control, as the player knows them, or "(none)"
void DescribeControl(const MenuBindings *bindings, int control, char *text, size_t size) {
    const MenuSource *sources = bindings->sources[control];

    text[0] = '\0';
    for (int i = 0; i < MENU_SOURCES_PER_CONTROL && sources[i].kind != MENU_SOURCE_NONE; i++) {
        char name[64];

        NameSource(sources[i], name, sizeof(name));
        if (text[0] != '\0') {
            SDL_strlcat(text, ", ", size);
        }

        SDL_strlcat(text, name, size);
    }

    if (text[0] == '\0') {
        SDL_strlcpy(text, "(none)", size);
    }
}

// The same, of the keyboard's bindings alone, or the controllers'
void DescribeDeviceControl(
    const MenuBindings *bindings,
    int control,
    bool isKeyboard,
    char *text,
    size_t size
) {
    const MenuSource *sources = bindings->sources[control];

    text[0] = '\0';
    for (int i = 0; i < MENU_SOURCES_PER_CONTROL && sources[i].kind != MENU_SOURCE_NONE; i++) {
        char name[64];

        if (IsKeySource(sources[i]) != isKeyboard) {
            continue;
        }

        NameSource(sources[i], name, sizeof(name));
        if (text[0] != '\0') {
            SDL_strlcat(text, ", ", size);
        }

        SDL_strlcat(text, name, size);
    }

    if (text[0] == '\0') {
        SDL_strlcpy(text, "(none)", size);
    }
}

// --- The Controls page ---
//
// One controller at a time, the keyboard or a pad, chosen at the top: its
// picture, which lights up as it plays and takes a click to change a
// binding, and for a pad its stick; then the profiles, and every binding
// in a table. Words are few, with more in tooltips.

int ToPercent(int value) {
    return (value * 100 + (MENU_AXIS_MAX / 2)) / MENU_AXIS_MAX;
}

int FromPercent(int percent) {
    return (percent * MENU_AXIS_MAX) / 100;
}

// A controller's own stick in the settings, by its GUID, or -1
int FindMenuStick(const MenuSettings *settings, const char *guid) {
    for (int i = 0; i < MENU_STICK_MAX; i++) {
        if (settings->sticks[i].controller[0] != '\0' &&
            SDL_strcasecmp(settings->sticks[i].controller, guid) == 0) {
            return i;
        }
    }

    return -1;
}

// A "(?)" after the last item, whose tooltip says more
void Explain(const char *text) {
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

// The controllers connected, and the one that the page shows, or null for
// the keyboard
struct Devices {
    MenuController list[MENU_CONTROLLER_MAX];
    int count;
    const MenuController *chosen;
};

void FindDevices(Devices &devices) {
    devices.count = f_Menu.hasControllerCalls ?
        f_Menu.controllerCalls.list(devices.list, MENU_CONTROLLER_MAX) :
        0;
    devices.chosen = nullptr;
    for (int i = 0; i < devices.count; i++) {
        if (devices.list[i].id == f_Menu.device) {
            devices.chosen = &devices.list[i];
        }
    }

    // A controller that went away gives the page to the keyboard
    if (devices.chosen == nullptr) {
        f_Menu.device = 0;
    }
}

void StopTesting() {
    f_Menu.isTesting = false;
    f_Menu.startHeldSince = 0.0;
}

void ChooseDevice(uint32_t id) {
    if (f_Menu.device != id) {
        f_Menu.device = id;
        EndCapture();
        StopTesting();
    }
}

void DeviceLabel(const MenuController &controller, char *label, size_t size) {
    if (controller.port >= 0) {
        SDL_snprintf(label, size, "%s (player %d)", controller.name, controller.port + 1);
    }
    else {
        SDL_snprintf(label, size, "%s (not set up)", controller.name);
    }
}

// The controller to show, and what's to be done with its layout
void LayOutDevicePicker(Devices &devices) {
    const MenuControllerCalls &calls = f_Menu.controllerCalls;
    char label[96];

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Controller");
    ImGui::SameLine();
    if (devices.chosen != nullptr) {
        DeviceLabel(*devices.chosen, label, sizeof(label));
    }
    else {
        SDL_strlcpy(label, "Keyboard", sizeof(label));
    }

    // Wide enough for its name
    ImGui::SetNextItemWidth(SDL_clamp(
        ImGui::CalcTextSize(label).x + ImGui::GetFrameHeight() * 2.0f,
        ImGui::GetFontSize() * 12.0f,
        ImGui::GetContentRegionAvail().x * 0.6f
    ));

    if (ImGui::BeginCombo("##controller", label)) {
        if (ImGui::Selectable("Keyboard", devices.chosen == nullptr)) {
            ChooseDevice(0);
        }

        for (int i = 0; i < devices.count; i++) {
            DeviceLabel(devices.list[i], label, sizeof(label));
            ImGui::PushID((int)devices.list[i].id);
            if (ImGui::Selectable(label, devices.chosen == &devices.list[i])) {
                ChooseDevice(devices.list[i].id);
            }

            ImGui::PopID();
        }

        ImGui::EndCombo();
    }

    Explain(
        "The keyboard and the first controller play player 1; each other controller "
        "plays the next player. The bindings of the controllers are shared; each "
        "controller's stick settings are its own."
    );
    if (devices.chosen == nullptr) {
        return;
    }

    // Only a controller that the game doesn't know is set up, by pressing
    // each control; one that it knows changes by its bindings alone, which
    // a layout of its own would make name other buttons than its own
    if (devices.chosen->port < 0) {
        ImGui::SameLine();
        if (ImGui::Button("Set up")) {
            EndCapture();
            StopTesting();
            f_Menu.forgottenName[0] = '\0';
            calls.beginSetup(devices.chosen->id);
        }

        ImGui::SetItemTooltip("Press each N64 control on this controller in turn");
    }

    if (devices.chosen->hasSavedLayout) {
        ImGui::SameLine();
        if (ImGui::Button("Forget its layout")) {
            SDL_strlcpy(f_Menu.forgottenName, devices.chosen->name, sizeof(f_Menu.forgottenName));
            calls.forgetLayout(devices.chosen->id);
        }

        ImGui::SetItemTooltip(
            "Its buttons go back to their own names when the game next starts. A layout "
            "of its own renames them, so the bindings may name other buttons than you'd "
            "think."
        );
    }
}

// --- The controller's picture ---

constexpr float PICTURE_ASPECT = 0.74f;
const ImU32 OUTLINE = IM_COL32(235, 235, 240, 255);
const ImU32 BODY = IM_COL32(44, 46, 54, 255);
const ImU32 GREY = IM_COL32(200, 200, 208, 255);
const ImU32 BLUE = IM_COL32(90, 130, 255, 255);
const ImU32 GREEN = IM_COL32(80, 200, 110, 255);
const ImU32 YELLOW = IM_COL32(245, 200, 50, 255);
const ImU32 RED = IM_COL32(240, 80, 80, 255);
const ImU32 PULSE = IM_COL32(255, 200, 60, 255);

// The outline of an N64 controller, clockwise from the top's middle, as
// shares of the picture's width and height: the top with its shoulders,
// then the right, middle and left handles
const ImVec2 OUTLINE_POINTS[] = {
    {0.50f, 0.13f},
    {0.63f, 0.11f},
    {0.76f, 0.07f},
    {0.87f, 0.08f},
    {0.95f, 0.15f},
    {0.985f, 0.28f},
    {0.975f, 0.43f},
    {0.955f, 0.62f},
    {0.93f, 0.83f},
    {0.885f, 0.92f},
    {0.83f, 0.89f},
    {0.80f, 0.74f},
    {0.765f, 0.57f},
    {0.69f, 0.51f},
    {0.625f, 0.57f},
    {0.615f, 0.79f},
    {0.585f, 0.95f},
    {0.50f, 0.99f},
    {0.415f, 0.95f},
    {0.385f, 0.79f},
    {0.375f, 0.57f},
    {0.31f, 0.51f},
    {0.235f, 0.57f},
    {0.20f, 0.74f},
    {0.17f, 0.89f},
    {0.115f, 0.92f},
    {0.07f, 0.83f},
    {0.045f, 0.62f},
    {0.025f, 0.43f},
    {0.015f, 0.28f},
    {0.05f, 0.15f},
    {0.13f, 0.08f},
    {0.24f, 0.07f},
    {0.37f, 0.11f},
};

// A smooth closed curve through the points, as Catmull-Rom splines do
void SmoothOutline(ImDrawList *draw, ImVec2 origin, float width, float height) {
    const int count = (int)(sizeof(OUTLINE_POINTS) / sizeof(OUTLINE_POINTS[0]));
    constexpr int STEPS = 8;

    for (int i = 0; i < count; i++) {
        const ImVec2 &p0 = OUTLINE_POINTS[(i + count - 1) % count];
        const ImVec2 &p1 = OUTLINE_POINTS[i];
        const ImVec2 &p2 = OUTLINE_POINTS[(i + 1) % count];
        const ImVec2 &p3 = OUTLINE_POINTS[(i + 2) % count];

        for (int step = 0; step < STEPS; step++) {
            const float t = (float)step / STEPS;
            const float t2 = t * t;
            const float t3 = t2 * t;
            const float x = 0.5f *
                ((2.0f * p1.x) + (-p0.x + p2.x) * t +
                    (2.0f * p0.x - 5.0f * p1.x + 4.0f * p2.x - p3.x) * t2 +
                    (-p0.x + 3.0f * p1.x - 3.0f * p2.x + p3.x) * t3);
            const float y = 0.5f *
                ((2.0f * p1.y) + (-p0.y + p2.y) * t +
                    (2.0f * p0.y - 5.0f * p1.y + 4.0f * p2.y - p3.y) * t2 +
                    (-p0.y + 3.0f * p1.y - 3.0f * p2.y + p3.y) * t3);

            draw->PathLineTo(ImVec2(origin.x + x * width, origin.y + y * height));
        }
    }
}

// A control's place on the picture: its center, as shares of the picture's
// width and height, and its size, as a share of the width
enum SpotShape {
    SPOT_ROUND,
    SPOT_ARM,
    SPOT_SHOULDER,
    SPOT_Z,
    SPOT_ARROW
};

struct Spot {
    int control;
    float x;
    float y;
    float size;
    SpotShape shape;
    ImU32 color;
    const char *label;
};

// The D-pad's middle, and the half width of its arms, as a share of the
// picture's width
constexpr float D_PAD_X = 0.17f;
constexpr float D_PAD_Y = 0.315f;
constexpr float D_PAD_ARM = 0.02f;

const Spot SPOTS[] = {
    {MENU_CONTROL_L, 0.17f, 0.035f, 0.075f, SPOT_SHOULDER, GREY, "L"},
    {MENU_CONTROL_R, 0.83f, 0.035f, 0.075f, SPOT_SHOULDER, GREY, "R"},
    {MENU_CONTROL_Z, 0.50f, 0.87f, 0.035f, SPOT_Z, GREY, "Z"},
    {MENU_CONTROL_START, 0.50f, 0.30f, 0.022f, SPOT_ROUND, RED, "S"},
    {MENU_CONTROL_B, 0.735f, 0.33f, 0.029f, SPOT_ROUND, GREEN, "B"},
    {MENU_CONTROL_A, 0.785f, 0.445f, 0.034f, SPOT_ROUND, BLUE, "A"},
    {MENU_CONTROL_C_UP, 0.875f, 0.215f, 0.021f, SPOT_ROUND, YELLOW, nullptr},
    {MENU_CONTROL_C_DOWN, 0.875f, 0.395f, 0.021f, SPOT_ROUND, YELLOW, nullptr},
    {MENU_CONTROL_C_LEFT, 0.83f, 0.305f, 0.021f, SPOT_ROUND, YELLOW, nullptr},
    {MENU_CONTROL_C_RIGHT, 0.92f, 0.305f, 0.021f, SPOT_ROUND, YELLOW, nullptr},
    {MENU_CONTROL_D_UP,
        D_PAD_X,
        D_PAD_Y - D_PAD_ARM * 2.0f / PICTURE_ASPECT,
        D_PAD_ARM,
        SPOT_ARM,
        GREY,
        nullptr},
    {MENU_CONTROL_D_DOWN,
        D_PAD_X,
        D_PAD_Y + D_PAD_ARM * 2.0f / PICTURE_ASPECT,
        D_PAD_ARM,
        SPOT_ARM,
        GREY,
        nullptr},
    {MENU_CONTROL_D_LEFT, D_PAD_X - D_PAD_ARM * 2.0f, D_PAD_Y, D_PAD_ARM, SPOT_ARM, GREY, nullptr},
    {MENU_CONTROL_D_RIGHT, D_PAD_X + D_PAD_ARM * 2.0f, D_PAD_Y, D_PAD_ARM, SPOT_ARM, GREY, nullptr},
    {MENU_CONTROL_STICK_UP, 0.50f, 0.455f, 0.014f, SPOT_ARROW, GREY, nullptr},
    {MENU_CONTROL_STICK_DOWN, 0.50f, 0.765f, 0.014f, SPOT_ARROW, GREY, nullptr},
    {MENU_CONTROL_STICK_LEFT, 0.415f, 0.61f, 0.014f, SPOT_ARROW, GREY, nullptr},
    {MENU_CONTROL_STICK_RIGHT, 0.585f, 0.61f, 0.014f, SPOT_ARROW, GREY, nullptr},
};

constexpr float STICK_X = 0.50f;
constexpr float STICK_Y = 0.61f;
constexpr float STICK_GATE = 0.052f;

ImVec2 ArrowDirection(int control) {
    switch (control) {
        case MENU_CONTROL_C_UP:
        case MENU_CONTROL_STICK_UP:
        case MENU_CONTROL_D_UP:
            return ImVec2(0.0f, -1.0f);
        case MENU_CONTROL_C_DOWN:
        case MENU_CONTROL_STICK_DOWN:
        case MENU_CONTROL_D_DOWN:
            return ImVec2(0.0f, 1.0f);
        case MENU_CONTROL_C_LEFT:
        case MENU_CONTROL_STICK_LEFT:
        case MENU_CONTROL_D_LEFT:
            return ImVec2(-1.0f, 0.0f);
        default:
            return ImVec2(1.0f, 0.0f);
    }
}

void DrawTriangle(ImDrawList *draw, ImVec2 center, ImVec2 direction, float size, ImU32 color) {
    const ImVec2 side(-direction.y, direction.x);

    draw->AddTriangleFilled(
        ImVec2(center.x + direction.x * size, center.y + direction.y * size),
        ImVec2(
            center.x - direction.x * size * 0.6f + side.x * size * 0.8f,
            center.y - direction.y * size * 0.6f + side.y * size * 0.8f
        ),
        ImVec2(
            center.x - direction.x * size * 0.6f - side.x * size * 0.8f,
            center.y - direction.y * size * 0.6f - side.y * size * 0.8f
        ),
        color
    );
}

// What a spot shows: lit while pressed, outlined under the pointer, and
// pulsing while it waits for its binding
enum SpotState {
    SPOT_PRESSED = 1,
    SPOT_HOVERED = 2,
    SPOT_WAITING = 4
};

void DrawSpot(ImDrawList *draw, const Spot &spot, ImVec2 center, float width, int state) {
    const float size = spot.size * width;
    const bool isPressed = (state & SPOT_PRESSED) != 0;
    const ImU32 edge = isPressed ? IM_COL32(255, 255, 255, 255) : spot.color;
    const ImU32 fill = isPressed ? spot.color : IM_COL32(0, 0, 0, 0);
    const float thickness = SDL_max(1.5f, width * 0.0035f);
    ImVec2 min(center.x - size, center.y - size);
    ImVec2 max(center.x + size, center.y + size);

    switch (spot.shape) {
        case SPOT_ROUND:
            if (isPressed) {
                draw->AddCircleFilled(center, size, fill, 32);
            }

            draw->AddCircle(center, size, edge, 32, thickness);
            break;
        case SPOT_ARM:
            // The cross's outline is the D-pad's; an arm lights alone
            if (isPressed) {
                draw->AddRectFilled(min, max, fill);
            }
            break;
        case SPOT_Z:
            min = ImVec2(center.x - size, center.y - size * 0.55f);
            max = ImVec2(center.x + size, center.y + size * 0.55f);
            if (isPressed) {
                draw->AddRectFilled(min, max, fill, size * 0.25f);
            }

            draw->AddRect(min, max, edge, size * 0.25f, thickness);
            break;
        case SPOT_SHOULDER:
            // Drawn behind the body, before it
            break;
        case SPOT_ARROW:
            DrawTriangle(draw, center, ArrowDirection(spot.control), size, edge);
            break;
    }

    if (spot.control >= MENU_CONTROL_C_UP && spot.control <= MENU_CONTROL_C_RIGHT) {
        DrawTriangle(
            draw,
            center,
            ArrowDirection(spot.control),
            size * 0.5f,
            isPressed ? IM_COL32(30, 30, 30, 255) : spot.color
        );
    }

    if (spot.label != nullptr) {
        const ImVec2 text = ImGui::CalcTextSize(spot.label);

        draw->AddText(
            ImVec2(center.x - text.x * 0.5f, center.y - text.y * 0.5f),
            isPressed ? IM_COL32(20, 20, 20, 255) : spot.color,
            spot.label
        );
    }

    if (state & (SPOT_HOVERED | SPOT_WAITING)) {
        const float pulse = 0.5f + 0.5f * SDL_sinf((float)ImGui::GetTime() * 6.0f);
        const ImU32 ring = (state & SPOT_WAITING) ?
            IM_COL32(255, 200, 60, (int)(110 + 145 * pulse)) :
            IM_COL32(255, 255, 255, 150);
        const float reach = (spot.shape == SPOT_SHOULDER) ? size * 1.15f : size * 1.55f;

        draw->AddCircle(center, reach, ring, 32, thickness);
    }
}

// The picture: the outline, filled; the stick's gate and where it is; and
// each control, as a button to change it
int LayOutPicture(const MenuPadView &view, bool isUsable, float width) {
    const float height = width * PICTURE_ASPECT;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImDrawList *draw = ImGui::GetWindowDrawList();
    const float thickness = SDL_max(2.0f, width * 0.005f);
    int hovered = -1;

    // The shoulders, behind the body, which hides their lower half
    for (const Spot &spot : SPOTS) {
        if (spot.shape == SPOT_SHOULDER) {
            const float x = origin.x + spot.x * width;
            const float half = spot.size * width;
            const ImVec2 min(x - half, origin.y + spot.y * height - half * 0.45f);
            const ImVec2 max(x + half, origin.y + 0.16f * height);
            const bool isPressed = (view.pressedControls & (1u << spot.control)) != 0;

            draw->AddRectFilled(min, max, isPressed ? spot.color : BODY, half * 0.4f);
            draw->AddRect(min, max, OUTLINE, half * 0.4f, thickness);
        }
    }

    SmoothOutline(draw, origin, width, height);
    draw->PathFillConcave(BODY);
    SmoothOutline(draw, origin, width, height);
    draw->PathStroke(OUTLINE, thickness, ImDrawFlags_Closed);
    // The D-pad's cross
    {
        const float arm = D_PAD_ARM * width;
        const float reach = arm * 3.0f;
        const ImVec2 c(origin.x + D_PAD_X * width, origin.y + D_PAD_Y * height);
        const ImVec2 cross[] = {
            {c.x - arm, c.y - reach},
            {c.x + arm, c.y - reach},
            {c.x + arm, c.y - arm},
            {c.x + reach, c.y - arm},
            {c.x + reach, c.y + arm},
            {c.x + arm, c.y + arm},
            {c.x + arm, c.y + reach},
            {c.x - arm, c.y + reach},
            {c.x - arm, c.y + arm},
            {c.x - reach, c.y + arm},
            {c.x - reach, c.y - arm},
            {c.x - arm, c.y - arm},
        };

        draw->AddPolyline(cross, 12, GREY, thickness * 0.8f, ImDrawFlags_Closed);
    }
    // The stick's octagonal gate, and the stick
    {
        const ImVec2 center(origin.x + STICK_X * width, origin.y + STICK_Y * height);
        const float gate = STICK_GATE * width;
        const float reach = gate * 0.55f / (float)MENU_STICK_RANGE_MAX;

        draw->AddNgon(center, gate, IM_COL32(150, 150, 160, 255), 8, thickness * 0.75f);
        draw->AddCircleFilled(
            ImVec2(center.x + (float)view.stickX * reach, center.y - (float)view.stickY * reach),
            gate * 0.45f,
            IM_COL32(210, 210, 220, 255),
            24
        );
    }

    ImGui::BeginDisabled(!isUsable);
    for (const Spot &spot : SPOTS) {
        const ImVec2 center(origin.x + spot.x * width, origin.y + spot.y * height);
        const float half = SDL_max(spot.size * width * 1.2f, ImGui::GetFontSize() * 0.55f);
        int state = 0;

        ImGui::PushID(spot.control);
        ImGui::SetCursorScreenPos(ImVec2(center.x - half, center.y - half));
        if (ImGui::InvisibleButton("##spot", ImVec2(half * 2.0f, half * 2.0f)) &&
            !f_Menu.isTesting) {
            StartCapture(spot.control, true, false);
        }

        if (isUsable && (ImGui::IsItemHovered() || ImGui::IsItemFocused())) {
            hovered = spot.control;
            state |= SPOT_HOVERED;
        }

        ImGui::PopID();
        state |= (view.pressedControls & (1u << spot.control)) ? SPOT_PRESSED : 0;
        state |= (f_Menu.capturedControl == spot.control) ? SPOT_WAITING : 0;
        DrawSpot(draw, spot, center, width, state);
    }

    ImGui::EndDisabled();
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(ImVec2(width, height));
    return hovered;
}

// --- Beside the picture ---

// A controller's setup, while it waits for each control
void LayOutSetupSteps(const MenuControllerSetup &setup) {
    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "Press %s", CONTROL_NAMES[setup.control]);
    ImGui::TextDisabled("on %s (%d of %d)", setup.name, setup.control + 1, MENU_CONTROL_COUNT);
    if (ImGui::Button("Skip")) {
        f_Menu.controllerCalls.skipStep();
    }

    ImGui::SetItemTooltip("For a control that the controller hasn't got");
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        f_Menu.controllerCalls.cancelSetup();
    }
}

// What the picture's controls are bound to, what's waited for, and what
// can be done
void LayOutPictureSide(
    MenuSettings *settings,
    const Devices &devices,
    const MenuControllerSetup &setup,
    const MenuPadView &view,
    int hovered
) {
    MenuBindings *bindings = &settings->bindings;
    const bool isKeyboard = devices.chosen == nullptr;

    if (setup.status == MENU_SETUP_WAITING) {
        LayOutSetupSteps(setup);
        return;
    }

    if (!isKeyboard && devices.chosen->port < 0) {
        ImGui::TextWrapped("The game doesn't know this controller yet.");
        if (ImGui::Button("Set it up")) {
            f_Menu.controllerCalls.beginSetup(devices.chosen->id);
        }

        return;
    }

    if (setup.status != MENU_SETUP_IDLE && setup.message[0] != '\0') {
        ImGui::TextDisabled("%s", setup.message);
    }

    if (f_Menu.forgottenName[0] != '\0') {
        ImGui::TextDisabled("Its usual layout comes back at the next start.");
    }

    if (f_Menu.isTesting) {
        // Start held a moment, as well as Escape or a click, ends the test
        if (view.pressedControls & (1u << MENU_CONTROL_START)) {
            if (f_Menu.startHeldSince == 0.0) {
                f_Menu.startHeldSince = ImGui::GetTime();
            }
            else if (ImGui::GetTime() - f_Menu.startHeldSince > 1.0) {
                StopTesting();
            }
        }
        else {
            f_Menu.startHeldSince = 0.0;
        }

        ImGui::TextColored(ImVec4(0.45f, 0.9f, 0.55f, 1.0f), "Testing");
        ImGui::TextWrapped("The menu ignores the controller meanwhile.");
        ImGui::TextDisabled("Hold Start, or press Escape, to stop.");
        if (ImGui::Button("Stop testing")) {
            StopTesting();
        }

        return;
    }

    if (f_Menu.capturedControl >= 0) {
        ImGui::TextColored(
            ImVec4(1.0f, 0.8f, 0.3f, 1.0f),
            "Press the %s for %s",
            isKeyboard ? "key, mouse button or wheel" : "button or stick",
            CONTROL_NAMES[f_Menu.capturedControl]
        );
        if (f_Menu.isBindingAll) {
            ImGui::TextDisabled("%d of %d", f_Menu.capturedControl + 1, MENU_N64_CONTROL_COUNT);
            if (ImGui::Button("Skip")) {
                SkipCapturedControl();
            }

            ImGui::SameLine();
        }

        if (ImGui::Button("Cancel")) {
            EndCapture();
        }

        ImGui::SameLine();
        ImGui::TextDisabled("or Escape");
        return;
    }

    if (hovered >= 0) {
        char text[256];

        DescribeDeviceControl(bindings, hovered, isKeyboard, text, sizeof(text));
        ImGui::Text("%s", CONTROL_NAMES[hovered]);
        ImGui::TextWrapped("%s", text);
        ImGui::TextDisabled("Click to change");
    }
    else {
        ImGui::TextDisabled("Click a control to change it");
    }

    ImGui::Spacing();
    if (ImGui::Button("Test")) {
        f_Menu.isTesting = true;
        f_Menu.startHeldSince = 0.0;
    }

    ImGui::SetItemTooltip("Try your controls: they light up here and don't move the menu");
    ImGui::SameLine();
    if (ImGui::Button("Bind all")) {
        StartCapture(0, true, true);
    }

    ImGui::SetItemTooltip("Asks for each control in turn, from A to the stick's right");
    ImGui::SameLine();
    if (ImGui::Button("Defaults")) {
        *bindings = f_Menu.defaultBindings;
        EndCapture();
        f_Menu.hasChanges = true;
    }

    ImGui::SetItemTooltip("Puts every binding, the keyboard's and the controllers', back");
}

// --- The stick ---

// The stick's settings for a pad, from its own, or else every controller's,
// which change into its own when changed
void LayOutStick(MenuSettings *settings, const MenuController &chosen) {
    MenuBindings *bindings = &settings->bindings;
    int slot = FindMenuStick(settings, chosen.guid);
    MenuStickShape shape = (slot >= 0) ?
        settings->sticks[slot].shape :
        MenuStickShape {bindings->deadZone, bindings->fullThrow, bindings->range, false};
    bool readsDirectly = slot >= 0 && settings->sticks[slot].readsDirectly;
    const bool wasDirect = readsDirectly;
    const float viewSize = ImGui::GetFontSize() * 8.0f;
    const float tableWidth = SDL_max(
        ImGui::GetContentRegionAvail().x - viewSize - ImGui::GetStyle().ItemSpacing.x * 4.0f,
        ImGui::GetFontSize() * 16.0f
    );
    int deadZone = ToPercent(shape.deadZone);
    int fullThrow = ToPercent(shape.fullThrow);
    bool isChanged = false;
    MenuStickReading reading = {};
    const bool hasReading = f_Menu.controllerCalls.readStick(chosen.id, &shape, &reading);
    const ImVec2 corner = ImGui::GetCursorScreenPos();

    ImGui::SeparatorText("Stick");
    if (ImGui::BeginTable(
            "stick",
            2,
            ImGuiTableFlags_SizingStretchProp,
            ImVec2(tableWidth, 0.0f)
        )) {
        ImGui::TableSetupColumn("Setting", ImGuiTableColumnFlags_WidthStretch, 0.35f);
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.65f);
        ImGui::BeginDisabled(shape.isOneToOne || readsDirectly);
        BeginRow("Dead zone");
        if (ImGui::SliderInt("##dead zone", &deadZone, 0, 50, "%d%%")) {
            shape.deadZone = SDL_min(FromPercent(deadZone), shape.fullThrow - 1);
            isChanged = true;
        }

        ImGui::SetItemTooltip("How far the stick goes before it moves at all");
        BeginRow("Sensitivity");
        if (ImGui::SliderInt("##full throw", &fullThrow, 50, 100, "Full at %d%%")) {
            shape.fullThrow = SDL_clamp(FromPercent(fullThrow), shape.deadZone + 1, MENU_AXIS_MAX);
            isChanged = true;
        }

        ImGui::SetItemTooltip(
            "How far you push for a full tilt: less is more sensitive, for a stick that "
            "doesn't reach its edge"
        );
        BeginRow("Range");
        if (ImGui::SliderInt("##range", &shape.range, 1, MENU_STICK_RANGE_MAX, "%d")) {
            isChanged = true;
        }

        ImGui::SetItemTooltip("The game's stick at full tilt; a real N64 stick reaches about 80");
        ImGui::EndDisabled();
        ImGui::BeginDisabled(readsDirectly);
        BeginRow("1:1");
        isChanged = ImGui::Checkbox("##one to one", &shape.isOneToOne) || isChanged;
        ImGui::SetItemTooltip(
            "For an adapter of a real N64 controller, such as raphnet's: its stick's own "
            "values, without a dead zone or any shaping"
        );
        ImGui::EndDisabled();
        if (chosen.isRaphnet) {
            BeginRow("Read directly");
            isChanged = ImGui::Checkbox("##raphnetraw", &readsDirectly) || isChanged;
            ImGui::SetItemTooltip(
                "raphnetraw: the game reads the N64 controller through the adapter itself, "
                "exactly as a real N64 would, past the bindings, and finds a Transfer Pak"
            );
            if (wasDirect) {
                ImGui::SameLine();
                switch (chosen.directState) {
                    case MENU_DIRECT_READING:
                        ImGui::TextColored(ImVec4(0.45f, 0.9f, 0.55f, 1.0f), "reading");
                        break;
                    case MENU_DIRECT_SILENT:
                        ImGui::TextDisabled("no answer");
                        ImGui::SetItemTooltip("Is an N64 controller plugged into the adapter?");
                        break;
                    default:
                        ImGui::TextDisabled("not yet");
                        ImGui::SetItemTooltip(
                            "The game tries again every few seconds; mariogolf64.log says why. "
                            "On Linux it needs a udev rule (see the README)."
                        );
                        break;
                }
            }
        }

        ImGui::EndTable();
    }

    // A change gives the controller its own stick, starting from every
    // controller's
    if (isChanged) {
        if (slot < 0) {
            for (slot = 0; slot < MENU_STICK_MAX && settings->sticks[slot].controller[0] != '\0';
                slot++) {
            }
        }

        if (slot < MENU_STICK_MAX) {
            MenuStick *stick = &settings->sticks[slot];

            SDL_strlcpy(stick->controller, chosen.guid, sizeof(stick->controller));
            SDL_strlcpy(stick->name, chosen.name, sizeof(stick->name));
            stick->shape = shape;
            stick->readsDirectly = readsDirectly;
            f_Menu.hasChanges = true;
        }
    }

    // The game's stick: a dot within the circle of its range, past the
    // ring of the dead zone
    if (hasReading) {
        ImDrawList *draw = ImGui::GetWindowDrawList();
        const ImVec2 center(
            corner.x + tableWidth + ImGui::GetStyle().ItemSpacing.x * 2.0f + viewSize * 0.5f,
            corner.y + ImGui::GetFrameHeightWithSpacing() + viewSize * 0.5f
        );
        const float radius = viewSize * 0.45f;
        const float dotX = SDL_clamp((float)reading.stickX / MENU_STICK_RANGE_MAX, -1.1f, 1.1f);
        const float dotY = SDL_clamp((float)reading.stickY / MENU_STICK_RANGE_MAX, -1.1f, 1.1f);

        draw->AddCircleFilled(center, radius, BODY, 48);
        draw->AddCircle(center, radius, OUTLINE, 48, 2.0f);
        draw->AddLine(
            ImVec2(center.x - radius, center.y),
            ImVec2(center.x + radius, center.y),
            IM_COL32(90, 90, 100, 255)
        );
        draw->AddLine(
            ImVec2(center.x, center.y - radius),
            ImVec2(center.x, center.y + radius),
            IM_COL32(90, 90, 100, 255)
        );
        if (!shape.isOneToOne && !readsDirectly && shape.deadZone > 0) {
            draw->AddCircle(
                center,
                radius * (float)shape.deadZone / (float)MENU_AXIS_MAX,
                IM_COL32(220, 110, 110, 200),
                32,
                1.5f
            );
        }

        draw->AddCircleFilled(
            ImVec2(center.x + dotX * radius, center.y - dotY * radius),
            radius * 0.09f,
            IM_COL32(110, 230, 140, 255),
            16
        );
        ImGui::SetCursorScreenPos(ImVec2(center.x - radius, center.y - radius));
        ImGui::InvisibleButton("##stick view", ImVec2(radius * 2.0f, radius * 2.0f));
        ImGui::SetItemTooltip(
            "The game's stick: %d, %d\nThe red ring is the dead zone",
            reading.stickX,
            reading.stickY
        );
        ImGui::SetCursorScreenPos(corner);
        ImGui::Dummy(ImVec2(
            tableWidth + viewSize,
            SDL_max(
                ImGui::GetFrameHeightWithSpacing() * 6.0f,
                viewSize + ImGui::GetFrameHeightWithSpacing()
            )
        ));
    }

    if (slot == MENU_STICK_MAX) {
        ImGui::TextDisabled("Eight controllers have their own stick settings already.");
    }
}

// --- The keyboard and the mouse ---

// The slow stick, which the keyboard's stick wants most, and the mouse's
// aiming
void LayOutKeyboardAndMouse(MenuSettings *settings) {
    MenuBindings *bindings = &settings->bindings;
    char text[256];
    float speed = (float)bindings->mouseTurn / 100.0f;

    ImGui::SeparatorText("Keyboard and mouse");
    if (!BeginSettingsTable("keyboard and mouse")) {
        return;
    }

    BeginRow("Slow stick");
    DescribeDeviceControl(bindings, MENU_CONTROL_STICK_SLOW, true, text, sizeof(text));
    if (f_Menu.capturedControl == MENU_CONTROL_STICK_SLOW) {
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "Press a key...");
    }
    else if (ImGui::Button(text)) {
        StartCapture(MENU_CONTROL_STICK_SLOW, true, false);
    }

    ImGui::SetItemTooltip(
        "Held, the stick tilts only part of the way, for slower aiming and camera "
        "moves from the keys. Click to change its key."
    );
    BeginRow("Slow tilt");
    if (ImGui::SliderInt(
            "##slow tilt",
            &bindings->slowStickPercent,
            MENU_SLOW_STICK_MIN,
            MENU_SLOW_STICK_MAX,
            "%d%%"
        )) {
        f_Menu.hasChanges = true;
    }

    ImGui::SetItemTooltip("How far the stick tilts while the slow stick is held");
    BeginRow("Aim with the mouse");
    if (ImGui::Checkbox("##mouse aim", &bindings->isMouseAiming)) {
        f_Menu.hasChanges = true;
    }

    ImGui::SetItemTooltip(
        "While you aim a shot, the mouse turns the aim as it goes left and right, "
        "hidden until the aim is done"
    );
    ImGui::BeginDisabled(!bindings->isMouseAiming);
    BeginRow("Aim speed");
    if (ImGui::SliderFloat(
            "##aim speed",
            &speed,
            (float)MENU_MOUSE_TURN_MIN / 100.0f,
            (float)MENU_MOUSE_TURN_MAX / 100.0f,
            "%.2f\xc2\xb0 a pixel"
        )) {
        bindings->mouseTurn =
            SDL_clamp((int)SDL_lroundf(speed * 100.0f), MENU_MOUSE_TURN_MIN, MENU_MOUSE_TURN_MAX);
        f_Menu.hasChanges = true;
    }

    ImGui::SetItemTooltip("How far the aim turns for each pixel that the mouse goes");
    ImGui::EndDisabled();
    BeginRow("Wheel zoom");
    if (ImGui::SliderInt(
            "##wheel zoom",
            &bindings->wheelHold,
            MENU_WHEEL_HOLD_MIN,
            MENU_WHEEL_HOLD_MAX,
            "%d frames a notch"
        )) {
        f_Menu.hasChanges = true;
    }

    ImGui::SetItemTooltip(
        "While you aim, the wheel moves the camera up over the shot's landing and back, "
        "as C Up and C Right, or C Down and C Left, do together: how long each notch "
        "holds them, so how far it goes"
    );
    ImGui::EndTable();
}

// --- Profiles ---

void ListProfiles() {
    f_Menu.profileCount = f_Menu.controllerCalls.listProfiles(f_Menu.profiles, MENU_PROFILE_MAX);
    f_Menu.chosenProfile = -1;
    for (int i = 0; i < f_Menu.profileCount; i++) {
        if (SDL_strcasecmp(f_Menu.profiles[i], f_Menu.profileName) == 0) {
            f_Menu.chosenProfile = i;
        }
    }

    f_Menu.isProfileListDue = false;
}

bool IsProfileNameValid(const char *name) {
    if (name[0] == '\0' || name[0] == ' ') {
        return false;
    }

    for (const char *c = name; *c != '\0'; c++) {
        if (!SDL_isalnum((unsigned char)*c) &&
            *c != ' ' &&
            *c != '-' &&
            *c != '_' &&
            *c != '(' &&
            *c != ')') {
            return false;
        }
    }

    return true;
}

// One row: a saved profile to load or delete, and a name to save as
void LayOutProfiles(MenuSettings *settings) {
    const MenuControllerCalls &calls = f_Menu.controllerCalls;
    const char *chosen;

    if (f_Menu.isProfileListDue) {
        ListProfiles();
    }

    chosen = (f_Menu.chosenProfile >= 0) ? f_Menu.profiles[f_Menu.chosenProfile] : nullptr;
    ImGui::SeparatorText("Profiles");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12.0f);
    if (ImGui::BeginCombo(
            "##profile",
            (chosen != nullptr) ? chosen : ((f_Menu.profileCount == 0) ? "None saved" : "Choose")
        )) {
        for (int i = 0; i < f_Menu.profileCount; i++) {
            if (ImGui::Selectable(f_Menu.profiles[i], i == f_Menu.chosenProfile)) {
                f_Menu.chosenProfile = i;
                f_Menu.isDeleteAsked = false;
                SDL_strlcpy(f_Menu.profileName, f_Menu.profiles[i], sizeof(f_Menu.profileName));
            }
        }

        ImGui::EndCombo();
    }

    ImGui::BeginDisabled(chosen == nullptr);
    ImGui::SameLine();
    if (ImGui::Button("Load")) {
        const bool isLoaded = calls.loadProfile(chosen, &settings->bindings);

        if (isLoaded) {
            EndCapture();
            f_Menu.hasChanges = true;
        }

        SDL_snprintf(
            f_Menu.profileNotice,
            sizeof(f_Menu.profileNotice),
            isLoaded ? "Loaded %s" : "Couldn't load %s",
            chosen
        );
    }

    ImGui::SetItemTooltip("Its bindings, and its stick settings for every controller");
    ImGui::SameLine();
    if (ImGui::Button(f_Menu.isDeleteAsked ? "Really delete?" : "Delete")) {
        if (!f_Menu.isDeleteAsked) {
            f_Menu.isDeleteAsked = true;
        }
        else {
            SDL_snprintf(
                f_Menu.profileNotice,
                sizeof(f_Menu.profileNotice),
                calls.deleteProfile(chosen) ? "Deleted %s" : "Couldn't delete %s",
                chosen
            );
            f_Menu.isDeleteAsked = false;
            f_Menu.profileName[0] = '\0';
            f_Menu.isProfileListDue = true;
        }
    }

    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, ImGui::GetFontSize() * 2.0f);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
    ImGui::InputTextWithHint(
        "##profile name",
        "Name",
        f_Menu.profileName,
        sizeof(f_Menu.profileName)
    );
    ImGui::SameLine();
    ImGui::BeginDisabled(!IsProfileNameValid(f_Menu.profileName));
    if (ImGui::Button("Save")) {
        SDL_snprintf(
            f_Menu.profileNotice,
            sizeof(f_Menu.profileNotice),
            calls.saveProfile(f_Menu.profileName, &settings->bindings) ? "Saved %s" :
                                                                         "Couldn't save %s",
            f_Menu.profileName
        );
        f_Menu.isProfileListDue = true;
    }

    ImGui::EndDisabled();
    ImGui::SetItemTooltip("Saves these bindings and stick settings under the name");
    if (f_Menu.profileNotice[0] != '\0') {
        ImGui::SameLine();
        ImGui::TextDisabled("%s", f_Menu.profileNotice);
    }
}

// --- Every binding ---

void LayOutBindingTable(MenuBindings *bindings) {
    if (!ImGui::CollapsingHeader("All bindings")) {
        return;
    }

    if (!ImGui::BeginTable(
            "controls",
            3,
            ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg
        )) {
        return;
    }

    ImGui::TableSetupColumn("Control", ImGuiTableColumnFlags_WidthStretch, 0.2f);
    ImGui::TableSetupColumn("Bound to", ImGuiTableColumnFlags_WidthStretch, 0.6f);
    ImGui::TableSetupColumn("Change", ImGuiTableColumnFlags_WidthStretch, 0.2f);
    for (int control = 0; control < MENU_CONTROL_COUNT; control++) {
        char text[256];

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
            DescribeControl(bindings, control, text, sizeof(text));
            ImGui::TextWrapped("%s", text);
        }

        ImGui::TableNextColumn();
        if (ImGui::SmallButton("Add")) {
            StartCapture(control, false, false);
            f_Menu.captureDevice = CAPTURE_ANY;
        }

        ImGui::SetItemTooltip("One more binding, from any keyboard or controller, up to four");
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear")) {
            SDL_zeroa(bindings->sources[control]);
            f_Menu.hasChanges = true;
        }

        ImGui::PopID();
    }

    ImGui::EndTable();
}

void LayOutControls(MenuSettings *settings) {
    Devices devices;
    MenuControllerSetup setup = {};
    MenuPadView view = {};
    int hovered;

    if (!f_Menu.hasControllerCalls) {
        return;
    }

    f_Menu.controllerCalls.describeSetup(&setup);
    FindDevices(devices);
    // The page opens on the first player's controller, if there's one
    if (f_Menu.isDeviceDue) {
        f_Menu.isDeviceDue = false;
        for (int i = 0; i < devices.count; i++) {
            if (devices.list[i].port == 0) {
                f_Menu.device = devices.list[i].id;
                devices.chosen = &devices.list[i];
            }
        }
    }

    LayOutDevicePicker(devices);
    ImGui::Spacing();
    f_Menu.controllerCalls.previewPad(f_Menu.device, &settings->bindings, &view);
    {
        const bool isUsable = setup.status != MENU_SETUP_WAITING &&
            (devices.chosen == nullptr || devices.chosen->port >= 0);
        const float width =
            SDL_min(ImGui::GetContentRegionAvail().x * 0.58f, ImGui::GetFontSize() * 26.0f);

        hovered = LayOutPicture(view, isUsable, width);
        ImGui::SameLine(0.0f, ImGui::GetFontSize() * 1.5f);
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(0.0f);
        LayOutPictureSide(settings, devices, setup, view, hovered);
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();
    }

    if (devices.chosen != nullptr && devices.chosen->port >= 0) {
        LayOutStick(settings, *devices.chosen);
    }
    else if (devices.chosen == nullptr) {
        LayOutKeyboardAndMouse(settings);
    }

    LayOutProfiles(settings);
    ImGui::Spacing();
    LayOutBindingTable(&settings->bindings);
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

                if (ImGui::BeginTabItem(
                        "Controls",
                        nullptr,
                        f_Menu.isControlsPageDue ? ImGuiTabItemFlags_SetSelected :
                                                   ImGuiTabItemFlags_None
                    )) {
                    f_Menu.isControlsPageDue = false;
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
    ImGui_ImplSDLGPU3_InitInfo info = {};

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
    // Nothing waits for a binding until the Controls page asks
    f_Menu.capturedControl = -1;
    f_Menu.heldAxis = -1;

    info.Device = device;
    info.ColorTargetFormat = (window != nullptr) ?
        SDL_GetGPUSwapchainTextureFormat(device, window) :
        SETTINGS_MENU_OFFSCREEN_FORMAT;
    info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
    f_Menu.hasWindow = window != nullptr;
    if (f_Menu.hasWindow && !ImGui_ImplSDL3_InitForSDLGPU(window)) {
        ImGui::DestroyContext();
        return false;
    }

    if (!ImGui_ImplSDLGPU3_Init(&info)) {
        if (f_Menu.hasWindow) {
            ImGui_ImplSDL3_Shutdown();
        }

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
    if (f_Menu.hasWindow) {
        ImGui_ImplSDL3_Shutdown();
    }

    ImGui::DestroyContext();
    f_Menu.isReady = false;
    f_Menu.isOpen = false;
}

void SetSettingsMenuDefaultBindings(const MenuBindings *bindings) {
    f_Menu.defaultBindings = *bindings;
}

void SetSettingsMenuControllerCalls(const MenuControllerCalls *calls) {
    f_Menu.hasControllerCalls = calls != nullptr;
    if (calls != nullptr) {
        f_Menu.controllerCalls = *calls;
    }
}

void OpenSettingsMenu(const MenuSettings *current) {
    if (!f_Menu.isReady) {
        return;
    }

    EndCapture();
    StopTesting();
    f_Menu.isDeviceDue = true;
    f_Menu.heldAxis = -1;
    f_Menu.isProfileListDue = true;
    f_Menu.isDeleteAsked = false;
    f_Menu.profileNotice[0] = '\0';
    f_Menu.settings = *current;
    f_Menu.hasChanges = false;
    f_Menu.unconfirmedRequest = SETTINGS_MENU_REQUEST_NONE;
    f_Menu.isUnlockAsked = false;
    f_Menu.isFocusDue = true;
    f_Menu.isOpen = true;
}

void CloseSettingsMenu(void) {
    // A setup ends with the menu, as its page is the only way to follow it
    if (f_Menu.hasControllerCalls) {
        f_Menu.controllerCalls.cancelSetup();
    }

    f_Menu.forgottenName[0] = '\0';
    EndCapture();
    StopTesting();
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

    // While the controls are tested, they play the picture alone, and
    // Escape ends the test, not the menu
    if (f_Menu.isTesting) {
        if (event->type == SDL_EVENT_KEY_DOWN && event->key.scancode == SDL_SCANCODE_ESCAPE) {
            StopTesting();
            return;
        }

        if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
            event->type == SDL_EVENT_GAMEPAD_BUTTON_UP ||
            event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION) {
            return;
        }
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
    // While a controller is set up, its presses are the setup's, and don't
    // move the menu's cursor
    {
        MenuControllerSetup setup = {};
        ImGuiIO &io = ImGui::GetIO();

        if (f_Menu.hasControllerCalls) {
            f_Menu.controllerCalls.describeSetup(&setup);
        }

        // So too while a binding waits, which a controller's press makes
        if (setup.status == MENU_SETUP_WAITING ||
            (f_Menu.isOpen && (f_Menu.capturedControl >= 0 || f_Menu.isTesting))) {
            io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
        }
        else {
            io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        }
    }

    ImGui_ImplSDLGPU3_NewFrame();
    if (f_Menu.hasWindow) {
        ImGui_ImplSDL3_NewFrame();
    }
    else {
        ImGui::GetIO().DisplaySize = ImVec2((float)width, (float)height);
        ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
    }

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

void ShowSettingsMenuControls(void) {
    f_Menu.isControlsPageDue = true;
}

void SetSettingsMenuPictureState(int state) {
    StopTesting();
    EndCapture();
    if (state == MENU_PICTURE_TESTING) {
        f_Menu.isTesting = true;
    }
    else if (state == MENU_PICTURE_KEYBOARD) {
        f_Menu.isDeviceDue = false;
        f_Menu.device = 0;
    }
    else if (state == MENU_PICTURE_BINDING) {
        StartCapture(MENU_CONTROL_A, true, false);
    }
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
