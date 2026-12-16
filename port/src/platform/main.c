/*
 * The port's program: it loads the player's ROM, opens the window, starts
 * the game on NuSystem, and then plays the part of the N64's hardware. Each
 * sixtieth of a second it reads the controllers, raises the video retrace
 * that drives the game, and shows the frame buffer that the retrace chose.
 *
 *     mariogolf64 [--scale N] [--resolution HEIGHT] [--aspect SHAPE] [--fullscreen] [--save PATH]
 * [--config PATH]
 *                 [--gpu-debug] [--headless] [--frames N] [--game-frames N]
 *                 [--screenshot PATH]
 *                 [--input-script PATH] [--record PATH] [--version] [ROM]
 *
 * --headless draws without a window, and --frames ends the program after N
 * retraces, writing the screen it last showed to the --screenshot file, for
 * tests and machines without a display. --game-frames ends it once the game
 * has run N frames, as a script counts them. Headless, each retrace waits
 * for the game to finish with the last, and the next follows at once, with
 * no wait for the clock. A run that stops short of its limit, as when the
 * window closes or the host ends the program, still writes the screen but
 * fails, since the screen isn't the one asked for. --input-script plays the
 * first controller from a script, as input_script.h describes, and --record
 * writes what the game reads from it as such a script, to a new file.
 * --version prints the program's version and the revision it was built
 * from, and ends.
 *
 * Without a ROM, it looks for the settings' ROM, or else baserom.us.z64
 * beside the program, then in the current directory. Without --save, the
 * game saves to the user's data folder, or headless, nowhere. The settings
 * come from the --config file, or else config.ini in the user's data
 * folder, which config.h describes; headless, from the defaults. The
 * command line's options go over them.
 */

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <stdio.h>
#include <stdlib.h>
#include <ultra64.h>

#if defined(SDL_PLATFORM_UNIX) && !defined(SDL_PLATFORM_ANDROID)
#    include <unistd.h>
#endif

#include "audio_output.h"
#include "camera/view_projection.h"
#include "color_images.h"
#include "config.h"
#include "config_file.h"
#include "controls_profile.h"
#include "input.h"
#include "input_recorder.h"
#include "input_script.h"
#include "lockstep.h"
#include "log_file.h"
#include "main_menu.h"
#include "netplay.h"
#include "options.h"
#include "pad_setup.h"
#include "port/kmc.h"
#include "port/nusys_host.h"
#include "port/os_host.h"
#include "port/state_log.h"
#include "presenter.h"
#include "rcp.h"
#include "relay_protocol.h"
#include "rom_image.h"
#include "rsp.h"
#include "save_memory.h"
#include "sdl_gpu_backend.h"
#include "settings_menu.h"
#include "stall_watch.h"
#include "system/rom_arrays.h"
#include "version.h"
#include "window_place.h"

#define WINDOW_TITLE "Mario Golf"
// The relay server that online games use unless --relay or the settings
// name another, which the build can give; empty for none
#ifndef MG64_DEFAULT_RELAY
#    define MG64_DEFAULT_RELAY ""
#endif
#define DEFAULT_ROM_NAME "baserom.us.z64"
#define WINDOW_SCALE 3
#define RETRACES_PER_SECOND 60
// How long the start waits for a raphnet adapter read straight to answer
#define DIRECT_READING_WAIT_MS 500
// Retraces behind before the clock gives up catching up, after a stall
#define MAX_LATE_RETRACES 4
// The game draws a frame every other retrace
#define GAME_FRAMES_PER_SECOND (RETRACES_PER_SECOND / 2)
#define HALT_TIMEOUT_MS 2000
// How often a paused window shows its frame again
#define PAUSED_REDRAW_MS 100

// A phone's or tablet's game fills the screen, over the system's bars
#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)
#    define IS_ALWAYS_FULLSCREEN true
#else
#    define IS_ALWAYS_FULLSCREEN false
#endif

static SDL_Window *f_Window;
static SDL_GPUDevice *f_Device;
static bool f_IsQuitting;
// To start the program again once it quits, back to the main menu
static bool f_IsRestarting;
// Whether a menu changed the settings since they were last saved
static bool f_AreMenuSettingsChanged;
// Restarting, whether the game comes back to the relay's room it played in:
// its code and this game's token
static bool f_IsReturningToRoom;
static char f_ReturnRoomCode[RELAY_CODE_LENGTH + 1];
static uint64_t f_ReturnRoomToken;
// The relay server of the online session, if it has one
static const char *f_SessionRelay;
// Why the online session ended, for the player, or empty
static char f_OnlineEndText[512];
// Whether the run has no window, as a test's, which never goes back to the
// main menu, whether or not it keeps the game's pace
static bool f_IsHeadless;
static const void *f_ShownFramebuffer; // What the last retrace showed
// The frames that the renderer draws between two of the game's, and how
// many it shows a second
static int f_TweenCount;
SDL_COMPILE_TIME_ASSERT(tween_max, CONFIG_TWEEN_MAX == COLOR_IMAGE_TWEEN_MAX);
static int f_PresentRate;
// When the shown frame buffer last changed, and how long the one before it
// showed
static Uint64 f_ShownSince;
static Uint64 f_ShownFor;
static InputRecorder *f_Recorder;
static Config f_Config;
static char *f_ConfigPath; // Where the settings came from, or NULL
static bool f_StartsFullscreen;
static bool f_IsUnfocused; // Since another window took the focus

// --- What the game asks of the platform ---

void PcRunGfxTask(Gfx *displayList, u32 size, const void *framebuffer, bool endsFrame) {
    ImageTween tweens[COLOR_IMAGE_TWEEN_MAX];
    int count = 0;
    int i;

    (void)size;
    // Each tween starts as the frame buffer does before the task draws it,
    // as the frame does
    if (endsFrame) {
        while (count < f_TweenCount && PrepareImageTween(framebuffer, count, &tweens[count])) {
            count++;
        }
    }

    if (endsFrame) {
        BeginRspFrame();
    }

    RunRspTask(displayList);
    if (endsFrame) {
        EndRspFrame();
    }

    // Then the display list draws the frames shown before it, while what it
    // reads stays as the game left it, each with the cameras that far from
    // the last frame's
    for (i = 0; i < count; i++) {
        BeginRdpReplay(framebuffer, tweens[i].target, tweens[i].depth);
        SetRspTween((float)(i + 1) / (float)(count + 1));
        RunRspTask(displayList);
        SetRspTween(-1.0f);
        EndRdpReplay();
    }

    if (count != 0) {
        FinishImageTweens(framebuffer, count);
    }
}

// The development hardware's debugger, which the game enters when told to
// halt; the port has none, so the game just stays halted
void EnterDevelopmentDebugger(s32 argument) {
    static bool isReported;

    if (!isReported) {
        SDL_Log("The game asked for its debugger (%d), which the port lacks", (int)argument);
        isReported = true;
    }
}

// --- Starting ---

// Takes the settings from the --config file, or else from the player's
// own in the user's data folder; a headless run, being a test's, takes the
// defaults without a --config file, lest the player's settings change
// what it shows. The command line's options go over the settings.
static void LoadSettings(Options *options) {
    if (options->configPath != NULL) {
        f_ConfigPath = SDL_strdup(options->configPath);
    }
    else if (!options->isHeadless) {
        f_ConfigPath = FindDefaultConfigPath();
    }

    if (f_ConfigPath != NULL) {
        (void)LoadConfigFile(f_ConfigPath, &f_Config);
    }
    else {
        SetDefaultConfig(&f_Config);
    }

    if (options->romPath == NULL && f_Config.romPath[0] != '\0') {
        options->romPath = f_Config.romPath;
    }

    if (!options->hasAspect) {
        options->aspect = f_Config.aspect;
    }

    // A size on the command line, either way, takes precedence over both of
    // the settings'
    if (options->renderScale == 0 && options->renderHeight == 0) {
        options->renderScale = f_Config.renderScale;
        options->renderHeight = f_Config.renderHeight;
    }

    options->isFullscreen = options->isFullscreen || f_Config.isFullscreen || IS_ALWAYS_FULLSCREEN;
}

// Reads the ROM that the options name, or else the first found of the
// default name beside the program, in the current directory, and among the
// port's files, where it keeps the one that the player chose. Gives NULL
// with SDL_GetError saying why when there's none to play, and isMissing
// when there was none to try.
static uint8_t *LoadPlayersRom(const Options *options, size_t *size, bool *isMissing) {
    const char *base = SDL_GetBasePath();
    char *places[3] = {NULL, NULL, NULL};
    uint8_t *rom = NULL;
    int found;
    int i;

    *isMissing = false;
    if (options->romPath != NULL) {
        return LoadRomImage(options->romPath, size);
    }

    if (base == NULL || SDL_asprintf(&places[0], "%s%s", base, DEFAULT_ROM_NAME) < 0) {
        places[0] = NULL;
    }

    places[1] = SDL_strdup(DEFAULT_ROM_NAME);
    places[2] = FindStoredRomPath();
    found = FindRomPlace((const char *const *)places, (int)SDL_arraysize(places));
    if (found != ROM_PLACE_NONE) {
        rom = LoadRomImage(places[found], size);
    }
    else {
        *isMissing = true;
        SDL_SetError(
            "No ROM: name one, or put %s, the US release's, beside the program",
            DEFAULT_ROM_NAME
        );
    }

    for (i = 0; i < (int)SDL_arraysize(places); i++) {
        SDL_free(places[i]);
    }

    return rom;
}

// Logs and shows why there's no ROM to play. The message box may set SDL's
// error itself, so it gets a copy.
static void ShowRomProblem(void) {
    char *problem = SDL_strdup(SDL_GetError());

    SDL_Log("%s", problem != NULL ? problem : "No ROM");
    SDL_ShowSimpleMessageBox(
        SDL_MESSAGEBOX_ERROR,
        WINDOW_TITLE,
        problem != NULL ? problem : "The port needs the US release's ROM",
        NULL
    );
    SDL_free(problem);
}

// Gives a device property's text, or "unknown", with any line breaks made
// spaces so that it stays on one line of the log
static const char *GetGpuDeviceText(
    SDL_PropertiesID properties,
    const char *name,
    char *text,
    size_t size
) {
    const char *value = SDL_GetStringProperty(properties, name, NULL);

    if (value == NULL || value[0] == '\0') {
        return "unknown";
    }

    SDL_strlcpy(text, value, size);
    for (char *c = text; *c != '\0'; c++) {
        if (*c == '\r' || *c == '\n') {
            *c = ' ';
        }
    }

    return text;
}

// Logs the graphics card and its driver, which tell an old driver's bugs
// from the port's own
static void LogGpuDevice(SDL_GPUDevice *device) {
    const SDL_PropertiesID properties = SDL_GetGPUDeviceProperties(device);
    char name[128];
    char driver[128];
    char version[128];
    const char *info;

    // The detailed version, where there is one, reads better than the short
    info = SDL_GetStringProperty(properties, SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING, NULL);
    SDL_Log(
        "Graphics card: %s; driver: %s, version %s",
        GetGpuDeviceText(properties, SDL_PROP_GPU_DEVICE_NAME_STRING, name, sizeof(name)),
        GetGpuDeviceText(
            properties,
            SDL_PROP_GPU_DEVICE_DRIVER_NAME_STRING,
            driver,
            sizeof(driver)
        ),
        GetGpuDeviceText(
            properties,
            (info != NULL && info[0] != '\0') ? SDL_PROP_GPU_DEVICE_DRIVER_INFO_STRING :
                                                SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING,
            version,
            sizeof(version)
        )
    );
}

// --- The Controls page's controllers ---

static void DescribeBindings(const PadBindings *bindings, MenuBindings *menu);

SDL_COMPILE_TIME_ASSERT(menu_setup_waiting, MENU_SETUP_WAITING == PAD_SETUP_WAITING);
SDL_COMPILE_TIME_ASSERT(menu_setup_cancelled, MENU_SETUP_CANCELLED == PAD_SETUP_CANCELLED);
SDL_COMPILE_TIME_ASSERT(menu_controls, MENU_CONTROL_COUNT == PAD_CONTROL_COUNT);

static int ListMenuControllers(MenuController *controllers, int max) {
    ControllerInfo found[MENU_CONTROLLER_MAX];
    const int count = ListControllers(found, SDL_min(max, MENU_CONTROLLER_MAX));

    for (int i = 0; i < count; i++) {
        controllers[i].id = found[i].id;
        controllers[i].port = found[i].port;
        controllers[i].hasSavedLayout = found[i].hasSavedLayout;
        SDL_strlcpy(controllers[i].name, found[i].name, sizeof(controllers[i].name));
        SDL_strlcpy(controllers[i].guid, found[i].guid, sizeof(controllers[i].guid));
        controllers[i].isRaphnet = found[i].isRaphnet;
        controllers[i].directState = found[i].directState;
    }

    return count;
}

static void BeginMenuControllerSetup(uint32_t id) {
    (void)BeginPadSetup(id);
}

static void DescribeMenuControllerSetup(MenuControllerSetup *setup) {
    PadSetupState state;

    DescribePadSetup(&state);
    setup->status = state.status;
    setup->control = state.step;
    setup->id = state.id;
    SDL_strlcpy(setup->name, state.name, sizeof(setup->name));
    SDL_strlcpy(setup->message, state.message, sizeof(setup->message));
}

static void ForgetMenuControllerLayout(uint32_t id) {
    (void)ForgetPadLayout(id);
}

SDL_COMPILE_TIME_ASSERT(menu_sticks, MENU_STICK_MAX == PAD_STICK_PROFILE_MAX);
SDL_COMPILE_TIME_ASSERT(menu_direct_reading, MENU_DIRECT_READING == CONTROLLER_DIRECT_READING);
SDL_COMPILE_TIME_ASSERT(menu_direct_unopened, MENU_DIRECT_UNOPENED == CONTROLLER_DIRECT_UNOPENED);
SDL_COMPILE_TIME_ASSERT(menu_guid, MENU_GUID_SIZE == PAD_GUID_SIZE);
SDL_COMPILE_TIME_ASSERT(menu_stick_range, MENU_STICK_RANGE_MAX == PAD_STICK_RANGE_MAX);

static StickShape StickShapeOfMenu(const MenuStickShape *menu) {
    const StickShape shape = {menu->deadZone, menu->fullThrow, menu->range, menu->isOneToOne};

    return shape;
}

static bool ReadMenuStick(uint32_t id, const MenuStickShape *menu, MenuStickReading *reading) {
    const StickShape shape = StickShapeOfMenu(menu);
    StickReading found;

    if (!ReadControllerStick(id, &shape, &found)) {
        return false;
    }

    reading->hostX = found.hostX;
    reading->hostY = found.hostY;
    reading->stickX = found.stickX;
    reading->stickY = found.stickY;
    return true;
}

// The bindings that the menu shows, with the stick's shape, which a
// profile keeps too
static PadBindings BindingsOfMenu(const MenuBindings *menu) {
    PadBindings bindings;

    SDL_zero(bindings);
    SDL_memcpy(bindings.sources, menu->sources, sizeof(bindings.sources));
    bindings.stick.deadZone = menu->deadZone;
    bindings.stick.fullThrow = menu->fullThrow;
    bindings.stick.range = menu->range;
    bindings.slowStickPercent = menu->slowStickPercent;
    bindings.isMouseAiming = menu->isMouseAiming;
    bindings.mouseTurn = menu->mouseTurn;
    bindings.wheelHold = menu->wheelHold;
    return bindings;
}

