// The settings menu, drawn with Dear ImGui. See settings_menu.h.

#include "settings_menu.h"

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlgpu3.h"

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
    MenuSettings settings;
    MenuSettings started;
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

// Notes beside a setting that the program applies only when it starts
void NoteRestart(bool isChanged) {
    if (isChanged) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "(applies after a restart)");
    }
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

void LayOutVideo(MenuSettings *settings, const MenuSettings *started) {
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

    NoteRestart(settings->renderHeight != started->renderHeight ||
        settings->renderScale != started->renderScale);

    BeginRow("Aspect ratio");
    isChanged |= ChooseFrom("##aspect", ASPECTS, &settings->aspect, "Other");
    NoteRestart(settings->aspect != started->aspect);

    BeginRow("Frame rate");
    char rate[32];
    SDL_snprintf(rate, sizeof(rate), "%d", settings->frameRate);
    isChanged |= ChooseFrom("##frame rate", FRAME_RATES, &settings->frameRate, rate);

    BeginRow("Fullscreen");
    isChanged |= ImGui::Checkbox("##fullscreen", &settings->isFullscreen);

    BeginRow("Antialiasing");
    isChanged |= ChooseFrom("##antialiasing", ANTIALIASING, &settings->antialiasing, "Other");
    NoteRestart(settings->antialiasing != started->antialiasing);

    BeginRow("Presenting");
    isChanged |= ChooseFrom("##present", PRESENTS, &settings->present, "Other");
    NoteRestart(settings->present != started->present);

    BeginRow("Fitting the window");
    isChanged |= ChooseFrom("##fit", FITS, &settings->fit, "Other");
    NoteRestart(settings->fit != started->fit);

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
    f_Menu.hasChanges |= ImGui::Checkbox("##pause", &settings->pausesWhenUnfocused);
    ImGui::EndTable();
}

void LayOutControls(void) {
    ImGui::TextWrapped(
        "Rebinding the controls is coming in a later update. For now, the "
        "bindings are in the settings file, config.ini."
    );
    ImGui::Spacing();
    ImGui::TextWrapped("F1, or a controller's Back and Start together, opens and closes this menu.");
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
    if (ImGui::Begin("Settings", nullptr, flags)) {
        const float footer = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;

        if (ImGui::BeginChild("pages", ImVec2(0.0f, -footer))) {
            if (ImGui::BeginTabBar("tabs")) {
                if (ImGui::BeginTabItem("Video")) {
                    LayOutVideo(&f_Menu.settings, &f_Menu.started);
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

                if (ImGui::BeginTabItem("Controls")) {
                    LayOutControls();
                    ImGui::EndTabItem();
                }

                ImGui::EndTabBar();
            }
        }

        ImGui::EndChild();
        ImGui::Separator();
        ImGui::TextDisabled("Saved when the menu closes");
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

void OpenSettingsMenu(const MenuSettings *current, const MenuSettings *started) {
    if (!f_Menu.isReady) {
        return;
    }

    f_Menu.settings = *current;
    f_Menu.started = *started;
    f_Menu.hasChanges = false;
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

    // F1 and Escape close it, as do a controller's Back and Start
    if (event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat &&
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

    if (!f_Menu.isOpen || commands == nullptr || swapchain == nullptr) {
        return;
    }

    SizeStyle(height);
    ImGui_ImplSDLGPU3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    LayOutMenu(width, height);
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

bool TakeSettingsMenuChanges(MenuSettings *settings) {
    const bool hasChanges = f_Menu.hasChanges;

    *settings = f_Menu.settings;
    f_Menu.hasChanges = false;
    return hasChanges;
}