// How far the stick goes for the menu's view to light up its direction
#define PREVIEW_STICK_PUSH (PAD_STICK_RANGE_MAX / 4)

static void PreviewMenuPad(uint32_t id, const MenuBindings *menu, MenuPadView *view) {
    PadBindings bindings = BindingsOfMenu(menu);
    OSContPad pad;

    if (!IsStickShapeValid(&bindings.stick)) {
        bindings.stick = f_Config.bindings.stick;
    }

    PreviewController(id, &bindings, &pad);
    view->pressedControls = 0;
    for (int control = 0; control < PAD_CONTROL_STICK_UP; control++) {
        if (pad.button & GetPadControlButton((PadControl)control)) {
            view->pressedControls |= 1u << control;
        }
    }

    view->pressedControls |= (pad.stick_y > PREVIEW_STICK_PUSH) ? 1u << PAD_CONTROL_STICK_UP : 0;
    view->pressedControls |= (pad.stick_y < -PREVIEW_STICK_PUSH) ? 1u << PAD_CONTROL_STICK_DOWN : 0;
    view->pressedControls |= (pad.stick_x < -PREVIEW_STICK_PUSH) ? 1u << PAD_CONTROL_STICK_LEFT : 0;
    view->pressedControls |= (pad.stick_x > PREVIEW_STICK_PUSH) ? 1u << PAD_CONTROL_STICK_RIGHT : 0;
    view->stickX = pad.stick_x;
    view->stickY = pad.stick_y;
}

SDL_COMPILE_TIME_ASSERT(menu_picture_binding, MENU_PICTURE_BINDING == 2);
SDL_COMPILE_TIME_ASSERT(menu_profile_name, MENU_PROFILE_NAME_SIZE == CONTROLS_PROFILE_NAME_SIZE);

static int ListMenuProfiles(char (*names)[MENU_PROFILE_NAME_SIZE], int max) {
    return ListControlsProfiles(names, max);
}

static bool LoadMenuProfile(const char *name, MenuBindings *menu) {
    PadBindings bindings;

    if (!LoadControlsProfile(name, &bindings)) {
        return false;
    }

    DescribeBindings(&bindings, menu);
    return true;
}

static bool SaveMenuProfile(const char *name, const MenuBindings *menu) {
    const PadBindings bindings = BindingsOfMenu(menu);

    return IsStickShapeValid(&bindings.stick) && SaveControlsProfile(name, &bindings);
}

static const MenuControllerCalls f_MenuControllerCalls = {
    .list = ListMenuControllers,
    .beginSetup = BeginMenuControllerSetup,
    .skipStep = SkipPadSetupStep,
    .cancelSetup = CancelPadSetup,
    .describeSetup = DescribeMenuControllerSetup,
    .forgetLayout = ForgetMenuControllerLayout,
    .readStick = ReadMenuStick,
    .previewPad = PreviewMenuPad,
    .listProfiles = ListMenuProfiles,
    .loadProfile = LoadMenuProfile,
    .saveProfile = SaveMenuProfile,
    .deleteProfile = DeleteControlsProfile,
};

// What the file dialog gave, from its callback, which may run on another
// thread: the path, NULL when the player cancelled, set before isDone. It
// outlives the wait for it, which quitting cuts short, as only one dialog is
// ever open.
typedef struct RomChoice {
    char *path;
    SDL_AtomicInt isDone;
} RomChoice;

static RomChoice f_RomChoice;

static void SDLCALL TakeChosenRom(void *userdata, const char *const *files, int filter) {
    RomChoice *choice = userdata;

    (void)filter;
    if (files == NULL) {
        SDL_Log("The file dialog failed: %s", SDL_GetError());
    }

    choice->path = (files != NULL && files[0] != NULL) ? SDL_strdup(files[0]) : NULL;
    SDL_SetAtomicInt(&choice->isDone, 1);
}

// Shows the system's dialog for choosing a file and waits until the player
// chooses or cancels, or the port is told to quit, handling the events
// meanwhile, as some dialogs need. Gives the path, to be released with
// SDL_free, or NULL.
static char *AskForRomPath(void) {
    static const SDL_DialogFileFilter filters[] = {
        {"N64 ROM images", "z64;n64;v64"},
        {"All files", "*"},
    };
    RomChoice *choice = &f_RomChoice;

    choice->path = NULL;
    SDL_SetAtomicInt(&choice->isDone, 0);
    SDL_ShowOpenFileDialog(
        TakeChosenRom,
        choice,
        NULL,
        filters,
        (int)SDL_arraysize(filters),
        NULL,
        false
    );
    while (SDL_GetAtomicInt(&choice->isDone) == 0 && !f_IsQuitting) {
        SDL_Event event;

        if (SDL_WaitEventTimeout(&event, PAUSED_REDRAW_MS) && event.type == SDL_EVENT_QUIT) {
            f_IsQuitting = true;
        }
    }

    return SDL_GetAtomicInt(&choice->isDone) != 0 ? choice->path : NULL;
}

// Asks the player for the ROM, saying why first, until they choose one that
// the port can play or cancel, and keeps a copy among the port's files,
// where the next start finds it. On Android, the app may read the file
// chosen only while it runs, so the copy is the only way to keep it.
static uint8_t *ChooseRom(size_t *size) {
    char *storedPath = FindStoredRomPath();
    uint8_t *rom = NULL;

    SDL_ShowSimpleMessageBox(
        SDL_MESSAGEBOX_INFORMATION,
        WINDOW_TITLE,
        "Choose your copy of Mario Golf's ROM, the US release's, which the port plays. "
        "It keeps a copy of its own.",
        NULL
    );
    while (rom == NULL && !f_IsQuitting) {
        char *chosen = AskForRomPath();

        if (chosen == NULL) {
            break;
        }

        // The player just chose it, and the path may be a URI
        rom = LoadNamedRomImage(chosen, "That file", size);
        SDL_free(chosen);
        if (rom == NULL) {
            ShowRomProblem();
        }
    }

    if (rom == NULL) {
        SDL_SetError("No ROM chosen: the port needs the US release's to play");
    }
    else if (storedPath == NULL || !StoreRomImage(storedPath, rom, *size)) {
        SDL_Log("Not keeping the ROM, so it will be asked for again: %s", SDL_GetError());
    }

    SDL_free(storedPath);
    return rom;
}

// The height that the renderer draws at, unless the player chose one: the
// display's own, so that a full screen shows the renderer's pixels one to
// one, or with fit = integer, the most whole multiple of the N64's that fits
static int ChooseRenderHeight(ScreenFit fit) {
    const SDL_DisplayMode *mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    int height = SCREEN_HEIGHT * WINDOW_SCALE;

    if (mode != NULL && mode->w > 0 && mode->h > 0) {
        const float density = (mode->pixel_density > 0.0f) ? mode->pixel_density : 1.0f;
        const uint32_t displayWidth = (uint32_t)SDL_ceilf((float)mode->w * density);
        const uint32_t displayHeight = (uint32_t)SDL_ceilf((float)mode->h * density);

        height = (fit == SCREEN_FIT_INTEGER) ?
            (int)ChooseScreenScale(displayWidth, displayHeight, fit) * SCREEN_HEIGHT :
            (int)SDL_min(displayHeight, (uint32_t)CONFIG_RESOLUTION_MAX);
    }

    return height;
}

// The screen's shape that the player chose, as a width to a height, from
// the N64's 4:3 to the widest that the RSP's clipping allows: for auto,
// the display's
static void ChooseScreenAspect(AspectChoice choice, uint32_t *width, uint32_t *height) {
    static const uint32_t shapes[][2] = {{4, 3}, {16, 10}, {16, 9}, {21, 9}};
    const SDL_DisplayMode *mode;

    *width = 4;
    *height = 3;
    if (choice != ASPECT_AUTO) {
        *width = shapes[choice][0];
        *height = shapes[choice][1];
        return;
    }

    mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    if (mode == NULL || mode->w <= 0 || mode->h <= 0) {
        return;
    }

    *width = (uint32_t)mode->w;
    *height = (uint32_t)mode->h;
    if ((uint64_t)*width * 3 < (uint64_t)*height * 4) {
        *width = 4;
        *height = 3;
    }
    else if ((uint64_t)*width * ASPECT_WIDEST_HEIGHT > (uint64_t)*height * ASPECT_WIDEST_WIDTH) {
        *width = ASPECT_WIDEST_WIDTH;
        *height = ASPECT_WIDEST_HEIGHT;
    }
}

// The height that the renderer draws at: the one that the player chose,
// either as a height or as a multiple of the N64's, or else the display's
// The height to render at, from a height in pixels, else a scale, else the
// display's
static uint32_t RenderHeightFrom(int renderScale, int renderHeight, ScreenFit fit) {
    int height = renderHeight;

    if (height == 0) {
        height = (renderScale > 0) ? renderScale * SCREEN_HEIGHT : ChooseRenderHeight(fit);
    }

    return (uint32_t)SDL_clamp(height, CONFIG_RESOLUTION_MIN, CONFIG_RESOLUTION_MAX);
}

static uint32_t RenderHeightOf(const Options *options, ScreenFit fit) {
    return RenderHeightFrom(options->renderScale, options->renderHeight, fit);
}

// The save goes to the --save file, or else to the player's own, in the
// user's data folder. A headless run, being a test's, keeps none but a
// --save file, lest it overwrite the player's progress.
static void UseSaveMemoryPath(const Options *options) {
    char *path;

    if (options->savePath != NULL) {
        SetSaveMemoryPath(options->savePath);
        return;
    }

    if (options->isHeadless) {
        SetSaveMemoryPath(NULL);
        SDL_Log("Keeping no save, as no --save file is named");
        return;
    }

    path = FindDefaultSaveMemoryPath();
    SetSaveMemoryPath(path);
    if (path != NULL) {
        SDL_Log("Saving to %s", path);
    }

    SDL_free(path);
}

static SDL_GPUPresentMode PresentModeOf(PresentChoice choice) {
    switch (choice) {
        case PRESENT_VSYNC:
            return SDL_GPU_PRESENTMODE_VSYNC;
        case PRESENT_IMMEDIATE:
            return SDL_GPU_PRESENTMODE_IMMEDIATE;
        default:
            return SDL_GPU_PRESENTMODE_MAILBOX;
    }
}

// Whether the window would show on the displays there are now
static bool IsOnDisplays(const SDL_Rect *window) {
    SDL_Rect areas[16];
    SDL_DisplayID *displays;
    int displayCount = 0;
    int areaCount = 0;
    int i;

    displays = SDL_GetDisplays(&displayCount);
    for (i = 0; displays != NULL && i < displayCount && areaCount < (int)SDL_arraysize(areas);
        i++) {
        if (SDL_GetDisplayUsableBounds(displays[i], &areas[areaCount])) {
            areaCount++;
        }
    }

    SDL_free(displays);
    return IsWindowPlaceVisible(window, areas, areaCount);
}

// Opens the window at the size and place that the settings remember, when
// they do and the place is still on a display
static SDL_Window *CreateGameWindow(bool isFullscreen) {
    const SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_Rect place;
    SDL_Window *window;

    place.w = (f_Config.windowWidth > 0) ? f_Config.windowWidth : SCREEN_WIDTH * WINDOW_SCALE;
    place.h = (f_Config.windowHeight > 0) ? f_Config.windowHeight : SCREEN_HEIGHT * WINDOW_SCALE;
    place.x = f_Config.windowX;
    place.y = f_Config.windowY;
    // A phone or tablet turns the game sideways, whatever the player's
    // rotation lock says, as the N64's screen is wider than it is tall
    (void)SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    (void)SDL_SetStringProperty(properties, SDL_PROP_WINDOW_CREATE_TITLE_STRING, WINDOW_TITLE);
    (void)SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, place.w);
    (void)SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, place.h);
    (void)SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_RESIZABLE_BOOLEAN, true);
    (void)
        SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_HIGH_PIXEL_DENSITY_BOOLEAN, true);
    (void)
        SDL_SetBooleanProperty(properties, SDL_PROP_WINDOW_CREATE_FULLSCREEN_BOOLEAN, isFullscreen);
    if (f_Config.hasWindowPosition) {
        if (IsOnDisplays(&place)) {
            (void)SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_X_NUMBER, place.x);
            (void)SDL_SetNumberProperty(properties, SDL_PROP_WINDOW_CREATE_Y_NUMBER, place.y);
        }
        else {
            SDL_Log(
                "The window's remembered place is off the displays; letting the system "
                "place it"
            );
        }
    }

    window = SDL_CreateWindowWithProperties(properties);
    SDL_DestroyProperties(properties);
    return window;
}

static ScreenFit ScreenFitOf(FitChoice choice) {
    switch (choice) {
        case FIT_INTEGER:
            return SCREEN_FIT_INTEGER;
        case FIT_STRETCH:
            return SCREEN_FIT_STRETCH;
        default:
            return SCREEN_FIT_ASPECT;
    }
}

static SDL_GPUSampleCount SampleCountOf(AntialiasingChoice choice) {
    switch (choice) {
        case ANTIALIASING_2X:
            return SDL_GPU_SAMPLECOUNT_2;
        case ANTIALIASING_4X:
            return SDL_GPU_SAMPLECOUNT_4;
        case ANTIALIASING_8X:
            return SDL_GPU_SAMPLECOUNT_8;
        default:
            return SDL_GPU_SAMPLECOUNT_1;
    }
}

static void ChooseFrameRate(const Options *options);

// Widens the screen to the aspect: the renderer's margins, and how far the
// game draws into them
static void UseScreenAspect(AspectChoice aspect) {
    uint32_t aspectWidth;
    uint32_t aspectHeight;

    ChooseScreenAspect(aspect, &aspectWidth, &aspectHeight);
    SetGpuBackendScreenAspect(aspectWidth, aspectHeight);
    g_ScreenWidening = SDL_max(1.0f, ((float)aspectWidth * 3.0f) / ((float)aspectHeight * 4.0f));
    SetRspScreenWidening(g_ScreenWidening);
}

static bool OpenWindow(const Options *options) {
    uint32_t renderHeight;

    f_Device = CreateGpuDevice(options->isGpuDebug);
    if (f_Device == NULL) {
        SDL_Log("No GPU that the port can draw with: %s", SDL_GetError());
        return false;
    }

    if (!options->isHeadless) {
        f_Window = CreateGameWindow(options->isFullscreen);
        if (f_Window == NULL) {
            SDL_Log("Can't open the window: %s", SDL_GetError());
            return false;
        }

        f_StartsFullscreen = options->isFullscreen;
        if (!InitPresenter(
                f_Device,
                f_Window,
                PresentModeOf(f_Config.present),
                ScreenFitOf(f_Config.fit)
            )) {
            return false;
        }
    }

    renderHeight = RenderHeightOf(options, ScreenFitOf(f_Config.fit));
    InitGpuBackend(f_Device, renderHeight, SampleCountOf(f_Config.antialiasing));
    UseScreenAspect(options->aspect);
    // SDL_GPUSampleCount counts up from one sample in powers of two
    SDL_Log(
        "Drawing with %s at %ux%u, %d sample(s) a pixel",
        SDL_GetGPUDeviceDriver(f_Device),
        GpuBackendScreenPixelWidth(),
        renderHeight,
        1 << (int)GpuBackendSampleCount()
    );
    LogGpuDevice(f_Device);
    InitRdp();
    InitRsp();
    ChooseFrameRate(options);
    if (f_Window != NULL) {
        // The menu shows the settings in effect, which the command line may
        // have given over the file's, and saves them if it changes any
        f_Config.renderScale = options->renderScale;
        f_Config.renderHeight = options->renderHeight;
        f_Config.aspect = options->aspect;
        if (options->frameRate >= 0) {
            f_Config.frameRate = options->frameRate;
        }

        if (InitSettingsMenu(f_Window, f_Device)) {
            PadBindings defaults;
            MenuBindings menuDefaults;

            SetDefaultPadBindings(&defaults);
            DescribeBindings(&defaults, &menuDefaults);
            SetSettingsMenuDefaultBindings(&menuDefaults);
            SetSettingsMenuControllerCalls(&f_MenuControllerCalls);
            SetPresentOverlay(DrawSettingsMenu);
        }
        else {
            SDL_Log("The settings menu can't be drawn, so F1 won't open it");
        }
    }

    return true;
}

// --- Running ---

static void ToggleFullscreen(void) {
    const bool isFullscreen = (SDL_GetWindowFlags(f_Window) & SDL_WINDOW_FULLSCREEN) != 0;

    if (!IS_ALWAYS_FULLSCREEN) {
        (void)SDL_SetWindowFullscreen(f_Window, !isFullscreen);
    }
}

// Lays the touch controls out on the window's pixels, inside the area that
// the system's bars and the camera's cutout leave clear
static void FitTouchControls(void) {
    TouchScreen screen;
    SDL_Rect safe;
    int pixelWidth = 0;
    int pixelHeight = 0;
    int width = 0;
    int height = 0;
    float density;

    if (f_Window == NULL ||
        !SDL_GetWindowSizeInPixels(f_Window, &pixelWidth, &pixelHeight) ||
        !SDL_GetWindowSize(f_Window, &width, &height) ||
        width <= 0 ||
        height <= 0) {
        return;
    }

    if (!SDL_GetWindowSafeArea(f_Window, &safe)) {
        safe.x = 0;
        safe.y = 0;
        safe.w = width;
        safe.h = height;
    }

    // The safe area is in the window's coordinates, which may not be pixels
    density = (float)pixelWidth / (float)width;
    SDL_zero(screen);
    screen.width = (float)pixelWidth;
    screen.height = (float)pixelHeight;
    screen.pixelsPerDp = SDL_GetWindowDisplayScale(f_Window);
    if (screen.pixelsPerDp <= 0.0f) {
        screen.pixelsPerDp = 1.0f;
    }

    screen.safeLeft = (float)safe.x * density;
    screen.safeTop = (float)safe.y * density;
    screen.safeRight = (float)(width - safe.x - safe.w) * density;
    screen.safeBottom = (float)(height - safe.y - safe.h) * density;
    SetTouchScreen(&screen);
}

// Whether a touch device is a touchpad, whose fingers point rather than
// play. A screen that has gone may still lift its fingers.
static bool IsTouchpad(SDL_TouchID touch) {
    const SDL_TouchDeviceType type = SDL_GetTouchDeviceType(touch);

    return type == SDL_TOUCH_DEVICE_INDIRECT_ABSOLUTE || type == SDL_TOUCH_DEVICE_INDIRECT_RELATIVE;
}

// The tween to show now: the frames between the shown one and the last
// spread over as long as the last showed, the shown one itself coming last;
// -1 for the shown frame
static int ShownTween(Uint64 now) {
    Uint64 elapsed = now - f_ShownSince;
    Uint64 slot;

    if (f_TweenCount == 0 || f_ShownFor == 0) {
        return -1;
    }

    slot = (elapsed * (Uint64)(f_TweenCount + 1)) / f_ShownFor;
    return (slot < (Uint64)f_TweenCount) ? (int)slot : -1;
}

// Notes when the retrace that just passed changed the shown frame buffer,
// and how long the one before showed, within the game's usual pace and a
// stall's
static void NoteShownFrame(const void *shown, Uint64 now) {
    static const void *s_last;
    const Uint64 retrace = SDL_NS_PER_SECOND / RETRACES_PER_SECOND;

    if (shown != s_last) {
        f_ShownFor = SDL_clamp(now - f_ShownSince, retrace, retrace * MAX_LATE_RETRACES);
        f_ShownSince = now;
        s_last = shown;
    }
}

// Shows the frame that the game last gave, or a tween before it, with the
// touch controls over it
static void PresentShownFrame(void) {
    OverlayShape shapes[OVERLAY_MAX_SHAPES];

    PresentTween(
        f_ShownFramebuffer,
        ShownTween(SDL_GetTicksNS()),
        shapes,
        DescribeShownTouchControls(shapes)
    );
}

// The frames a second to draw: the one that the player chose, or the
// display's refresh rate; and from it the tweens between the game's frames,
// which come every other retrace
static void ChooseFrameRateOf(int rate);

static void ChooseFrameRate(const Options *options) {
    ChooseFrameRateOf((options->frameRate >= 0) ? options->frameRate : f_Config.frameRate);
}

// The same for a rate given, 0 for the display's
static void ChooseFrameRateOf(int rate) {
    const SDL_DisplayMode *mode;

    // Without a window there is no display to match, so a run draws only
    // the game's frames unless asked for more
    if (rate == 0) {
        rate = (f_Window != NULL) ? RETRACES_PER_SECOND : GAME_FRAMES_PER_SECOND;
        mode = (f_Window != NULL) ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(f_Window)) :
                                    NULL;
        if (mode != NULL && mode->refresh_rate > 0.0f) {
            rate = (int)SDL_lroundf(mode->refresh_rate);
        }
    }

    f_PresentRate = SDL_clamp(rate, RETRACES_PER_SECOND / 2, CONFIG_FRAME_RATE_MAX);
    f_TweenCount = SDL_clamp(
        (f_PresentRate + (GAME_FRAMES_PER_SECOND / 2)) / GAME_FRAMES_PER_SECOND - 1,
        0,
        COLOR_IMAGE_TWEEN_MAX
    );
    SDL_Log(
        "Showing %d frames a second, %d between each two of the game's",
        f_PresentRate,
        f_TweenCount
    );
}

// The menu's numbers for the choices are Config's
SDL_COMPILE_TIME_ASSERT(menu_antialiasing, ANTIALIASING_8X == 3);
SDL_COMPILE_TIME_ASSERT(menu_present, PRESENT_IMMEDIATE == 2);
SDL_COMPILE_TIME_ASSERT(menu_fit, FIT_STRETCH == 2);
SDL_COMPILE_TIME_ASSERT(
    menu_aspect,
    ASPECT_4_3 == 0 && ASPECT_16_10 == 1 && ASPECT_16_9 == 2 && ASPECT_21_9 == 3 && ASPECT_AUTO == 4
);

// The menu's bindings are laid out as PadBindings' sources
SDL_COMPILE_TIME_ASSERT(menu_controls, MENU_CONTROL_COUNT == PAD_CONTROL_COUNT);
SDL_COMPILE_TIME_ASSERT(menu_sources, MENU_SOURCES_PER_CONTROL == PAD_SOURCES_PER_CONTROL);
SDL_COMPILE_TIME_ASSERT(menu_source_size, sizeof(MenuSource) == sizeof(PadSource));
SDL_COMPILE_TIME_ASSERT(
    menu_source_kinds,
    MENU_SOURCE_KEY == PAD_SOURCE_KEY &&
        MENU_SOURCE_BUTTON == PAD_SOURCE_BUTTON &&
        MENU_SOURCE_AXIS_PLUS == PAD_SOURCE_AXIS_PLUS &&
        MENU_SOURCE_AXIS_MINUS == PAD_SOURCE_AXIS_MINUS
);
SDL_COMPILE_TIME_ASSERT(menu_axis_max, MENU_AXIS_MAX == PAD_AXIS_MAX);
SDL_COMPILE_TIME_ASSERT(menu_source_mouse, MENU_SOURCE_MOUSE == PAD_SOURCE_MOUSE);
SDL_COMPILE_TIME_ASSERT(menu_n64_controls, MENU_N64_CONTROL_COUNT == PAD_N64_CONTROL_COUNT);
SDL_COMPILE_TIME_ASSERT(menu_slow_stick, MENU_SLOW_STICK_MAX == PAD_SLOW_STICK_MAX);
SDL_COMPILE_TIME_ASSERT(menu_mouse_turn, MENU_MOUSE_TURN_MAX == PAD_MOUSE_TURN_MAX);
SDL_COMPILE_TIME_ASSERT(menu_wheel_hold, MENU_WHEEL_HOLD_MAX == PAD_WHEEL_HOLD_MAX);

static void DescribeBindings(const PadBindings *bindings, MenuBindings *menu) {
    SDL_memcpy(menu->sources, bindings->sources, sizeof(menu->sources));
    menu->deadZone = bindings->stick.deadZone;
    menu->fullThrow = bindings->stick.fullThrow;
    menu->range = bindings->stick.range;
    menu->slowStickPercent = bindings->slowStickPercent;
    menu->isMouseAiming = bindings->isMouseAiming;
    menu->mouseTurn = bindings->mouseTurn;
    menu->wheelHold = bindings->wheelHold;
}

// The settings that the menu shows, from config, with the window's own
// fullscreen, which F11 may have changed
// The options of the game's play, os_pc.h's, that the settings choose
static u32 GameOptionsOf(const Config *config) {
    return (config->isAlwaysNight ? OS_PC_OPTION_ALWAYS_NIGHT : 0u) |
        (config->hasClearSkies ? OS_PC_OPTION_CLEAR_SKIES : 0u) |
        (config->hasEasyShot ? OS_PC_OPTION_EASY_SHOT : 0u) |
        (config->hasTapIn ? OS_PC_OPTION_TAP_IN : 0u) |
        (config->canSkipFlight ? OS_PC_OPTION_SKIP_FLIGHT : 0u) |
        (config->hasGbcGolfers ? OS_PC_OPTION_GBC_GOLFERS : 0u);
}

// The options of how the game draws, os_pc.h's, that the settings choose,
// which are each player's own, online too
static u32 DrawOptionsOf(const Config *config) {
    return (config->groundGrain == GRAIN_FINE) ? OS_PC_DRAW_FINE_GRAIN :
        (config->groundGrain == GRAIN_OFF)     ? OS_PC_DRAW_NO_GRAIN :
                                                 0u;
}

// The golfers' limits, which the settings, online play and the game share
SDL_COMPILE_TIME_ASSERT(golfer_count, CONFIG_GOLFER_COUNT == OS_PC_GOLFER_COUNT);
SDL_COMPILE_TIME_ASSERT(net_golfer_count, CONFIG_GOLFER_COUNT == NET_GOLFER_COUNT);
SDL_COMPILE_TIME_ASSERT(golfer_name, CONFIG_GOLFER_NAME_SIZE == OS_PC_GOLFER_NAME_SIZE);
SDL_COMPILE_TIME_ASSERT(net_golfer_name, CONFIG_GOLFER_NAME_SIZE == NET_GOLFER_NAME_MAX + 1);
SDL_COMPILE_TIME_ASSERT(golfer_drive_max, CONFIG_GOLFER_DRIVE_MAX == OS_PC_GOLFER_DRIVE_MAX);
SDL_COMPILE_TIME_ASSERT(net_golfer_drive_max, CONFIG_GOLFER_DRIVE_MAX == NET_GOLFER_DRIVE_MAX);
SDL_COMPILE_TIME_ASSERT(golfer_drive_min, CONFIG_GOLFER_DRIVE_MIN == OS_PC_GOLFER_DRIVE_MIN);
SDL_COMPILE_TIME_ASSERT(net_golfer_drive_min, CONFIG_GOLFER_DRIVE_MIN == NET_GOLFER_DRIVE_MIN);

// A golfer of the settings as online play sends it, with its name cleaned
static void DescribeNetGolfer(const GolferConfig *golfer, NetGolfer *net) {
    char name[NET_NAME_SIZE];

    SDL_zerop(net);
    CleanNetName(golfer->name, name);
    SDL_strlcpy(net->name, name, sizeof(net->name));
    net->body = (uint8_t)SDL_clamp(golfer->body, 0, NET_GOLFER_BODY_COUNT - 1);
    net->isLefty = golfer->isLefty ? 1 : 0;
    net->clubs = (uint8_t)SDL_clamp(golfer->clubs, 0, NET_GOLFER_CLUBS_COUNT - 1);
    net->drive =
        (uint16_t)SDL_clamp(golfer->drive, CONFIG_GOLFER_DRIVE_MIN, CONFIG_GOLFER_DRIVE_MAX);
    net->launch = (int8_t)SDL_clamp(golfer->launch, -5, 5);
    net->spin = (int8_t)SDL_clamp(golfer->spin, -100, 100);
    net->lie = (int8_t)SDL_clamp(golfer->lie, -4, 4);
    net->mishit = (int8_t)SDL_clamp(golfer->mishit, -3, 4);
}

// Gives the game its Game Boy Color golfers, before it boots
static void UseGolfers(const NetGolfer golfers[NET_GOLFER_COUNT]) {
    for (int i = 0; i < NET_GOLFER_COUNT; i++) {
        OSPcGolfer golfer;

        SDL_zero(golfer);
        SDL_strlcpy(golfer.name, golfers[i].name, sizeof(golfer.name));
        golfer.body = golfers[i].body;
        golfer.isLefty = golfers[i].isLefty;
        golfer.templateSet = (s8)golfers[i].clubs;
        golfer.driveDistance = (s16)golfers[i].drive;
        golfer.extraPitch = golfers[i].launch;
        golfer.sideSpin = golfers[i].spin;
        golfer.lieRatingLevel = golfers[i].lie;
        golfer.mishitResistance = golfers[i].mishit;
        osPcSetGolfer(i, &golfer);
    }
}

static void UseGolfersOf(const Config *config) {
    NetGolfer golfers[NET_GOLFER_COUNT];

    for (int i = 0; i < NET_GOLFER_COUNT; i++) {
        DescribeNetGolfer(&config->golfers[i], &golfers[i]);
    }

    UseGolfers(golfers);
}

SDL_COMPILE_TIME_ASSERT(menu_golfer_count, MAIN_MENU_GOLFER_COUNT == CONFIG_GOLFER_COUNT);
SDL_COMPILE_TIME_ASSERT(menu_golfer_name, MAIN_MENU_GOLFER_NAME_SIZE == CONFIG_GOLFER_NAME_SIZE);
SDL_COMPILE_TIME_ASSERT(menu_golfer_min, MAIN_MENU_GOLFER_DRIVE_MIN == CONFIG_GOLFER_DRIVE_MIN);
SDL_COMPILE_TIME_ASSERT(menu_golfer_max, MAIN_MENU_GOLFER_DRIVE_MAX == CONFIG_GOLFER_DRIVE_MAX);

static void DescribeMenuGolfer(const GolferConfig *golfer, MainMenuGolfer *menu) {
    SDL_zerop(menu);
    SDL_strlcpy(menu->name, golfer->name, sizeof(menu->name));
    menu->body = golfer->body;
    menu->isLefty = golfer->isLefty;
    menu->clubs = golfer->clubs;
    menu->drive = golfer->drive;
    menu->launch = golfer->launch;
    menu->spin = golfer->spin;
    menu->lie = golfer->lie;
    menu->mishit = golfer->mishit;
}

// Fills the character creator with the settings' golfers, and the port's
// first ones for its reset
static void DescribeGolfers(void) {
    MainMenuGolfer golfers[MAIN_MENU_GOLFER_COUNT];
    MainMenuGolfer defaults[MAIN_MENU_GOLFER_COUNT];

    for (int i = 0; i < MAIN_MENU_GOLFER_COUNT; i++) {
        GolferConfig golfer;

        DescribeMenuGolfer(&f_Config.golfers[i], &golfers[i]);
        SetDefaultGolfer(i, &golfer);
        DescribeMenuGolfer(&golfer, &defaults[i]);
    }

    SetMainMenuGolfers(golfers, defaults);
}

// Keeps what the character creator holds in the settings, for the game to
// play with when it starts
static void KeepGolfers(void) {
    MainMenuGolfer golfers[MAIN_MENU_GOLFER_COUNT];

    GetMainMenuGolfers(golfers);
    for (int i = 0; i < MAIN_MENU_GOLFER_COUNT; i++) {
        GolferConfig *golfer = &f_Config.golfers[i];
        NetGolfer clean;

        SDL_strlcpy(golfer->name, golfers[i].name, sizeof(golfer->name));
        golfer->body = golfers[i].body;
        golfer->isLefty = golfers[i].isLefty;
        golfer->clubs = golfers[i].clubs;
        golfer->drive = golfers[i].drive;
        golfer->launch = golfers[i].launch;
        golfer->spin = golfers[i].spin;
        golfer->lie = golfers[i].lie;
        golfer->mishit = golfers[i].mishit;
        // Kept as the game will take it, within its limits, with no name a
        // golfer's first name
        DescribeNetGolfer(golfer, &clean);
        if (clean.name[0] == '\0') {
            GolferConfig first;

            SetDefaultGolfer(i, &first);
            SDL_strlcpy(clean.name, first.name, sizeof(clean.name));
        }

        SDL_strlcpy(golfer->name, clean.name, sizeof(golfer->name));
        golfer->body = clean.body;
        golfer->clubs = clean.clubs;
        golfer->drive = clean.drive;
        golfer->launch = clean.launch;
        golfer->spin = clean.spin;
        golfer->lie = clean.lie;
        golfer->mishit = clean.mishit;
    }

    f_AreMenuSettingsChanged = true;
    UseGolfersOf(&f_Config);
    DescribeGolfers();
    SDL_Log("Kept the character creator's golfers");
}

// Asks the game to unlock everything in its save, if the menu's Cheats
// page says to; never online, as every player's save must stay the same
static void TakeUnlockRequest(void) {
    if (TakeSettingsMenuUnlock() && !IsNetplayActive()) {
        SDL_Log("Unlocking everything in the save");
        osPcRequestGameAction(OS_PC_REQUEST_UNLOCK_EVERYTHING);
    }
}

static void DescribeSettings(const Config *config, MenuSettings *settings) {
    SDL_zerop(settings);
    settings->renderScale = config->renderScale;
    settings->renderHeight = config->renderHeight;
    settings->antialiasing = (int)config->antialiasing;
    settings->present = (int)config->present;
    settings->fit = (int)config->fit;
    settings->frameRate = config->frameRate;
    settings->aspect = (int)config->aspect;
    settings->groundGrain = (int)config->groundGrain;
    settings->isFullscreen = config->isFullscreen;
    if (f_Window != NULL) {
        settings->isFullscreen = (SDL_GetWindowFlags(f_Window) & SDL_WINDOW_FULLSCREEN) != 0;
    }

    settings->pausesWhenUnfocused = config->pausesWhenUnfocused;
    settings->volume = config->volume;
    settings->isAlwaysNight = config->isAlwaysNight;
    settings->hasClearSkies = config->hasClearSkies;
    settings->hasEasyShot = config->hasEasyShot;
    settings->hasTapIn = config->hasTapIn;
    settings->canSkipFlight = config->canSkipFlight;
    DescribeBindings(&config->bindings, &settings->bindings);
    for (int i = 0; i < PAD_STICK_PROFILE_MAX; i++) {
        const PadStickProfile *stick = &config->sticks[i];
        MenuStick *menu = &settings->sticks[i];

        SDL_strlcpy(menu->controller, stick->guid, sizeof(menu->controller));
        SDL_strlcpy(menu->name, stick->name, sizeof(menu->name));
        menu->shape.deadZone = stick->shape.deadZone;
        menu->shape.fullThrow = stick->shape.fullThrow;
        menu->shape.range = stick->shape.range;
        menu->shape.isOneToOne = stick->shape.isOneToOne;
        menu->readsDirectly = stick->readsDirectly;
    }
}

static void CaptureMouse(bool isCaptured);

static void OpenMenu(void) {
    MenuSettings current;

    CaptureMouse(false);
    DescribeSettings(&f_Config, &current);
    SetSettingsMenuEverythingUnlocked(osPcHasGameStatus(OS_PC_STATUS_EVERYTHING_UNLOCKED));
    OpenSettingsMenu(&current);
}

// The size of the settings menu's picture, at which its style is as
// large as on a 1080p display
#define MENU_PICTURE_WIDTH 1920
#define MENU_PICTURE_HEIGHT 1080
// Frames that the menu lays itself out in before its picture
#define MENU_PICTURE_FRAMES 4

// Draws the settings menu's Controls page offscreen and saves it as a PNG,
// for a look at it without a window; false if it can't
static bool SaveMenuPicture(const char *path, int state) {
    SDL_GPUTextureCreateInfo textureInfo;
    SDL_GPUTransferBufferCreateInfo bufferInfo;
    SDL_GPUTexture *texture;
    SDL_GPUTransferBuffer *buffer = NULL;
    bool isSaved = false;

    SDL_zero(textureInfo);
    textureInfo.type = SDL_GPU_TEXTURETYPE_2D;
    textureInfo.format = SETTINGS_MENU_OFFSCREEN_FORMAT;
    textureInfo.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    textureInfo.width = MENU_PICTURE_WIDTH;
    textureInfo.height = MENU_PICTURE_HEIGHT;
    textureInfo.layer_count_or_depth = 1;
    textureInfo.num_levels = 1;
    texture = SDL_CreateGPUTexture(f_Device, &textureInfo);
    if (texture == NULL || !InitSettingsMenu(NULL, f_Device)) {
        SDL_Log("Can't draw the menu offscreen: %s", SDL_GetError());
        SDL_ReleaseGPUTexture(f_Device, texture);
        return false;
    }

    {
        PadBindings defaults;
        MenuBindings menuDefaults;

        SetDefaultPadBindings(&defaults);
        DescribeBindings(&defaults, &menuDefaults);
        SetSettingsMenuDefaultBindings(&menuDefaults);
        SetSettingsMenuControllerCalls(&f_MenuControllerCalls);
    }

    OpenMenu();
    ShowSettingsMenuControls();
    SetSettingsMenuPictureState(state);
    for (int frame = 0; frame < MENU_PICTURE_FRAMES; frame++) {
        SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(f_Device);
        SDL_GPUColorTargetInfo target;
        SDL_GPURenderPass *pass;

        // A grey ground for the menu to dim
        SDL_zero(target);
        target.texture = texture;
        target.load_op = SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        target.clear_color = (SDL_FColor) {0.35f, 0.45f, 0.35f, 1.0f};
        pass = SDL_BeginGPURenderPass(commands, &target, 1, NULL);
        SDL_EndGPURenderPass(pass);
        DrawSettingsMenu(commands, texture, MENU_PICTURE_WIDTH, MENU_PICTURE_HEIGHT);
        if (frame + 1 == MENU_PICTURE_FRAMES) {
            SDL_GPUCopyPass *copy;
            SDL_GPUTextureRegion region;
            SDL_GPUTextureTransferInfo transfer;
            SDL_GPUFence *fence;

            SDL_zero(bufferInfo);
            bufferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
            bufferInfo.size = MENU_PICTURE_WIDTH * MENU_PICTURE_HEIGHT * 4;
            buffer = SDL_CreateGPUTransferBuffer(f_Device, &bufferInfo);
            copy = SDL_BeginGPUCopyPass(commands);
            SDL_zero(region);
            region.texture = texture;
            region.w = MENU_PICTURE_WIDTH;
            region.h = MENU_PICTURE_HEIGHT;
            region.d = 1;
            SDL_zero(transfer);
            transfer.transfer_buffer = buffer;
            SDL_DownloadFromGPUTexture(copy, &region, &transfer);
            SDL_EndGPUCopyPass(copy);
            fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
            (void)SDL_WaitForGPUFences(f_Device, true, &fence, 1);
            SDL_ReleaseGPUFence(f_Device, fence);
        }
        else {
            (void)SDL_SubmitGPUCommandBuffer(commands);
        }
    }

    if (buffer != NULL) {
        void *pixels = SDL_MapGPUTransferBuffer(f_Device, buffer, false);
        SDL_Surface *image = (pixels != NULL) ? SDL_CreateSurfaceFrom(
                                                    MENU_PICTURE_WIDTH,
                                                    MENU_PICTURE_HEIGHT,
                                                    SDL_PIXELFORMAT_ABGR8888,
                                                    pixels,
                                                    MENU_PICTURE_WIDTH * 4
                                                ) :
                                                NULL;

        isSaved = image != NULL && SDL_SavePNG(image, path);
        SDL_DestroySurface(image);
        if (pixels != NULL) {
            SDL_UnmapGPUTransferBuffer(f_Device, buffer);
        }

        SDL_ReleaseGPUTransferBuffer(f_Device, buffer);
    }

    SDL_Log(
        isSaved ? "Saved the menu's picture to %s" : "Can't save the menu's picture to %s",
        path
    );
    CloseSettingsMenu();
    ShutdownSettingsMenu();
    SDL_ReleaseGPUTexture(f_Device, texture);
    return isSaved;
}

// Whether a controller's button, just pressed, makes Back and Start
// together, which open the menu
static bool IsMenuChord(const SDL_GamepadButtonEvent *button) {
    SDL_Gamepad *gamepad = SDL_GetGamepadFromID(button->which);

    if (gamepad == NULL) {
        return false;
    }

    return (button->button == SDL_GAMEPAD_BUTTON_START &&
               SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_BACK)) ||
        (button->button == SDL_GAMEPAD_BUTTON_BACK &&
            SDL_GetGamepadButton(gamepad, SDL_GAMEPAD_BUTTON_START));
}

// Whether an event is the player's input, which goes to the menu alone
// while it's open
static bool IsPlayerInput(Uint32 type) {
    switch (type) {
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
        case SDL_EVENT_TEXT_INPUT:
        case SDL_EVENT_MOUSE_MOTION:
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_WHEEL:
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP:
        case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_MOTION:
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_CANCELED:
            return true;
        default:
            return false;
    }
}

static void HandleEvent(const SDL_Event *event) {
    // A controller's setup takes the controllers' input, and Escape, first
    if (HandlePadSetupEvent(event)) {
        return;
    }

    if (IsSettingsMenuOpen()) {
        HandleSettingsMenuEvent(event);
        if (IsPlayerInput(event->type)) {
            return;
        }
    }
    else if (IsMainMenuOpen()) {
        HandleMainMenuEvent(event);
        if (IsPlayerInput(event->type)) {
            return;
        }
    }

    switch (event->type) {
        case SDL_EVENT_QUIT:
            f_IsQuitting = true;
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            f_IsUnfocused = true;
            LiftTouchControls();
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
        case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
            FitTouchControls();
            break;
        case SDL_EVENT_FINGER_DOWN:
        case SDL_EVENT_FINGER_MOTION:
        case SDL_EVENT_FINGER_UP:
        case SDL_EVENT_FINGER_CANCELED:
            if (!IsTouchpad(event->tfinger.touchID)) {
                HandleTouchEvent(event);
            }
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            f_IsUnfocused = false;
            break;
        case SDL_EVENT_JOYSTICK_ADDED:
            ConnectJoystick(event->jdevice.which);
            break;
        case SDL_EVENT_JOYSTICK_REMOVED:
            DisconnectJoystick(event->jdevice.which);
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
            ConnectGamepad(event->gdevice.which);
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            DisconnectGamepad(event->gdevice.which);
            break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
            if (IsMenuChord(&event->gbutton)) {
                OpenMenu();
            }
            break;
        case SDL_EVENT_KEY_DOWN:
            if (!event->key.repeat && event->key.scancode == SDL_SCANCODE_F1) {
                OpenMenu();
                break;
            }

            HandleKeyEvent(event);
            if (!event->key.repeat &&
                (event->key.scancode == SDL_SCANCODE_F11 ||
                    (event->key.scancode == SDL_SCANCODE_RETURN &&
                        (event->key.mod & SDL_KMOD_ALT) != 0))) {
                ToggleFullscreen();
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
        case SDL_EVENT_MOUSE_WHEEL:
        case SDL_EVENT_MOUSE_MOTION:
            HandleMouseEvent(event);
            break;
        default:
            break;
    }
}

// Captures the mouse, hidden, for its aiming while the local player turns
// a shot's aim, with the window focused and no menu open, and lets it go
// otherwise
static bool f_IsMouseCaptured;

static void CaptureMouse(bool isCaptured) {
    if (isCaptured != f_IsMouseCaptured) {
        f_IsMouseCaptured = isCaptured;
        if (f_Window != NULL) {
            (void)SDL_SetWindowRelativeMouseMode(f_Window, isCaptured);
        }

        SetMouseAiming(isCaptured);
    }
}

static void ChooseMouseAiming(void) {
    const int localPort = IsNetplayActive() ? GetNetplayPlayerIndex() : 0;
    const bool isWanted = f_Window != NULL &&
        IsMouseAimingWanted() &&
        !f_IsUnfocused &&
        !IsSettingsMenuOpen() &&
        !IsMainMenuOpen() &&
        osPcHasGameStatus(OS_PC_STATUS_AIMING) &&
        osPcGetGolferPort() == localPort;

    CaptureMouse(isWanted);
}

// Handles the events that have come, and tells whether one asked to quit
static bool PollQuitEvents(void) {
    SDL_Event event;

    while (SDL_PollEvent(&event)) {
        HandleEvent(&event);
    }

    return f_IsQuitting;
}

// Logs the stalls that a retrace ends in a run in real time, for a
// player's report of a freeze
static void ReportStalls(Stalls stalls, long frameCount, long gameFrame) {
    if (stalls.hostNs != 0) {
        SDL_Log(
            "Stall: retrace %ld came %" SDL_PRIu64 " ms after the last, at game frame %ld",
            frameCount,
            stalls.hostNs / SDL_NS_PER_MS,
            gameFrame
        );
    }

    if (stalls.gameNs != 0) {
        SDL_Log(
            "Stall: game frame %ld came %" SDL_PRIu64 " ms after the last",
            gameFrame,
            stalls.gameNs / SDL_NS_PER_MS
        );
    }
}

// While another window has the focus, no retraces come, so the game and
// its music wait, and the window shows the last frame. A window that never
// had the focus, as under a display without a window manager, runs.
static void WaitWhileUnfocused(void) {
    SDL_Log("Paused at game frame %ld while another window has the focus", CountGameFrames());
    while (!f_IsQuitting && f_IsUnfocused) {
        SDL_Event event;

        if (SDL_WaitEventTimeout(&event, PAUSED_REDRAW_MS)) {
            HandleEvent(&event);
        }

        PresentShownFrame();
    }

    SDL_Log("Resumed at game frame %ld", CountGameFrames());
}

// Draws at the settings' size, samples and aspect from the next frame. The
// render targets go, their drawing kept in memory, and come again at the
// new size; the game, paused for the menu, has to finish first.
static void ResizeRenderer(bool isResized) {
    while (!PcWaitForIdleCpu(LOCKSTEP_SLICE_MS)) {
        SDL_Log("Waiting for the game to finish its frame");
    }

    SuspendRdpTargets();
    if (isResized) {
        const uint32_t height = RenderHeightFrom(
            f_Config.renderScale,
            f_Config.renderHeight,
            ScreenFitOf(f_Config.fit)
        );

        ResizeGpuBackend(height, SampleCountOf(f_Config.antialiasing));
        SDL_Log(
            "Drawing at %ux%u, %d sample(s) a pixel",
            GpuBackendScreenPixelWidth(),
            height,
            1 << (int)GpuBackendSampleCount()
        );
    }
    else {
        ResizeGpuBackend(GpuBackendRenderHeight(), GpuBackendSampleCount());
    }

    UseScreenAspect(f_Config.aspect);
    ResumeRdpTargets();
}

// Puts the settings that the menu changed into effect, where they can be
// while the program runs, and into the settings to save
static void ApplyMenuSettings(const MenuSettings *settings) {
    const bool isFullscreen = (SDL_GetWindowFlags(f_Window) & SDL_WINDOW_FULLSCREEN) != 0;
    const bool isResized = settings->renderScale != f_Config.renderScale ||
        settings->renderHeight != f_Config.renderHeight ||
        settings->antialiasing != (int)f_Config.antialiasing ||
        settings->fit != (int)f_Config.fit;
    const bool isWidened = isResized || settings->aspect != (int)f_Config.aspect;
    const bool isPresentChanged = settings->present != (int)f_Config.present;

    f_Config.renderScale = settings->renderScale;
    f_Config.renderHeight = settings->renderHeight;
    f_Config.antialiasing = (AntialiasingChoice)settings->antialiasing;
    f_Config.present = (PresentChoice)settings->present;
    f_Config.fit = (FitChoice)settings->fit;
    f_Config.aspect = (AspectChoice)settings->aspect;
    f_Config.isFullscreen = settings->isFullscreen;
    if (settings->isFullscreen != isFullscreen && !IS_ALWAYS_FULLSCREEN) {
        (void)SDL_SetWindowFullscreen(f_Window, settings->isFullscreen);
    }

    if (settings->frameRate != f_Config.frameRate) {
        f_Config.frameRate = settings->frameRate;
        ChooseFrameRateOf(f_Config.frameRate);
    }

    if (settings->groundGrain >= GRAIN_ORIGINAL && settings->groundGrain <= GRAIN_OFF) {
        f_Config.groundGrain = (GrainChoice)settings->groundGrain;
        osPcSetDrawOptions(DrawOptionsOf(&f_Config));
    }

    f_Config.pausesWhenUnfocused = settings->pausesWhenUnfocused;
    f_Config.volume = SDL_clamp(settings->volume, 0, CONFIG_VOLUME_MAX);
    f_Config.isAlwaysNight = settings->isAlwaysNight;
    f_Config.hasClearSkies = settings->hasClearSkies;
    f_Config.hasEasyShot = settings->hasEasyShot;
    f_Config.hasTapIn = settings->hasTapIn;
    f_Config.canSkipFlight = settings->canSkipFlight;
    // Online, every game plays by the host's, from the start
    if (!IsNetplayActive()) {
        osPcSetGameOptions(GameOptionsOf(&f_Config));
    }
    {
        PadBindings bindings = f_Config.bindings;

        SDL_memcpy(bindings.sources, settings->bindings.sources, sizeof(bindings.sources));
        bindings.stick.deadZone = settings->bindings.deadZone;
        bindings.stick.fullThrow = settings->bindings.fullThrow;
        bindings.stick.range = settings->bindings.range;
        bindings.slowStickPercent =
            SDL_clamp(settings->bindings.slowStickPercent, PAD_SLOW_STICK_MIN, PAD_SLOW_STICK_MAX);
        bindings.isMouseAiming = settings->bindings.isMouseAiming;
        bindings.mouseTurn =
            SDL_clamp(settings->bindings.mouseTurn, PAD_MOUSE_TURN_MIN, PAD_MOUSE_TURN_MAX);
        bindings.wheelHold =
            SDL_clamp(settings->bindings.wheelHold, PAD_WHEEL_HOLD_MIN, PAD_WHEEL_HOLD_MAX);
        if (IsStickShapeValid(&bindings.stick)) {
            f_Config.bindings = bindings;
            SetPadBindings(&f_Config.bindings);
        }
    }
    // A freed place starts again as the bindings' stick, as config.c's do
    for (int i = 0; i < PAD_STICK_PROFILE_MAX; i++) {
        const MenuStick *menu = &settings->sticks[i];
        PadStickProfile stick;

        SDL_zero(stick);
        SDL_strlcpy(stick.guid, menu->controller, sizeof(stick.guid));
        SDL_strlcpy(stick.name, menu->name, sizeof(stick.name));
        stick.shape =
            (stick.guid[0] != '\0') ? StickShapeOfMenu(&menu->shape) : f_Config.bindings.stick;
        stick.readsDirectly = stick.guid[0] != '\0' && menu->readsDirectly;
        if (IsStickShapeValid(&stick.shape)) {
            f_Config.sticks[i] = stick;
        }
    }

    SetStickProfiles(f_Config.sticks);
    SetAudioOutputVolume((float)f_Config.volume / (float)CONFIG_VOLUME_MAX);
    if (isPresentChanged) {
        SetPresenterMode(PresentModeOf(f_Config.present));
    }

    SetPresenterFit(ScreenFitOf(f_Config.fit));
    if (isWidened) {
        ResizeRenderer(isResized);
    }
}

// While the settings menu is open, no retraces come, so the game and its
// music wait, and the window shows the last frame under the menu. Closing
// it saves what changed, and keeps from the game the buttons still held.

// Saves the settings, if the menus changed them
static void StoreChangedSettings(void) {
    if (f_AreMenuSettingsChanged &&
        f_ConfigPath != NULL &&
        !StoreConfigFile(f_ConfigPath, &f_Config)) {
        SDL_Log("Can't save the settings to %s", f_ConfigPath);
    }

    f_AreMenuSettingsChanged = false;
}

// Runs a frame of the menus while the game waits or hasn't started: handles
// the events, draws, applies what the settings menu changed, and waits out
// the rest of the frame
static void RunMenuFrame(void) {
    const Uint64 start = SDL_GetTicksNS();
    const Uint64 period = SDL_NS_PER_SECOND / (Uint64)f_PresentRate;
    MenuSettings settings;
    SDL_Event event;
    Uint64 spent;

    while (SDL_PollEvent(&event)) {
        HandleEvent(&event);
    }

    PresentShownFrame();
    if (TakeSettingsMenuChanges(&settings)) {
        ApplyMenuSettings(&settings);
        f_AreMenuSettingsChanged = true;
    }

    TakeUnlockRequest();

    spent = SDL_GetTicksNS() - start;
    if (spent < period) {
        SDL_DelayPrecise(period - spent);
    }
}

// Quits, or quits to the main menu, as the settings menu asked as it closed
static void HandleSettingsMenuRequest(void) {
    switch (TakeSettingsMenuRequest()) {
        case SETTINGS_MENU_REQUEST_MAIN_MENU:
            SDL_Log(IsNetplayActive() ? "Leaving the online game" : "Quitting to the main menu");
            f_IsRestarting = true;
            f_IsQuitting = true;
            break;
        case SETTINGS_MENU_REQUEST_QUIT:
            f_IsQuitting = true;
            break;
        case SETTINGS_MENU_REQUEST_NONE:
            break;
    }
}

static void RunSettingsMenu(void) {
    SDL_Log("Paused at game frame %ld for the settings menu", CountGameFrames());
    while (!f_IsQuitting && IsSettingsMenuOpen()) {
        RunMenuFrame();
    }

    StoreChangedSettings();
    HandleSettingsMenuRequest();
    HoldBackHeldInputs();
    SDL_Log("Resumed at game frame %ld", CountGameFrames());
}

static bool PlayOnlineFromMenu(MainMenuChoice choice, const uint8_t *rom, size_t romSize);
static void DescribeGolfers(void);
static void KeepGolfers(void);
static bool ReturnToRoomFromMenu(const Options *options, const uint8_t *rom, size_t romSize);
static void DescribeOnlineSettings(MainMenuOnline *online);

// Whether the settings menu was open at the last ServeMenuWhilePlaying
static bool f_WasMenuOpen;

// Online, the settings menu opens over the game, which goes on: applies
// what it changes as it changes, and once it closes, saves the settings
// and does what it asked
static void ServeMenuWhilePlaying(void) {
    const bool isOpen = IsSettingsMenuOpen();
    MenuSettings settings;

    if (isOpen && !f_WasMenuOpen) {
        SDL_Log(
            "Opened the settings menu at game frame %ld; the online game goes on",
            CountGameFrames()
        );
    }

    if (TakeSettingsMenuChanges(&settings)) {
        ApplyMenuSettings(&settings);
        f_AreMenuSettingsChanged = true;
    }

    TakeUnlockRequest();

    if (!isOpen && f_WasMenuOpen) {
        StoreChangedSettings();
        HandleSettingsMenuRequest();
        HoldBackHeldInputs();
        SDL_Log("Closed the settings menu at game frame %ld", CountGameFrames());
    }

    f_WasMenuOpen = isOpen;
}

// Shows the main menu, before the game starts, until the player chooses to
// play, alone or online, or to quit; false to quit. Without ImGui, there's
// no menu, and the game starts.
static bool RunMainMenu(Options *options, const uint8_t *rom, size_t romSize) {
    char version[96];
    MainMenuOnline online;

    (void)SDL_snprintf(version, sizeof(version), "Version %s (%s)", g_PortVersion, g_PortRevision);
    CaptureMouse(false);
    OpenMainMenu(version);
    DescribeOnlineSettings(&online);
    SetMainMenuOnline(&online, MG64_DEFAULT_RELAY);
    DescribeGolfers();
    // After an online session, straight back to its room's lobby
    if (options->returnRoomCode != NULL) {
        if (ReturnToRoomFromMenu(options, rom, romSize)) {
            CloseMainMenu();
        }

        options->returnRoomCode = NULL;
        options->roomToken = 0;
    }

    while (!f_IsQuitting && IsMainMenuOpen()) {
        const MainMenuChoice choice = TakeMainMenuChoice();

        switch (choice) {
            case MAIN_MENU_CHOICE_SINGLE_PLAYER:
                SDL_Log("Playing alone, from the main menu");
                CloseMainMenu();
                break;
            case MAIN_MENU_CHOICE_SETTINGS:
                OpenMenu();
                break;
            case MAIN_MENU_CHOICE_QUIT:
                f_IsQuitting = true;
                break;
            case MAIN_MENU_CHOICE_HOST_ROOM:
            case MAIN_MENU_CHOICE_JOIN_ROOM:
            case MAIN_MENU_CHOICE_HOST_DIRECT:
            case MAIN_MENU_CHOICE_JOIN_DIRECT:
                if (PlayOnlineFromMenu(choice, rom, romSize)) {
                    CloseMainMenu();
                }

                break;
            case MAIN_MENU_CHOICE_GOLFERS_DONE:
                KeepGolfers();
                break;
            case MAIN_MENU_CHOICE_START_ONLINE:
            case MAIN_MENU_CHOICE_LEAVE_LOBBY:
            case MAIN_MENU_CHOICE_NONE:
                break;
        }

        if (IsMainMenuOpen()) {
            RunMenuFrame();
        }
    }

    CloseMainMenu();
    CloseSettingsMenu();
    (void)TakeSettingsMenuRequest();
    StoreChangedSettings();
    // The press that chose doesn't reach the game
    HoldBackHeldInputs();
    return !f_IsQuitting;
}

// Starts the program again, as it was started but for what plays a game
// at once, which brings back the main menu. On Unix, the program becomes
// the new one in place, so that what started it, such as a terminal or a
// debugger, sees one program until the player quits; elsewhere, it starts
// the new one, and ends.
static void RestartProgram(int argc, char **argv) {
    char **arguments = MakeRestartArguments(argc, argv);
    char token[17];

    if (arguments == NULL) {
        return;
    }

    // Coming back to the room, as the program starts with what it needs
    if (f_IsReturningToRoom) {
        const char *extra[] = {
            "--return-room",
            f_ReturnRoomCode,
            "--room-token",
            token,
            "--relay",
            f_SessionRelay,
            "--online-notice",
            f_OnlineEndText,
        };
        int count = 0;
        char **all;

        (void)SDL_snprintf(token, sizeof(token), "%016" SDL_PRIx64, f_ReturnRoomToken);
        while (arguments[count] != NULL) {
            count++;
        }

        all = SDL_malloc(sizeof(all[0]) * (size_t)(count + (int)SDL_arraysize(extra) + 1));
        if (all != NULL) {
            SDL_memcpy(all, arguments, sizeof(all[0]) * (size_t)count);
            for (size_t i = 0; i < SDL_arraysize(extra); i++) {
                all[count++] = (char *)extra[i];
            }

            all[count] = NULL;
            SDL_free(arguments);
            arguments = all;
        }
    }

    SDL_Log("Starting the program again");
    // The log file closes first, for the new program to take it
    StopLogFile();
#if defined(SDL_PLATFORM_UNIX) && !defined(SDL_PLATFORM_ANDROID)
    (void)fflush(NULL);
#    if defined(SDL_PLATFORM_LINUX)
    // The program's own file, wherever it was started from
    execv("/proc/self/exe", arguments);
#    endif
    execvp(arguments[0], arguments);
    // ultratypes.h takes errno's name for libultra's, so the reason is lost
    SDL_Log("Can't start the program again");
#else
    {
        SDL_Process *process = SDL_CreateProcess((const char *const *)arguments, false);

        if (process == NULL) {
            SDL_Log("Can't start the program again: %s", SDL_GetError());
        }
        else {
            SDL_DestroyProcess(process);
        }
    }
#endif

    SDL_free(arguments);
}

// Whether to show the main menu: not when the command line says what to
// play, online, from a script, or for a test
static bool IsMainMenuWanted(const Options *options) {
    return !options->isHeadless &&
        options->inputScriptPath == NULL &&
        options->frameLimit == 0 &&
        options->gameFrameLimit == 0 &&
        !options->isHosting &&
        options->joinAddress == NULL &&
        options->roomCode == NULL &&
        options->screenshotPath == NULL &&
        options->renderedScreenshotPath == NULL;
}

// Waits until the time end. Online, it hears from the others meanwhile, so
// that the host passes each player's controller on as it comes, rather
// than at its next retrace, and each game has the others' sooner.
static void WaitUntil(Uint64 end) {
    Uint64 now = SDL_GetTicksNS();

    while (IsNetplayActive() && now + SDL_NS_PER_MS < end) {
        WaitForNetplay((int)((end - now) / SDL_NS_PER_MS));
        now = SDL_GetTicksNS();
    }

    if (now < end) {
        SDL_DelayPrecise(end - now);
    }
}

// Shows frames at the chosen rate until the time end, the next retrace's,
// leaving the last present's wait to the retrace
static void PresentUntil(Uint64 end) {
    const Uint64 period = SDL_NS_PER_SECOND / (Uint64)f_PresentRate;
    Uint64 now = SDL_GetTicksNS();
    Uint64 next = now + period;

    while (next + (period / 2) < end && !f_IsQuitting) {
        SDL_Event event;

        WaitUntil(next);
        while (SDL_PollEvent(&event)) {
            HandleEvent(&event);
        }

        PresentShownFrame();
        next += period;
        now = SDL_GetTicksNS();
        if (now > next) {
            next = now;
        }
    }
}

// --- Online play ---

// The options' limits are online play's
SDL_COMPILE_TIME_ASSERT(netplay_port, OPTIONS_DEFAULT_PORT == NETPLAY_DEFAULT_PORT);
SDL_COMPILE_TIME_ASSERT(netplay_players, OPTIONS_PLAYER_MAX == NET_PLAYER_MAX);
SDL_COMPILE_TIME_ASSERT(netplay_delay, OPTIONS_INPUT_DELAY_MAX == NET_INPUT_DELAY_MAX);
SDL_COMPILE_TIME_ASSERT(netplay_auto_delay, OPTIONS_INPUT_DELAY_AUTO == NETPLAY_INPUT_DELAY_AUTO);

// How long the game waits for a player before the log says so, and before
// the player is told
#define NETPLAY_WAIT_LOG_MS 500
#define NETPLAY_WAIT_NOTICE_MS 1000

// A state check sends the whole state's hash and its parts'
SDL_COMPILE_TIME_ASSERT(netplay_hashes, 1 + STATE_PART_COUNT <= NET_STATE_HASH_MAX);

static long f_EndedGameFrames;
static long f_TestDesyncFrame = -1;

// Runs on the game's thread at the end of each of its frames, where nothing
// else changes its state: logs the state's hashes, and notes them for online
// play's checks
static void HandleGameFrameEnd(void) {
    const long frame = f_EndedGameFrames++;
    const bool isChecked = IsNetplayActive() && frame % NETPLAY_CHECK_FRAMES == 0;
    uint64_t hashes[1 + STATE_PART_COUNT];
    StateHash hash;
    int i;

    if (frame == f_TestDesyncFrame) {
        SDL_Log("Going out of step on purpose, at frame %ld", frame);
        SeedKmcRandom(GetKmcRandomState() + 1);
    }

    if (!IsStateLogOpen() && !isChecked) {
        return;
    }

    HashGameState(&hash);
    WriteStateLog(&hash);
    if (isChecked) {
        hashes[0] = hash.whole;
        for (i = 0; i < STATE_PART_COUNT; i++) {
            hashes[1 + i] = hash.parts[i];
        }

        NoteNetplayState(frame, hashes, 1 + STATE_PART_COUNT);
    }
}

// Notes why online play stopped, in the log, for the player to hear once
// the game stops: in the room's lobby, coming back to it, or else in a box
static void ShowOnlineProblem(const char *text) {
    SDL_Log("Online: %s", text);
    SDL_strlcpy(f_OnlineEndText, text, sizeof(f_OnlineEndText));
}

// Says which parts of the state differ, as the desync's bits give them: the
// first is the whole state's
// A player of the session as the others know them: their name and number,
// or their number alone
static void DescribeNetplayPlayer(int playerIndex, char *text, size_t size) {
    const char *name = GetNetplayPlayerName(playerIndex);

    if (name[0] != '\0') {
        (void)SDL_snprintf(text, size, "%s (player %d)", name, playerIndex + 1);
    }
    else {
        (void)SDL_snprintf(text, size, "Player %d", playerIndex + 1);
    }
}

static void ShowDesync(void) {
    char text[512];
    char parts[256] = "";
    long frame;
    int playerIndex;
    uint16_t differences;
    int i;
    char player[64];

    (void)GetNetplayDesync(&frame, &playerIndex, &differences);
    DescribeNetplayPlayer(playerIndex, player, sizeof(player));
    for (i = 0; i < STATE_PART_COUNT; i++) {
        if (differences & (1u << (1 + i))) {
            if (parts[0] != '\0') {
                SDL_strlcat(parts, ", ", sizeof(parts));
            }

            SDL_strlcat(parts, NameStatePart((StatePart)i), sizeof(parts));
        }
    }

    (void)SDL_snprintf(
        text,
        sizeof(text),
        "The online game went out of sync: by frame %ld, the game of %s no longer "
        "matched the host's (%s differed). The game has stopped.",
        frame,
        player,
        (parts[0] != '\0') ? parts : "its state"
    );
    ShowOnlineProblem(text);
}

static void TakeLocalNetPad(long frame, NetPad *pad) {
    OSContPad contPad;

    TakeFirstPortPad(frame, &contPad);
    // The game goes on under the settings menu, without the player's input
    if (IsSettingsMenuOpen()) {
        SDL_zero(contPad);
    }

    pad->buttons = contPad.button;
    pad->stickX = contPad.stick_x;
    pad->stickY = contPad.stick_y;
}

static bool ReadNetplayPad(long frame, int port, OSContPad *pad) {
    NetPad netPad;

    if (!GetNetplayPad(frame, port, &netPad)) {
        return false;
    }

    SDL_zerop(pad);
    pad->button = netPad.buttons;
    pad->stick_x = netPad.stickX;
    pad->stick_y = netPad.stickY;
    return true;
}

// Holds the next retrace until every player's controller for the game's
// next frame has come, showing the last frame meanwhile. Gives false if the
// game has to stop: if it's told to quit, or a player it waits for has left.
// Says over the game whom it waits for, how long it has, and how to leave
static void ShowWaitNotice(int playerIndex, long seconds) {
    char player[64];
    char notice[160];

    DescribeNetplayPlayer(playerIndex, player, sizeof(player));
    (void)SDL_snprintf(
        notice,
        sizeof(notice),
        "Waiting for %s... %ld s\nF1, or Back and Start, opens the menu to leave",
        player,
        seconds
    );
    SetMenuNotice(notice);
}

// Whether the last AwaitNetplayFrame had to wait for another player
static bool f_HasNetplayWaited;

// The waits for the others over a stretch of frames with the same player
// taking their turn, or none, which the log tells of as the stretch ends:
// in golf mode, the player taking their turn should hardly wait
typedef struct NetplayStretch {
    int golferPort; // -1 for none
    long firstFrame;
    int waitCount;
    Uint64 waitNs;
    Uint64 longestWaitNs;
} NetplayStretch;

static NetplayStretch f_NetplayStretch = {.golferPort = -1};

static void EndNetplayStretch(long frame, int golferPort) {
    const NetplayStretch *stretch = &f_NetplayStretch;

    if (frame > stretch->firstFrame) {
        SDL_Log(
            "Online: frames %ld to %ld, %s: waited %" SDL_PRIu64
            " ms in %d waits, the longest %" SDL_PRIu64 " ms",
            stretch->firstFrame,
            frame - 1,
            (stretch->golferPort < 0)                            ? "between turns" :
                (stretch->golferPort == GetNetplayPlayerIndex()) ? "taking a turn" :
                                                                   "watching",
            stretch->waitNs / SDL_NS_PER_MS,
            stretch->waitCount,
            stretch->longestWaitNs / SDL_NS_PER_MS
        );
    }

    SDL_zero(f_NetplayStretch);
    f_NetplayStretch.golferPort = golferPort;
    f_NetplayStretch.firstFrame = frame;
}

static void NoteNetplayWait(Uint64 waitNs) {
    f_NetplayStretch.waitCount++;
    f_NetplayStretch.waitNs += waitNs;
    f_NetplayStretch.longestWaitNs = SDL_max(f_NetplayStretch.longestWaitNs, waitNs);
}

static bool AwaitNetplayFrame(void) {
    const long frame = CountGameFrames();
    const int golferPort = osPcGetGolferPort();
    const Uint64 called = SDL_GetTicksNS();
    const Uint64 presentPeriod = SDL_NS_PER_SECOND / (Uint64)SDL_max(f_PresentRate, 1);
    Uint64 start = 0;
    Uint64 lastPresent = 0;
    bool isWaitLogged = false;
    bool isNoticeShown = false;
    long noticeSeconds = 0;

    // Online players play on the ports of their places, so the port of the
    // player taking their turn is that player's place
    SetNetplayGolfer(golferPort);
    if (golferPort != f_NetplayStretch.golferPort) {
        EndNetplayStretch(frame, golferPort);
    }

    f_HasNetplayWaited = false;
    while (true) {
        Uint64 now;

        switch (PrepareNetplayFrame(frame, TakeLocalNetPad)) {
            case NETPLAY_FRAME_READY:
                if (f_HasNetplayWaited) {
                    NoteNetplayWait(SDL_GetTicksNS() - called);
                }

                if (isNoticeShown) {
                    SetMenuNotice(NULL);
                }

                if (isWaitLogged) {
                    SDL_Log(
                        "Online: went on after %" SDL_PRIu64 " ms",
                        (SDL_GetTicksNS() - start) / SDL_NS_PER_MS
                    );
                }

                return true;
            case NETPLAY_FRAME_LOST: {
                char text[160];
                char player[64];

                SetMenuNotice(NULL);
                if (HasNetplayLostRelay()) {
                    SDL_strlcpy(
                        text,
                        "The connection to the relay server was lost, so the online game can't go "
                        "on.",
                        sizeof(text)
                    );
                }
                else {
                    DescribeNetplayPlayer(FindMissingNetplayPlayer(frame), player, sizeof(player));
                    (void)SDL_snprintf(
                        text,
                        sizeof(text),
                        "%s has left the online game, so it can't go on.",
                        player
                    );
                }
                ShowOnlineProblem(text);
                return false;
            }
            case NETPLAY_FRAME_DESYNCED:
                SetMenuNotice(NULL);
                ShowDesync();
                return false;
            case NETPLAY_FRAME_WAITING:
                f_HasNetplayWaited = true;
                break;
        }

        now = SDL_GetTicksNS();
        if (start == 0) {
            start = now;
            lastPresent = now;
        }
        else if (!isWaitLogged && now - start > NETPLAY_WAIT_LOG_MS * SDL_NS_PER_MS) {
            SDL_Log(
                "Online: waiting for player %d at frame %ld",
                FindMissingNetplayPlayer(frame) + 1,
                frame
            );
            isWaitLogged = true;
        }

        // A wait that the player would notice says who for, and how to
        // leave, every second
        if (start != 0 && now - start >= NETPLAY_WAIT_NOTICE_MS * SDL_NS_PER_MS) {
            const long seconds = (long)((now - start) / SDL_NS_PER_SECOND);

            if (!isNoticeShown || seconds != noticeSeconds) {
                ShowWaitNotice(FindMissingNetplayPlayer(frame), seconds);
                isNoticeShown = true;
                noticeSeconds = seconds;
            }
        }

        if (f_Window != NULL && now - lastPresent >= presentPeriod) {
            PresentShownFrame();
            lastPresent = now;
        }

        WaitForNetplay(1);
        // The settings menu works while the game waits, to leave it
        if (!PollQuitEvents()) {
            ServeMenuWhilePlaying();
        }

        if (f_IsQuitting) {
            SetMenuNotice(NULL);
            return false;
        }
    }
}

// What tells one build of the port from another, which must match online,
// as the game's code might differ: the code's hash, so that builds of the
// same code from different commits, or on different machines, play together
static uint32_t ChecksumBuild(void) {
    return SDL_crc32(0, g_PortCodeHash, SDL_strlen(g_PortCodeHash));
}

// The sizes and limits that the menu and the settings share with online play
SDL_COMPILE_TIME_ASSERT(menu_address, MAIN_MENU_ADDRESS_SIZE == CONFIG_ADDRESS_SIZE);
SDL_COMPILE_TIME_ASSERT(menu_code, MAIN_MENU_CODE_SIZE == RELAY_CODE_LENGTH + 1);
SDL_COMPILE_TIME_ASSERT(menu_players, MAIN_MENU_PLAYER_MAX == NET_PLAYER_MAX);
SDL_COMPILE_TIME_ASSERT(menu_name, MAIN_MENU_NAME_SIZE == NET_NAME_SIZE);
SDL_COMPILE_TIME_ASSERT(config_name, CONFIG_NAME_SIZE == NET_NAME_SIZE);
SDL_COMPILE_TIME_ASSERT(config_delay, CONFIG_INPUT_DELAY_MAX == NET_INPUT_DELAY_MAX);
SDL_COMPILE_TIME_ASSERT(config_port, CONFIG_DEFAULT_PORT == NETPLAY_DEFAULT_PORT);
SDL_COMPILE_TIME_ASSERT(menu_port, MAIN_MENU_DEFAULT_PORT == NETPLAY_DEFAULT_PORT);
SDL_COMPILE_TIME_ASSERT(relay_port, RELAY_DEFAULT_PORT == NETPLAY_DEFAULT_PORT);

// The room's code shown in the window's title, or empty
static char f_TitleRoomCode[RELAY_CODE_LENGTH + 1];

// Shows the room's code for the host to give the others: in the window's
// title, while the window waits, and on the clipboard, to paste into a chat
static void ShowRoomCode(const char *code) {
    char title[64];

    SDL_strlcpy(f_TitleRoomCode, code, sizeof(f_TitleRoomCode));
    (void)SDL_snprintf(title, sizeof(title), "%s - room code %s (copied)", WINDOW_TITLE, code);
    if (f_Window != NULL) {
        (void)SDL_SetWindowTitle(f_Window, title);
    }

    (void)SDL_SetClipboardText(code);
}

// Shows why online play can't start in a box: started from a shortcut,
// the player sees no log
static void ShowOnlineStartProblemBox(const char *problem) {
    if (f_Window != NULL) {
        (void)SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, WINDOW_TITLE, problem, f_Window);
    }
}

static void ShowOnlineStartProblem(const char *problem) {
    SDL_Log("Online: %s", problem);
    ShowOnlineStartProblemBox(problem);
}

// Started from the command line, the session waits with no menu, and the
// room's code shows in the title
static NetplayWaitAnswer WaitOnCommandLine(const NetplayLobby *lobby) {
    if (lobby->roomCode[0] != '\0' && SDL_strcmp(lobby->roomCode, f_TitleRoomCode) != 0) {
        ShowRoomCode(lobby->roomCode);
    }

    return PollQuitEvents() ? NETPLAY_WAIT_STOP : NETPLAY_WAIT_ON;
}

// Waits for the session to start, as the wait says; then the game plays
// the session's controllers, from the host's save, which the host reads
// here. A guest's own save stays as it was. Gives false if it can't, with
// GetNetplayProblem saying why, unless the wait stopped it.
static bool StartSession(NetplayOptions *netplay, NetplayWait wait) {
    // Coming back to a room, the game may be its host
    const bool mayHost =
        (netplay->joinAddress == NULL && netplay->roomCode == NULL) || netplay->roomToken != 0;
    size_t saveSize = 0;
    void *save = NULL;
    const uint8_t *sharedSave;
    uint32_t sharedSize;
    bool isStarted;

    if (mayHost) {
        save = ReadSaveMemoryFile(PC_SRAM_SIZE, &saveSize);
        netplay->save = save;
        netplay->saveSize = (uint32_t)saveSize;
        SDL_Log("Online: sharing %s", (save != NULL) ? "this game's save" : "no save");
    }

    netplay->gameOptions = GameOptionsOf(&f_Config);
    for (int i = 0; i < NET_GOLFER_COUNT; i++) {
        DescribeNetGolfer(&f_Config.golfers[i], &netplay->golfers[i]);
    }

    isStarted = StartNetplay(netplay, wait);
    SDL_free(save);
    netplay->save = NULL;
    if (!isStarted) {
        return false;
    }

    f_SessionRelay = netplay->relayAddress;
    if (GetNetplayPlayerIndex() != 0) {
        SetSaveMemoryPath(NULL);
        SDL_Log("Online: playing on the host's save; this game's own save stays as it was");
    }

    osPcSetGameOptions(GetNetplayGameOptions());
    // Straight to the character select, with everyone
    osPcSetMenuSkip(GetNetplayPlayerCount());
    {
        NetGolfer golfers[NET_GOLFER_COUNT];

        GetNetplayGolfers(golfers);
        UseGolfers(golfers);
    }

    SDL_Log("Online: playing by the host's enhancements, 0x%" SDL_PRIx32, GetNetplayGameOptions());
    sharedSave = GetNetplaySave(&sharedSize);
    UseSaveMemoryImage(sharedSave, sharedSize);
    ShareControllers(
        (u8)((1u << GetNetplayPlayerCount()) - 1),
        GetNetplayPlayerIndex(),
        ReadNetplayPad
    );
    return true;
}

// Hosts or joins as the command line says, if it does, and waits for every
// player. Gives false if it can't.
static bool StartOnlinePlay(const Options *options, const uint8_t *rom, size_t romSize) {
    const bool isRelayed = options->isRoomHosted || options->roomCode != NULL;
    char roomCode[RELAY_CODE_LENGTH + 1];
    NetplayOptions netplay = {
        .joinAddress = options->joinAddress,
        .port = (uint16_t)options->hostPort,
        .playerCount = options->playerCount,
        .inputDelay = options->inputDelay,
        .isGolfMode = options->isGolfMode,
        .romChecksum = ComputeRomChecksum(rom, romSize),
        .buildChecksum = ChecksumBuild(),
        .waitMs = NETPLAY_WAIT_MS,
        .playerName = (options->playerName != NULL) ? options->playerName : f_Config.playerName,
    };
    bool isStarted;

    if (!options->isHosting &&
        options->joinAddress == NULL &&
        options->roomCode == NULL &&
        options->returnRoomCode == NULL) {
        return true;
    }

    // Coming back to the room as the program restarted, which the menu does
    // for a window
    if (options->returnRoomCode != NULL) {
        netplay.relayAddress =
            (options->relayAddress != NULL) ? options->relayAddress : MG64_DEFAULT_RELAY;
        if (!NormalizeRelayCode(options->returnRoomCode, roomCode) ||
            netplay.relayAddress[0] == '\0') {
            ShowOnlineStartProblem("Can't come back to the room: its code or relay is missing.");
            return false;
        }

        netplay.roomCode = roomCode;
        netplay.roomToken = options->roomToken;
        if (options->onlineNotice != NULL) {
            SDL_Log("Online: %s", options->onlineNotice);
        }
    }

    if (isRelayed) {
        netplay.relayAddress =
            (options->relayAddress != NULL) ? options->relayAddress : MG64_DEFAULT_RELAY;
        if (netplay.relayAddress[0] == '\0') {
            ShowOnlineStartProblem(
                "This build has no relay server. Give one with --relay ADDRESS."
            );
            return false;
        }
    }

    if (options->roomCode != NULL) {
        if (!NormalizeRelayCode(options->roomCode, roomCode)) {
            char problem[128];

            (void)SDL_snprintf(
                problem,
                sizeof(problem),
                "%s isn't a room code. A code is %d letters, such as BCDFG.",
                options->roomCode,
                RELAY_CODE_LENGTH
            );
            ShowOnlineStartProblem(problem);
            return false;
        }

        netplay.roomCode = roomCode;
    }

    isStarted = StartSession(&netplay, WaitOnCommandLine);
    // The title may show a room's code, which is gone or no longer needed
    f_TitleRoomCode[0] = '\0';
    if (f_Window != NULL) {
        (void)SDL_SetWindowTitle(f_Window, WINDOW_TITLE);
    }

    // Netplay has logged its problem
    if (!isStarted && GetNetplayProblem() != NULL) {
        ShowOnlineStartProblemBox(GetNetplayProblem());
    }

    return isStarted;
}

// --- Online play from the menu ---

// The lobby that the menu shows, but for what the session tells
static MainMenuLobby f_Lobby;

static void DescribeOnlineSettings(MainMenuOnline *online) {
    SDL_zerop(online);
    SDL_strlcpy(online->playerName, f_Config.playerName, sizeof(online->playerName));
    SDL_strlcpy(online->relayAddress, f_Config.relayAddress, sizeof(online->relayAddress));
    SDL_strlcpy(online->directAddress, f_Config.directAddress, sizeof(online->directAddress));
    online->directPort = f_Config.directPort;
    online->isInputDelayAuto = f_Config.isInputDelayAuto;
    online->inputDelay = f_Config.inputDelay;
    online->isGolfMode = f_Config.isGolfMode;
}

// Keeps what the Multiplayer page holds in the settings, for next time
static void KeepOnlineSettings(const MainMenuOnline *online) {
    const int inputDelay = SDL_clamp(online->inputDelay, 0, CONFIG_INPUT_DELAY_MAX);
    char name[NET_NAME_SIZE];

    // Kept as the others will see it
    CleanNetName(online->playerName, name);
    if (SDL_strcmp(name, f_Config.playerName) != 0 ||
        SDL_strcmp(online->relayAddress, f_Config.relayAddress) != 0 ||
        SDL_strcmp(online->directAddress, f_Config.directAddress) != 0 ||
        online->directPort != f_Config.directPort ||
        online->isInputDelayAuto != f_Config.isInputDelayAuto ||
        inputDelay != f_Config.inputDelay ||
        online->isGolfMode != f_Config.isGolfMode) {
        SDL_strlcpy(f_Config.playerName, name, sizeof(f_Config.playerName));
        SDL_strlcpy(f_Config.relayAddress, online->relayAddress, sizeof(f_Config.relayAddress));
        SDL_strlcpy(f_Config.directAddress, online->directAddress, sizeof(f_Config.directAddress));
        f_Config.directPort = online->directPort;
        f_Config.isInputDelayAuto = online->isInputDelayAuto;
        f_Config.inputDelay = inputDelay;
        f_Config.isGolfMode = online->isGolfMode;
        f_AreMenuSettingsChanged = true;
    }
}

// Shows the lobby while the session gathers, a frame at a time, and starts
// or leaves it as the player chooses
static NetplayWaitAnswer WaitInLobby(const NetplayLobby *lobby) {
    // Coming back to a room, the relay says whether this game hosts
    f_Lobby.isHost = lobby->isHost;
    f_Lobby.isReturning = lobby->isReturning;
    f_Lobby.isWaitingForHost = lobby->isWaitingForHost;
    f_Lobby.isOpen = lobby->isOpen;
    f_Lobby.playerCount = lobby->playerCount;
    f_Lobby.playerIndex = lobby->playerIndex;
    f_Lobby.inputDelay = lobby->inputDelay;
    SDL_memcpy(f_Lobby.roundTrips, lobby->roundTrips, sizeof(f_Lobby.roundTrips));
    SDL_memcpy(f_Lobby.names, lobby->names, sizeof(f_Lobby.names));
    if (lobby->roomCode[0] != '\0') {
        SDL_strlcpy(f_Lobby.roomCode, lobby->roomCode, sizeof(f_Lobby.roomCode));
    }

    ShowMainMenuLobby(&f_Lobby);
    RunMenuFrame();
    if (f_IsQuitting) {
        return NETPLAY_WAIT_STOP;
    }

    switch (TakeMainMenuChoice()) {
        case MAIN_MENU_CHOICE_START_ONLINE:
            SDL_Log("Online: the host starts the game");
            return NETPLAY_WAIT_START;
        case MAIN_MENU_CHOICE_LEAVE_LOBBY:
            SDL_Log("Online: left the lobby");
            return NETPLAY_WAIT_STOP;
        default:
            return NETPLAY_WAIT_ON;
    }
}

// Hosts or joins as the Multiplayer page chose, and shows the lobby until
// the session starts; false, with the menu saying why, if it doesn't
static bool PlayOnlineFromMenu(MainMenuChoice choice, const uint8_t *rom, size_t romSize) {
    char roomCode[RELAY_CODE_LENGTH + 1];
    MainMenuOnline online;
    NetplayOptions netplay = {
        .port = NETPLAY_DEFAULT_PORT,
        .playerCount = NET_PLAYER_MAX,
        .isStartChosen = true,
        .romChecksum = ComputeRomChecksum(rom, romSize),
        .buildChecksum = ChecksumBuild(),
    };
    const char *relay;

    GetMainMenuOnline(&online);
    KeepOnlineSettings(&online);
    relay = (online.relayAddress[0] != '\0') ? online.relayAddress : MG64_DEFAULT_RELAY;
    netplay.playerName = f_Config.playerName;
    netplay.inputDelay = f_Config.isInputDelayAuto ? NETPLAY_INPUT_DELAY_AUTO : f_Config.inputDelay;
    netplay.isGolfMode = f_Config.isGolfMode;
    netplay.port = (uint16_t)f_Config.directPort;
    SDL_zero(f_Lobby);
    f_Lobby.isHost = choice == MAIN_MENU_CHOICE_HOST_ROOM || choice == MAIN_MENU_CHOICE_HOST_DIRECT;
    f_Lobby.isRelayed =
        choice == MAIN_MENU_CHOICE_HOST_ROOM || choice == MAIN_MENU_CHOICE_JOIN_ROOM;
    f_Lobby.port = f_Config.directPort;
    f_Lobby.isInputDelayAuto = f_Config.isInputDelayAuto;
    f_Lobby.isGolfMode = f_Config.isGolfMode;
    if (f_Lobby.isHost) {
        f_Lobby.playerCount = 1;
    }

    if (f_Lobby.isRelayed) {
        if (relay[0] == '\0') {
            LeaveMainMenuLobby("Type a relay server's address.");
            return false;
        }

        netplay.relayAddress = relay;
        SDL_strlcpy(f_Lobby.where, relay, sizeof(f_Lobby.where));
    }

    if (choice == MAIN_MENU_CHOICE_JOIN_ROOM) {
        if (!NormalizeRelayCode(online.roomCode, roomCode)) {
            LeaveMainMenuLobby(
                "That isn't a room code. A code is 5 letters, with no vowels, such as BCDFG."
            );
            return false;
        }

        netplay.roomCode = roomCode;
        SDL_strlcpy(f_Lobby.roomCode, roomCode, sizeof(f_Lobby.roomCode));
    }
    else if (choice == MAIN_MENU_CHOICE_JOIN_DIRECT) {
        netplay.joinAddress = f_Config.directAddress;
        SDL_strlcpy(f_Lobby.where, f_Config.directAddress, sizeof(f_Lobby.where));
    }

    SDL_Log("Online: from the main menu");
    if (StartSession(&netplay, WaitInLobby)) {
        return true;
    }

    // Stopped by the player, the session has no problem to tell
    LeaveMainMenuLobby(f_IsQuitting ? NULL : GetNetplayProblem());
    return false;
}

// After a session through a relay ended, comes back to its room, as the
// host or a guest, as the relay says, and shows the lobby, saying why the
// session ended, until the next starts; false, with the menu saying why,
// if it doesn't
static bool ReturnToRoomFromMenu(const Options *options, const uint8_t *rom, size_t romSize) {
    char roomCode[RELAY_CODE_LENGTH + 1];
    NetplayOptions netplay = {
        .playerCount = NET_PLAYER_MAX,
        .isStartChosen = true,
        .romChecksum = ComputeRomChecksum(rom, romSize),
        .buildChecksum = ChecksumBuild(),
        .playerName = f_Config.playerName,
        .inputDelay = f_Config.isInputDelayAuto ? NETPLAY_INPUT_DELAY_AUTO : f_Config.inputDelay,
        .isGolfMode = f_Config.isGolfMode,
        .roomToken = options->roomToken,
    };

    netplay.relayAddress = (options->relayAddress != NULL) ? options->relayAddress :
        (f_Config.relayAddress[0] != '\0')                 ? f_Config.relayAddress :
                                                             MG64_DEFAULT_RELAY;
    SDL_zero(f_Lobby);
    f_Lobby.isRelayed = true;
    f_Lobby.isReturning = true;
    f_Lobby.isInputDelayAuto = f_Config.isInputDelayAuto;
    f_Lobby.isGolfMode = f_Config.isGolfMode;
    SDL_strlcpy(f_Lobby.where, netplay.relayAddress, sizeof(f_Lobby.where));
    if (options->onlineNotice != NULL) {
        SDL_strlcpy(f_Lobby.notice, options->onlineNotice, sizeof(f_Lobby.notice));
    }

    if (!NormalizeRelayCode(options->returnRoomCode, roomCode) || netplay.relayAddress[0] == '\0') {
        LeaveMainMenuLobby("Can't come back to the room: its code or relay is missing.");
        return false;
    }

    netplay.roomCode = roomCode;
    SDL_strlcpy(f_Lobby.roomCode, roomCode, sizeof(f_Lobby.roomCode));
    SDL_Log("Online: coming back to room %s from the main menu", roomCode);
    if (StartSession(&netplay, WaitInLobby)) {
        return true;
    }

    LeaveMainMenuLobby(f_IsQuitting ? NULL : GetNetplayProblem());
    return false;
}

// Raises the retraces at their own pace, whatever the display's rate. After
// a stall the clock starts afresh rather than rush the game to catch up.
// Every retrace finds the game done with the one before: in lockstep, each
// waits for the game to finish with it, and the next follows at once; in
// real time, each waits, if it must, for the game to finish with the one
// before. Then the threads that share the C library's random numbers, as
// the game's and the hole builder's do, take them in the same order on
// every host, and what the game computes doesn't depend on the clock, which
// only its debugging meters read. So a run in real time plays out as the
// same input does headless, or on another machine, which online play needs.
// A host too slow for the game slows it down, rather than skip its frames.
// A run in real time logs its stalls, and pauses, if the settings say so,
// while the window is unfocused. Returns the retraces raised.
static long RunRetraces(long frameLimit, long gameFrameLimit, bool isLockstep) {
    const Uint64 period = SDL_NS_PER_SECOND / RETRACES_PER_SECOND;
    Uint64 next = SDL_GetTicksNS();
    long frameCount = 0;
    StallWatch stallWatch;

    // The game boots to its first wait before the first retrace, so that it
    // sees that retrace however long the host takes to get to it
    (void)AwaitGameInLockstep(LOCKSTEP_BOOT, PollQuitEvents);

    StartStallWatch(&stallWatch, next, CountGameFrames());

    while (!f_IsQuitting &&
        (frameLimit == 0 || frameCount < frameLimit) &&
        (gameFrameLimit == 0 || CountGameFrames() < gameFrameLimit)) {
        SDL_Event event;
        Uint64 now;
        long gameFrame;

        while (SDL_PollEvent(&event)) {
            HandleEvent(&event);
        }

        // Before a menu's turn, which lets the mouse go
        ChooseMouseAiming();
        if (IsNetplayActive()) {
            ServeMenuWhilePlaying();
        }
        else if (!isLockstep && IsSettingsMenuOpen()) {
            RunSettingsMenu();
            next = SDL_GetTicksNS();
            StartStallWatch(&stallWatch, next, CountGameFrames());
            continue;
        }

        if (!isLockstep && f_IsUnfocused && f_Config.pausesWhenUnfocused && !IsNetplayActive()) {
            WaitWhileUnfocused();
            next = SDL_GetTicksNS();
            StartStallWatch(&stallWatch, next, CountGameFrames());
            continue;
        }

        UpdateControllers();

        if (!isLockstep && !AwaitGameInLockstep(frameCount - 1, PollQuitEvents)) {
            break;
        }

        if (IsNetplayActive() && !AwaitNetplayFrame()) {
            // Once the online game ends, a window goes back to the room's
            // lobby, through a relay, telling why; or else to the main menu,
            // after a box says why; unless the player quit
            // A test, headless, says how to come back, rather than restart;
            // its log is the terminal's alone, not the log file
            if (f_IsHeadless &&
                f_SessionRelay != NULL &&
                GetNetplayRoom(f_ReturnRoomCode, &f_ReturnRoomToken)) {
                SetNetplayReturning(true);
                SDL_Log(
                    "Online: to come back: --return-room %s --room-token %016" SDL_PRIx64,
                    f_ReturnRoomCode,
                    f_ReturnRoomToken
                );
            }

            if (!f_IsHeadless && !f_IsQuitting) {
                f_IsRestarting = true;
                f_IsReturningToRoom =
                    f_SessionRelay != NULL && GetNetplayRoom(f_ReturnRoomCode, &f_ReturnRoomToken);
                if (f_IsReturningToRoom) {
                    SDL_Log("Going back to room %s", f_ReturnRoomCode);
                    SetNetplayReturning(true);
                }
                else {
                    if (f_Window != NULL && f_OnlineEndText[0] != '\0') {
                        (void)SDL_ShowSimpleMessageBox(
                            SDL_MESSAGEBOX_ERROR,
                            WINDOW_TITLE,
                            f_OnlineEndText,
                            f_Window
                        );
                    }

                    SDL_Log("Going back to the main menu");
                }
            }

            break;
        }

        // Watching another's turn in golf mode, the game plays as that
        // player's frames come, a trip behind, and needn't catch up with its
        // own pace after a wait: nobody waits for it, and catching up would
        // only run into the next wait
        if (!isLockstep && f_HasNetplayWaited && IsNetplayWatching()) {
            next = SDL_GetTicksNS();
        }

        f_ShownFramebuffer = PcRaiseRetrace();
        if (isLockstep) {
            (void)AwaitGameInLockstep(frameCount, PollQuitEvents);
        }

        NoteShownFrame(f_ShownFramebuffer, SDL_GetTicksNS());
        if (f_Window != NULL) {
            PresentShownFrame();
        }

        frameCount++;
        if (isLockstep) {
            continue;
        }

        now = SDL_GetTicksNS();
        gameFrame = CountGameFrames();
        ReportStalls(WatchRetrace(&stallWatch, now, gameFrame), frameCount, gameFrame);
        next += period;
        // Faster than the retraces, the frames between them show on their own
        // pace until the next
        if (f_Window != NULL && f_PresentRate > RETRACES_PER_SECOND) {
            PresentUntil(next);
            now = SDL_GetTicksNS();
        }

        if (now < next) {
            WaitUntil(next);
        }
        else if (now - next > period * MAX_LATE_RETRACES) {
            next = now;
        }
    }

    return frameCount;
}

// --- Ending ---

static bool IsVideoDriver(const char *name) {
    const char *driver = SDL_GetCurrentVideoDriver();

    return driver != NULL && SDL_strcmp(driver, name) == 0;
}

// Remembers in the settings file where the player left the window: its
// size and place when it's neither fullscreen, maximized nor minimized,
// and whether it's fullscreen when the player changed that. A size left
// at the default stays the default.
static void RememberWindow(void) {
    const SDL_WindowFlags states =
        SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED;
    const int limit = CONFIG_WINDOW_POSITION_LIMIT;
    Config window = f_Config;
    SDL_WindowFlags flags;
    bool isFullscreen;
    int width;
    int height;
    int x;
    int y;

    if (f_Window == NULL || f_ConfigPath == NULL) {
        return;
    }

    flags = SDL_GetWindowFlags(f_Window);
    isFullscreen = (flags & SDL_WINDOW_FULLSCREEN) != 0;
    if (isFullscreen != f_StartsFullscreen) {
        window.isFullscreen = isFullscreen;
    }

    if ((flags & states) == 0 &&
        SDL_GetWindowSize(f_Window, &width, &height) &&
        (window.windowWidth != 0 ||
            width != SCREEN_WIDTH * WINDOW_SCALE ||
            height != SCREEN_HEIGHT * WINDOW_SCALE)) {
        window.windowWidth = SDL_clamp(width, CONFIG_WINDOW_SIZE_MIN, CONFIG_WINDOW_SIZE_MAX);
        window.windowHeight = SDL_clamp(height, CONFIG_WINDOW_SIZE_MIN, CONFIG_WINDOW_SIZE_MAX);
    }

    // Wayland tells no window where it is
    if ((flags & states) == 0 &&
        !IsVideoDriver("wayland") &&
        SDL_GetWindowPosition(f_Window, &x, &y)) {
        window.hasWindowPosition = true;
        window.windowX = SDL_clamp(x, -limit, limit);
        window.windowY = SDL_clamp(y, -limit, limit);
    }

    (void)StoreWindowSettings(f_ConfigPath, &window);
}

// With the game halted, nothing else uses the renderer or the audio, so
// they go in the order that each needs: the renderer's targets before the
// backend, and the backend before the device. A game that won't halt
// still holds them, so the program leaves without releasing anything.
static bool ShutDown(
    const char *screenshotPath,
    const char *renderedScreenshotPath,
    int screenshotTween
) {
    bool isOutputWhole = true;

    // Each step is logged, so that a report shows where a shutdown stuck
    SDL_Log("Shutting down: stopping the game");
    RememberWindow();
    SDL_free(f_ConfigPath);
    f_ConfigPath = NULL;
    if (!PcHaltGame(HALT_TIMEOUT_MS)) {
        SDL_Log("The game didn't stop; leaving without cleaning up");
        _Exit(EXIT_FAILURE);
    }

    SDL_Log("Shutting down: closing online play and the logs");
    osPcSetGameFrameHook(NULL);
    StopStateLog();
    ShareControllers(0, 0, NULL);
    if (IsNetplayActive()) {
        EndNetplayStretch(CountGameFrames(), -1);
    }

    StopNetplay();
    RecordFirstPort(NULL);
    if (!CloseInputRecorder(f_Recorder)) {
        SDL_Log("The input recording is incomplete: a write failed");
        isOutputWhole = false;
    }

    SDL_Log("Shutting down: closing the sound");
    CloseAudioOutput();
    if (screenshotPath != NULL && !SaveScreenImage(f_ShownFramebuffer, screenshotPath)) {
        isOutputWhole = false;
    }

    if (renderedScreenshotPath != NULL &&
        !SaveRenderedImage(f_ShownFramebuffer, screenshotTween, renderedScreenshotPath)) {
        isOutputWhole = false;
    }

    SDL_Log("Shutting down: closing the renderer");
    ShutdownRdp();
    ShutdownGpuBackend();
    if (f_Window != NULL) {
        SetPresentOverlay(NULL);
        ShutdownSettingsMenu();
        ShutdownPresenter();
    }

    SDL_DestroyGPUDevice(f_Device);

    SDL_Log("Shutting down: closing the controllers and the window");
    ShutdownControllers();
    SDL_DestroyWindow(f_Window);
    SDL_Log("Shutting down: quitting SDL");
    SDL_Quit();
    return isOutputWhole;
}

// Reads the script that --input-script names, if any; false if it can't
static bool LoadInputScript(const char *path, InputScript **script) {
    char error[128];
    char *text;

    *script = NULL;
    if (path == NULL) {
        return true;
    }

    text = SDL_LoadFile(path, NULL);
    if (text == NULL) {
        SDL_Log("Can't read the input script %s: %s", path, SDL_GetError());
        return false;
    }

    *script = ParseInputScript(text, error, sizeof(error));
    SDL_free(text);
    if (*script == NULL) {
        SDL_Log("The input script %s, %s", path, error);
        return false;
    }

    return true;
}

// Starts the recording that --record names, if any, in a new file, with a
// header saying when and from which save it starts; false if it can't
static bool StartRecording(const char *path) {
    char header[256];
    SDL_DateTime date;
    SDL_Time now = 0;
    SDL_IOStream *stream;
    uint32_t crc;
    int length;

    if (path == NULL) {
        return true;
    }

    if (SDL_GetPathInfo(path, NULL)) {
        SDL_Log("%s already exists; name a new file for the recording", path);
        return false;
    }

    SDL_zero(date);
    (void)SDL_GetCurrentTime(&now);
    (void)SDL_TimeToDateTime(now, &date, true);
    length = SDL_snprintf(
        header,
        sizeof(header),
        "# Recorded by mariogolf64 on %04d-%02d-%02d at %02d:%02d\n",
        date.year,
        date.month,
        date.day,
        date.hour,
        date.minute
    );
    if (ChecksumSaveMemory(PC_SRAM_SIZE, &crc)) {
        SDL_snprintf(
            header + length,
            sizeof(header) - (size_t)length,
            "# Starts from the save with CRC-32 %08" SDL_PRIX32 "\n",
            crc
        );
    }
    else {
        SDL_snprintf(header + length, sizeof(header) - (size_t)length, "# Starts with no save\n");
    }

    stream = SDL_IOFromFile(path, "w");
    f_Recorder = (stream != NULL) ? CreateInputRecorder(stream, header) : NULL;
    if (f_Recorder == NULL) {
        SDL_Log("Can't record to %s: %s", path, SDL_GetError());
        return false;
    }

    SDL_Log("Recording the first controller to %s", path);
    return true;
}

int main(int argc, char *argv[]) {
    Options options;
    InputScript *script;
    uint8_t *rom;
    size_t romSize = 0;
    bool isRomMissing;
    long frames;
    long gameFrames;
    bool isFinished;

    UseRedirectedLogOutput();
    if (!ParseOptions(argc, argv, &options)) {
        return EXIT_FAILURE;
    }

    // A headless run is a test's, whose log is its output; tests run many
    // at once, which one file couldn't hold
    if (!options.isHeadless && !options.isVersionShown && StartLogFile()) {
        // The program has many ways out, and the file is closed on each
        atexit(StopLogFile);
    }

    SDL_Log("mariogolf64 %s (%s, code %.8s)", g_PortVersion, g_PortRevision, g_PortCodeHash);
    if (options.isVersionShown) {
        return EXIT_SUCCESS;
    }

    if (!LoadInputScript(options.inputScriptPath, &script)) {
        return EXIT_FAILURE;
    }

    LoadSettings(&options);
    f_IsHeadless = options.isHeadless;
    osPcSetGameOptions(GameOptionsOf(&f_Config));
    osPcSetDrawOptions(DrawOptionsOf(&f_Config));
    UseGolfersOf(&f_Config);

    UseSaveMemoryPath(&options);
    if (!StartRecording(options.recordingPath)) {
        FreeInputScript(script);
        return EXIT_FAILURE;
    }

    if (!StartStateLog(options.stateLogPath)) {
        (void)CloseInputRecorder(f_Recorder);
        FreeInputScript(script);
        return EXIT_FAILURE;
    }

    // Without a window, the GPU still needs a video driver, but not a
    // display; and the game's sound still plays, but to no speakers, as a
    // headless run is a test's
    if (options.isHeadless) {
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
        SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "dummy");
    }

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        SDL_Log("Can't start SDL: %s", SDL_GetError());
        FreeInputScript(script);
        return EXIT_FAILURE;
    }

    rom = LoadPlayersRom(&options, &romSize, &isRomMissing);
    if (rom == NULL && isRomMissing && !options.isHeadless) {
        rom = ChooseRom(&romSize);
    }

    if (rom == NULL) {
        // Told to quit while choosing: nobody's there to answer a box
        if (f_IsQuitting) {
            SDL_Log("Quit before a ROM was chosen");
        }
        else {
            ShowRomProblem();
        }

        (void)CloseInputRecorder(f_Recorder);
        StopStateLog();
        FreeInputScript(script);
        SDL_Quit();
        return EXIT_FAILURE;
    }

    if (!OpenWindow(&options)) {
        SDL_ShowSimpleMessageBox(
            SDL_MESSAGEBOX_ERROR,
            WINDOW_TITLE,
            "Can't draw: no suitable GPU. See the log.",
            NULL
        );
        (void)CloseInputRecorder(f_Recorder);
        StopStateLog();
        FreeInputScript(script);
        SDL_Quit();
        return EXIT_FAILURE;
    }

    LoadPadLayouts(NULL);
    InitControllers();
    FitTouchControls();
    SetPadBindings(&f_Config.bindings);
    SetStickProfiles(f_Config.sticks);
    // A Transfer Pak on a raphnet adapter is looked for as the game starts
    AwaitDirectReading(DIRECT_READING_WAIT_MS);
    if (options.isHeadless && options.menuScreenshotPath != NULL) {
        const bool isSaved =
            SaveMenuPicture(options.menuScreenshotPath, options.menuScreenshotState);

        (void)ShutDown(NULL, NULL, -1);
        FreeInputScript(script);
        return isSaved ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    SetAudioOutputVolume((float)f_Config.volume / (float)CONFIG_VOLUME_MAX);
    PlayInputScript(script);
    RecordFirstPort(f_Recorder);
    f_TestDesyncFrame = options.testDesyncFrame;
    osPcSetGameFrameHook(HandleGameFrameEnd);
    if (IsMainMenuWanted(&options) && !RunMainMenu(&options, rom, romSize)) {
        (void)ShutDown(NULL, NULL, -1);
        FreeInputScript(script);
        SDL_free(rom);
        return EXIT_SUCCESS;
    }

    if (!StartOnlinePlay(&options, rom, romSize)) {
        (void)CloseInputRecorder(f_Recorder);
        StopStateLog();
        FreeInputScript(script);
        SDL_free(rom);
        SDL_Quit();
        return EXIT_FAILURE;
    }

    SetSettingsMenuQuitButtons(true);
    SetSettingsMenuOnline(IsNetplayActive());
    PcInsertCartridge(rom, romSize);
    FillGameRomArrays();
    PcInitOs();
    PcBootNuSystem();
    frames = RunRetraces(
        options.frameLimit,
        options.gameFrameLimit,
        options.isHeadless && !options.isRealTime
    );
    gameFrames = CountGameFrames();
    isFinished = HasRunReachedLimit(&options, frames, gameFrames);
    if (!isFinished) {
        SDL_Log(
            "Stopped short of the limit, after %ld retraces and %ld game frames",
            frames,
            gameFrames
        );
    }

    if (f_IsRestarting) {
        (void)ShutDown(NULL, NULL, -1);
        RestartProgram(argc, argv);
        FreeInputScript(script);
        SDL_free(rom);
        return EXIT_SUCCESS;
    }

    if (!ShutDown(
            options.screenshotPath,
            options.renderedScreenshotPath,
            options.screenshotTween
        ) ||
        !isFinished) {
        FreeInputScript(script);
        SDL_free(rom);
        return EXIT_FAILURE;
    }

    FreeInputScript(script);
    SDL_free(rom);
    return EXIT_SUCCESS;
}
