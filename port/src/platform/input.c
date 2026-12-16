/*
 * The controllers, which pad_mapping.c's bindings map to the N64's.
 */

#include "input.h"

#include <SDL3/SDL.h>

#include "pad_setup.h"
#include "port/nusys_host.h"
#include "port/os_host.h"
#include "raphnet.h"

#define PORT_COUNT MAXCONTROLLERS
#define RUMBLE_STRENGTH 0xC000
// A phone or tablet shows its touch controls from the start, unless a
// gamepad plays the first port; a computer waits for a touch
#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)
#    define IS_TOUCH_FIRST true
#else
#    define IS_TOUCH_FIRST false
#endif
// The system's Back, as Android's key and gesture come, is the game's way
// back, B, whatever the bindings; it plays the first port after the touch
// controls, as it doesn't mean that the player took up another controller
#define BACK_KEY SDL_SCANCODE_AC_BACK
// SDL stops a rumble after this long unless it is renewed, so a crash
// doesn't leave a motor running
#define RUMBLE_RENEW_MS 250
// The longest that the mouse's wheel holds its control while aiming: a
// second of the game's frames
#define WHEEL_READS_MAX 30
// The controllers without a layout that the program keeps open, so that
// the setup can see them
#define UNKNOWN_JOYSTICK_MAX 8
// The devices whose details the log has, so that each is logged once
#define LOGGED_JOYSTICK_MAX 32

typedef struct ControllerPort {
    SDL_Gamepad *gamepad;
    SDL_JoystickID instanceId;
    int stickProfile; // Its gamepad's own stick's in f_StickProfiles, or -1
    int rawChannel; // The raphnet port that raphnet.h reads it from, or -1
    OSContPad pad;
    u16 unreadButtons; // Pressed at an update since the game last read
    bool isConnected;
    bool canRumble;
    bool wantsRumble;
    bool isRumbling;
} ControllerPort;

static SDL_Mutex *f_Lock; // Guards f_Ports between the platform and the game
static PadBindings f_Bindings; // The platform's thread's alone
// The controllers' own sticks, the platform's thread's alone
static PadStickProfile f_StickProfiles[PAD_STICK_PROFILE_MAX];
static ControllerPort f_Ports[PORT_COUNT];
static Uint64 f_LastRumbleRenewal;
static const InputScript *f_Script;
static InputRecorder *f_Recorder;
static bool f_HasRecordingFailed;
static long f_FirstPortReadCount; // The game's frames, as it reads once each
// Online play's controllers, which the game reads in place of the ports'
static SharedPadSource f_SharedSource;
static u8 f_SharedPortBits;
static int f_SharedLocalPort;
// The keys pressed since the last update, which may be let go already,
// and the keyboard as the update plays it; the platform's thread's alone
static bool f_TappedKeys[SDL_SCANCODE_COUNT];
static bool f_Keys[SDL_SCANCODE_COUNT];
// The buttons that each port keeps from the game until they're let go; the
// platform's thread's alone
static u16 f_HeldBackButtons[PORT_COUNT];
// The mouse's buttons held, and those pressed or the wheel turned since the
// last update; the platform's thread's alone
static uint32_t f_MouseHeld;
static uint32_t f_MouseTapped;
// Mouse aiming, which f_Lock guards: whether the mouse aims now, as the
// platform captures it for a turn's aim, and how far it turns; and the
// pixels that it went across, and the turn still owed, since the game's
// last read
static bool f_IsMouseAimingNow;
static int f_MouseTurn;
static float f_MousePixels;
static float f_MouseTurnOwed;
// While the mouse aims, the game's reads for which each way of the wheel
// holds its control, a few for each notch, as a C button held moves the
// camera; and the setting, which f_Lock guards too
static int f_WheelReadsLeft[2];
static int f_WheelHold;
// The touch controls, the platform's thread's alone
static TouchScreen f_TouchScreen;
static TouchLayout f_TouchLayout;
static TouchPad f_TouchPad;
static bool f_IsTouchShown;
// The controllers that SDL has no gamepad layout for, the platform's
// thread's alone
static SDL_Joystick *f_UnknownJoysticks[UNKNOWN_JOYSTICK_MAX];
static SDL_JoystickID f_LoggedJoysticks[LOGGED_JOYSTICK_MAX];
static int f_LoggedCount;

// --- The devices ---

// Whether a port's gamepad is a raphnet adapter set to be read straight
static bool WantsDirectReading(const ControllerPort *port) {
    return port->gamepad != NULL &&
        port->stickProfile >= 0 &&
        f_StickProfiles[port->stickProfile].readsDirectly &&
        SDL_GetGamepadVendor(port->gamepad) == RAPHNET_VENDOR_ID;
}

// Claims a raphnet port for a gamepad that wants reading straight, or lets
// one go that no longer does
static void ChooseDirectReading(ControllerPort *port) {
    const bool wants = WantsDirectReading(port);

    // The game's threads read the port's claim for its Transfer Pak
    if (wants && port->rawChannel < 0) {
        const int claim = ClaimRaphnetChannel(
            SDL_GetGamepadProduct(port->gamepad),
            SDL_GetGamepadSerial(port->gamepad)
        );

        SDL_LockMutex(f_Lock);
        port->rawChannel = claim;
        SDL_UnlockMutex(f_Lock);
    }
    else if (!wants && port->rawChannel >= 0) {
        const int claim = port->rawChannel;

        SDL_LockMutex(f_Lock);
        port->rawChannel = -1;
        SDL_UnlockMutex(f_Lock);
        ReleaseRaphnetChannel(claim);
    }
}

// The controller's own stick, by its GUID, or -1
static int FindStickProfile(SDL_JoystickID id) {
    char guid[PAD_GUID_SIZE];

    SDL_GUIDToString(SDL_GetJoystickGUIDForID(id), guid, sizeof(guid));
    for (int i = 0; i < PAD_STICK_PROFILE_MAX; i++) {
        if (f_StickProfiles[i].guid[0] != '\0' &&
            SDL_strcasecmp(f_StickProfiles[i].guid, guid) == 0) {
            return i;
        }
    }

    return -1;
}

static void ReadGamepad(SDL_Gamepad *gamepad, HostPadState *host) {
    int i;

    for (i = 0; i < SDL_GAMEPAD_BUTTON_COUNT && i < 32; i++) {
        if (SDL_GetGamepadButton(gamepad, (SDL_GamepadButton)i)) {
            host->buttons |= 1u << i;
        }
    }

    for (i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++) {
        host->axes[i] = SDL_GetGamepadAxis(gamepad, (SDL_GamepadAxis)i);
    }

    if (SDL_GetGamepadType(gamepad) == SDL_GAMEPAD_TYPE_GAMECUBE) {
        ArrangeGameCubePad(host);
    }
}

static void ApplyRumble(ControllerPort *port, bool isRenewal) {
    const Uint16 strength = port->wantsRumble ? RUMBLE_STRENGTH : 0;

    if (port->gamepad == NULL || !port->canRumble) {
        return;
    }

    if (port->wantsRumble != port->isRumbling || (port->wantsRumble && isRenewal)) {
        (void)SDL_RumbleGamepad(port->gamepad, strength, strength, RUMBLE_RENEW_MS * 2);
        port->isRumbling = port->wantsRumble;
    }
}

void InitControllers(void) {
    SDL_JoystickID *gamepads;
    int count = 0;
    int i;

    SetDefaultPadBindings(&f_Bindings);
    f_Lock = SDL_CreateMutex();
    if (f_Lock == NULL) {
        PcFatalError("Can't create the controllers' lock: %s", SDL_GetError());
    }

    SDL_zeroa(f_Ports);
    for (i = 0; i < PORT_COUNT; i++) {
        f_Ports[i].stickProfile = -1;
        f_Ports[i].rawChannel = -1;
    }

    // The keyboard keeps the first port's controller connected
    f_Ports[0].isConnected = true;
    {
        SDL_JoystickID *joysticks = SDL_GetJoysticks(&count);

        for (i = 0; joysticks != NULL && i < count; i++) {
            ConnectJoystick(joysticks[i]);
        }

        SDL_free(joysticks);
    }

    count = 0;
    gamepads = SDL_GetGamepads(&count);
    for (i = 0; gamepads != NULL && i < count; i++) {
        ConnectGamepad(gamepads[i]);
    }

    SDL_free(gamepads);
    SDL_zeroa(f_TappedKeys);
    LiftAllTouches(&f_TouchPad);
    f_IsTouchShown = IS_TOUCH_FIRST && f_Ports[0].gamepad == NULL;
}

void ShutdownControllers(void) {
    int i;

    for (i = 0; i < PORT_COUNT; i++) {
        if (f_Ports[i].gamepad != NULL) {
            SDL_CloseGamepad(f_Ports[i].gamepad);
        }
    }

    for (i = 0; i < UNKNOWN_JOYSTICK_MAX; i++) {
        if (f_UnknownJoysticks[i] != NULL) {
            SDL_CloseJoystick(f_UnknownJoysticks[i]);
        }
    }

    SDL_zeroa(f_UnknownJoysticks);
    f_LoggedCount = 0;
    StopRaphnetAdapters();
    SDL_zeroa(f_Ports);
    LiftAllTouches(&f_TouchPad);
    SDL_zero(f_TouchScreen);
    f_IsTouchShown = false;
    SDL_DestroyMutex(f_Lock);
    f_Lock = NULL;
}

// Closes a controller kept open for want of a layout, if it is one
static void ForgetUnknownJoystick(SDL_JoystickID id) {
    for (int i = 0; i < UNKNOWN_JOYSTICK_MAX; i++) {
        if (f_UnknownJoysticks[i] != NULL && SDL_GetJoystickID(f_UnknownJoysticks[i]) == id) {
            SDL_CloseJoystick(f_UnknownJoysticks[i]);
            f_UnknownJoysticks[i] = NULL;
        }
    }
}

// Logs what a controller is, once, for the player to send when it doesn't
// play as it should
static void LogJoystick(SDL_JoystickID id) {
    SDL_Joystick *joystick;
    char guid[33];
    char *mapping;

    for (int i = 0; i < f_LoggedCount; i++) {
        if (f_LoggedJoysticks[i] == id) {
            return;
        }
    }

    if (f_LoggedCount < LOGGED_JOYSTICK_MAX) {
        f_LoggedJoysticks[f_LoggedCount++] = id;
    }

    joystick = SDL_OpenJoystick(id);
    if (joystick == NULL) {
        SDL_Log("Found a controller that can't be opened: %s", SDL_GetError());
        return;
    }

    SDL_GUIDToString(SDL_GetJoystickGUID(joystick), guid, sizeof(guid));
    SDL_Log(
        "Found a controller: %s; USB vendor 0x%04x, product 0x%04x; %d buttons, %d axes, %d hats; "
        "GUID %s",
        (SDL_GetJoystickName(joystick) != NULL) ? SDL_GetJoystickName(joystick) : "(no name)",
        SDL_GetJoystickVendor(joystick),
        SDL_GetJoystickProduct(joystick),
        SDL_GetNumJoystickButtons(joystick),
        SDL_GetNumJoystickAxes(joystick),
        SDL_GetNumJoystickHats(joystick),
        guid
    );
    mapping = SDL_GetGamepadMappingForID(id);
    if (mapping != NULL) {
        SDL_Log("Its layout: %s", mapping);
        SDL_free(mapping);
    }
    else {
        SDL_Log("It has no layout: set it up under Settings, Controls");
    }

    SDL_CloseJoystick(joystick);
}

void ConnectJoystick(uint32_t instanceId) {
    LogJoystick(instanceId);
    if (SDL_IsGamepad(instanceId)) {
        return;
    }

    for (int i = 0; i < UNKNOWN_JOYSTICK_MAX; i++) {
        if (f_UnknownJoysticks[i] != NULL &&
            SDL_GetJoystickID(f_UnknownJoysticks[i]) == instanceId) {
            return;
        }
    }

    for (int i = 0; i < UNKNOWN_JOYSTICK_MAX; i++) {
        if (f_UnknownJoysticks[i] == NULL) {
            f_UnknownJoysticks[i] = SDL_OpenJoystick(instanceId);
            return;
        }
    }
}

void DisconnectJoystick(uint32_t instanceId) {
    ForgetUnknownJoystick(instanceId);
}

int ListControllers(ControllerInfo *controllers, int max) {
    int count = 0;

    for (int i = 0; i < PORT_COUNT && count < max; i++) {
        if (f_Ports[i].gamepad != NULL) {
            ControllerInfo *info = &controllers[count++];

            SDL_zerop(info);
            const char *name = SDL_GetGamepadName(f_Ports[i].gamepad);

            info->id = f_Ports[i].instanceId;
            info->port = i;
            info->hasLayout = true;
            info->isRaphnet = SDL_GetGamepadVendor(f_Ports[i].gamepad) == RAPHNET_VENDOR_ID;
            if (f_Ports[i].rawChannel >= 0) {
                switch (GetRaphnetState(f_Ports[i].rawChannel)) {
                    case RAPHNET_READING:
                        info->directState = CONTROLLER_DIRECT_READING;
                        break;
                    case RAPHNET_SILENT:
                        info->directState = CONTROLLER_DIRECT_SILENT;
                        break;
                    default:
                        info->directState = CONTROLLER_DIRECT_UNOPENED;
                        break;
                }
            }
            else if (WantsDirectReading(&f_Ports[i])) {
                info->directState = CONTROLLER_DIRECT_UNOPENED;
            }
            info->hasSavedLayout = HasSavedPadLayout(info->id);
            SDL_strlcpy(info->name, (name != NULL) ? name : "Controller", sizeof(info->name));
            SDL_GUIDToString(SDL_GetJoystickGUIDForID(info->id), info->guid, sizeof(info->guid));
        }
    }

    for (int i = 0; i < UNKNOWN_JOYSTICK_MAX && count < max; i++) {
        if (f_UnknownJoysticks[i] != NULL) {
            ControllerInfo *info = &controllers[count++];

            SDL_zerop(info);
            const char *name = SDL_GetJoystickName(f_UnknownJoysticks[i]);

            info->id = SDL_GetJoystickID(f_UnknownJoysticks[i]);
            info->port = -1;
            info->hasLayout = false;
            info->hasSavedLayout = HasSavedPadLayout(info->id);
            SDL_strlcpy(info->name, (name != NULL) ? name : "Controller", sizeof(info->name));
            SDL_GUIDToString(SDL_GetJoystickGUIDForID(info->id), info->guid, sizeof(info->guid));
        }
    }

    return count;
}

void ConnectGamepad(uint32_t instanceId) {
    SDL_Gamepad *gamepad;
    int i;

    for (i = 0; i < PORT_COUNT; i++) {
        if (f_Ports[i].gamepad != NULL && f_Ports[i].instanceId == instanceId) {
            return;
        }
    }

    for (i = 0; i < PORT_COUNT && f_Ports[i].gamepad != NULL; i++) {
    }

    if (i == PORT_COUNT) {
        return;
    }

    // A controller that a layout has just made a gamepad no longer needs
    // keeping open as an unknown one
    ForgetUnknownJoystick(instanceId);
    gamepad = SDL_OpenGamepad(instanceId);
    if (gamepad == NULL) {
        SDL_Log("Can't open gamepad %u: %s", instanceId, SDL_GetError());
        return;
    }

    SDL_LockMutex(f_Lock);
    f_Ports[i].gamepad = gamepad;
    f_Ports[i].instanceId = instanceId;
    f_Ports[i].stickProfile = FindStickProfile(instanceId);
    f_Ports[i].rawChannel = -1;
    f_Ports[i].isConnected = true;
    f_Ports[i].canRumble = SDL_GetBooleanProperty(
        SDL_GetGamepadProperties(gamepad),
        SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN,
        false
    );
    SDL_UnlockMutex(f_Lock);
    SDL_Log("Controller %d: %s", i + 1, SDL_GetGamepadName(gamepad));
    ChooseDirectReading(&f_Ports[i]);
}

void DisconnectGamepad(uint32_t instanceId) {
    int i;

    for (i = 0; i < PORT_COUNT; i++) {
        ControllerPort *port = &f_Ports[i];

        if (port->gamepad != NULL && port->instanceId == instanceId) {
            if (port->rawChannel >= 0) {
                const int claim = port->rawChannel;

                SDL_LockMutex(f_Lock);
                port->rawChannel = -1;
                SDL_UnlockMutex(f_Lock);
                ReleaseRaphnetChannel(claim);
            }

            SDL_CloseGamepad(port->gamepad);
            SDL_LockMutex(f_Lock);
            port->gamepad = NULL;
            port->canRumble = false;
            port->isRumbling = false;
            port->isConnected = (i == 0);
            SDL_zero(port->pad);
            port->unreadButtons = 0;
            SDL_UnlockMutex(f_Lock);
        }
    }
}

// The keyboard's state, with the keys pressed since the last update
static const bool *ReadKeys(void) {
    int count = 0;
    const bool *state = SDL_GetKeyboardState(&count);
    int i;

    for (i = 0; i < SDL_SCANCODE_COUNT; i++) {
        f_Keys[i] = (i < count && state[i]) || f_TappedKeys[i];
    }

    SDL_zeroa(f_TappedKeys);
    return f_Keys;
}

// Adds what the touch controls play to the first port's other devices,
// and hides them while another device plays
static void PlayTouchControls(OSContPad *pad) {
    OSContPad touch;

    if (pad->button != 0 || pad->stick_x != 0 || pad->stick_y != 0) {
        f_IsTouchShown = false;
    }

    ReadTouchPad(&f_TouchPad, &f_TouchLayout, &touch);
    MergeTouchPad(&touch, pad);
}

void UpdateControllers(void) {
    const bool *keys = ReadKeys();
    const Uint64 now = SDL_GetTicks();
    const bool isRenewal = now - f_LastRumbleRenewal >= RUMBLE_RENEW_MS;
    // While a controller is set up, its presses are for the setup alone
    const bool isSettingUp = IsPadSetupWaiting();
    int i;

    for (i = 0; i < PORT_COUNT; i++) {
        ControllerPort *port = &f_Ports[i];
        HostPadState host;
        OSContPad pad;
        OSContPad direct;
        // A raphnet adapter read straight plays the N64 controller's own
        // state, in place of its joystick's
        const bool isDirect =
            port->rawChannel >= 0 && !isSettingUp && ReadRaphnetChannel(port->rawChannel, &direct);

        SDL_zero(host);
        if (port->gamepad != NULL && !isSettingUp && !isDirect) {
            ReadGamepad(port->gamepad, &host);
        }

        // The mouse plays the first port, as the keyboard does
        if (i == 0) {
            host.mouse = f_MouseHeld | f_MouseTapped;
            SDL_LockMutex(f_Lock);
            host.mouse |= (f_WheelReadsLeft[0] > 0) ? 1u << PAD_MOUSE_WHEEL_UP : 0;
            host.mouse |= (f_WheelReadsLeft[1] > 0) ? 1u << PAD_MOUSE_WHEEL_DOWN : 0;
            SDL_UnlockMutex(f_Lock);
        }

        // The keyboard and the touch controls play the first port, by its
        // gamepad's own stick, if it has one
        if (port->gamepad != NULL && port->stickProfile >= 0) {
            PadBindings bindings = f_Bindings;

            bindings.stick = f_StickProfiles[port->stickProfile].shape;
            MapHostPad(&bindings, &host, (i == 0) ? keys : NULL, &pad);
        }
        else {
            MapHostPad(&f_Bindings, &host, (i == 0) ? keys : NULL, &pad);
        }

        // The keyboard adds its buttons, and its stick while the
        // controller's rests
        if (isDirect) {
            direct.button |= pad.button;
            if (direct.stick_x == 0 && direct.stick_y == 0) {
                direct.stick_x = pad.stick_x;
                direct.stick_y = pad.stick_y;
            }

            pad = direct;
        }
        if (i == 0) {
            PlayTouchControls(&pad);
            if (keys[BACK_KEY]) {
                pad.button |= B_BUTTON;
            }
        }

        {
            const u16 held = pad.button;

            pad.button &= (u16)~f_HeldBackButtons[i];
            f_HeldBackButtons[i] &= held;
        }

        SDL_LockMutex(f_Lock);
        port->pad = pad;
        port->unreadButtons |= pad.button;
        ApplyRumble(port, isRenewal);
        SDL_UnlockMutex(f_Lock);
    }

    if (isRenewal) {
        f_LastRumbleRenewal = now;
    }

    f_MouseTapped = 0;
}

void HoldBackHeldInputs(void) {
    int i;

    SDL_zeroa(f_TappedKeys);
    // A button let go over a menu never came up for the game
    f_MouseHeld = 0;
    f_MouseTapped = 0;
    SDL_LockMutex(f_Lock);
    for (i = 0; i < PORT_COUNT; i++) {
        f_HeldBackButtons[i] = 0xFFFF;
        f_Ports[i].unreadButtons = 0;
    }

    SDL_UnlockMutex(f_Lock);
}

void SetPadBindings(const PadBindings *bindings) {
    SDL_assert(bindings != NULL && IsStickShapeValid(&bindings->stick));
    f_Bindings = *bindings;
    SDL_LockMutex(f_Lock);
    f_MouseTurn = SDL_clamp(bindings->mouseTurn, PAD_MOUSE_TURN_MIN, PAD_MOUSE_TURN_MAX);
    f_WheelHold = SDL_clamp(bindings->wheelHold, PAD_WHEEL_HOLD_MIN, PAD_WHEEL_HOLD_MAX);
    SDL_UnlockMutex(f_Lock);
}

bool IsMouseAimingWanted(void) {
    return f_Bindings.isMouseAiming;
}

void SetMouseAiming(bool isAiming) {
    SDL_LockMutex(f_Lock);
    if (f_IsMouseAimingNow != isAiming) {
        f_IsMouseAimingNow = isAiming;
        f_MousePixels = 0.0f;
        f_MouseTurnOwed = 0.0f;
        f_WheelReadsLeft[0] = 0;
        f_WheelReadsLeft[1] = 0;
    }

    SDL_UnlockMutex(f_Lock);
}

void HandleMouseEvent(const SDL_Event *event) {
    SDL_assert(event != NULL);
    switch (event->type) {
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (event->button.button >= SDL_BUTTON_LEFT && event->button.button <= SDL_BUTTON_X2) {
                const uint32_t bit = 1u << (event->button.button - SDL_BUTTON_LEFT);

                f_MouseHeld |= bit;
                f_MouseTapped |= bit;
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (event->button.button >= SDL_BUTTON_LEFT && event->button.button <= SDL_BUTTON_X2) {
                f_MouseHeld &= ~(1u << (event->button.button - SDL_BUTTON_LEFT));
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL: {
            const float turn = (event->wheel.direction == SDL_MOUSEWHEEL_FLIPPED) ?
                -event->wheel.y :
                event->wheel.y;

            if (turn > 0.0f) {
                f_MouseTapped |= 1u << PAD_MOUSE_WHEEL_UP;
            }
            else if (turn < 0.0f) {
                f_MouseTapped |= 1u << PAD_MOUSE_WHEEL_DOWN;
            }

            // While aiming, each notch holds for a few of the game's frames,
            // and more notches for longer, up to a second's worth
            SDL_LockMutex(f_Lock);
            // Whole notches only, as a touchpad's scrolling comes in slivers
            if (f_IsMouseAimingNow && event->wheel.integer_y != 0) {
                const int way = (turn > 0.0f) ? 0 : 1;
                const int notches = SDL_abs(event->wheel.integer_y);

                f_WheelReadsLeft[way] =
                    SDL_min(f_WheelReadsLeft[way] + notches * f_WheelHold, WHEEL_READS_MAX);
                f_WheelReadsLeft[1 - way] = 0;
            }

            SDL_UnlockMutex(f_Lock);
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:
            SDL_LockMutex(f_Lock);
            if (f_IsMouseAimingNow) {
                f_MousePixels += event->motion.xrel;
            }

            SDL_UnlockMutex(f_Lock);
            break;
        default:
            break;
    }
}

// The most aim that's owed from one read to the next, past which a fast
// flick of the mouse is let go rather than turned over many frames
#define MOUSE_TURN_OWED_MAX 4000.0f

// A notch's hold counts down at each of the game's reads of the first port;
// f_Lock held
static void CountWheelReads(void) {
    for (int way = 0; way < 2; way++) {
        f_WheelReadsLeft[way] = SDL_max(f_WheelReadsLeft[way] - 1, 0);
    }
}

// Turns the first port's aim by the mouse's going across since the last
// read, through the stick, unless the stick goes further; f_Lock held
static void AimWithMouse(OSContPad *pad) {
    float turn;
    s8 tilt;
    long made;

    if (!f_IsMouseAimingNow) {
        return;
    }

    turn = f_MouseTurnOwed + FindMouseTurn(f_MousePixels, f_MouseTurn);
    f_MousePixels = 0.0f;
    tilt = FindAimingStick(SDL_lroundf(turn));
    // The turn that the tilt makes, as the game does it: half the tilt,
    // times a quarter of it if that's past nothing
    made = (tilt / 2) * ((SDL_abs(tilt / 4) != 0) ? SDL_abs(tilt / 4) : 1);
    f_MouseTurnOwed = SDL_clamp(turn - (float)made, -MOUSE_TURN_OWED_MAX, MOUSE_TURN_OWED_MAX);
    if (tilt != 0 && SDL_abs(tilt) >= SDL_abs(pad->stick_x)) {
        pad->stick_x = tilt;
    }
}

void PreviewController(uint32_t id, const PadBindings *bindings, OSContPad *pad) {
    PadBindings shaped = *bindings;
    HostPadState host;
    const ControllerPort *port = NULL;

    SDL_zero(host);
    for (int i = 0; i < PORT_COUNT && id != 0; i++) {
        if (f_Ports[i].gamepad != NULL && f_Ports[i].instanceId == id) {
            port = &f_Ports[i];
        }
    }

    if (port != NULL) {
        ReadGamepad(port->gamepad, &host);
        if (port->stickProfile >= 0) {
            shaped.stick = f_StickProfiles[port->stickProfile].shape;
        }
    }

    if (!IsStickShapeValid(&shaped.stick)) {
        shaped.stick = f_Bindings.stick;
    }

    // The keyboard, or the controller alone
    MapHostPad(&shaped, &host, (id == 0) ? SDL_GetKeyboardState(NULL) : NULL, pad);
    if (port != NULL && port->rawChannel >= 0) {
        OSContPad direct;

        if (ReadRaphnetChannel(port->rawChannel, &direct)) {
            *pad = direct;
        }
    }
}

void AwaitDirectReading(int timeoutMs) {
    const Uint64 deadline = SDL_GetTicks() + (Uint64)timeoutMs;
    bool isWaiting = true;

    while (isWaiting && SDL_GetTicks() < deadline) {
        isWaiting = false;
        for (int i = 0; i < PORT_COUNT; i++) {
            if (f_Ports[i].rawChannel >= 0 &&
                GetRaphnetState(f_Ports[i].rawChannel) != RAPHNET_READING) {
                isWaiting = true;
            }
        }

        if (isWaiting) {
            SDL_Delay(5);
        }
    }
}

void SetStickProfiles(const PadStickProfile *profiles) {
    SDL_assert(profiles != NULL);
    SDL_memcpy(f_StickProfiles, profiles, sizeof(f_StickProfiles));
    // A profile that can't shape a stick plays by the bindings'
    for (int i = 0; i < PAD_STICK_PROFILE_MAX; i++) {
        if (!IsStickShapeValid(&f_StickProfiles[i].shape)) {
            f_StickProfiles[i].guid[0] = '\0';
        }
    }

    for (int i = 0; i < PORT_COUNT; i++) {
        if (f_Ports[i].gamepad != NULL) {
            f_Ports[i].stickProfile = FindStickProfile(f_Ports[i].instanceId);
            ChooseDirectReading(&f_Ports[i]);
        }
    }
}

bool ReadControllerStick(uint32_t id, const StickShape *shape, StickReading *reading) {
    SDL_Gamepad *gamepad = NULL;
    HostPadState host;
    OSContPad pad;

    SDL_zerop(reading);
    for (int i = 0; i < PORT_COUNT; i++) {
        if (f_Ports[i].gamepad != NULL && (id == 0 || f_Ports[i].instanceId == id)) {
            gamepad = f_Ports[i].gamepad;
            // Read straight, the controller's own stick is the game's
            if (f_Ports[i].rawChannel >= 0 && ReadRaphnetChannel(f_Ports[i].rawChannel, &pad)) {
                reading->stickX = pad.stick_x;
                reading->stickY = pad.stick_y;
                reading->hostX = pad.stick_x * PAD_AXIS_MAX / PAD_STICK_RANGE_MAX;
                reading->hostY = pad.stick_y * PAD_AXIS_MAX / PAD_STICK_RANGE_MAX;
                return true;
            }

            break;
        }
    }

    if ((gamepad == NULL && id != 0) || !IsStickShapeValid(shape)) {
        return false;
    }

    SDL_zero(host);
    if (gamepad != NULL) {
        ReadGamepad(gamepad, &host);
    }

    // Every controller's stick, the first port's, has the keyboard's too
    // The keyboard as it is, as the updates may wait while the menu is open
    MeasureHostStick(
        &f_Bindings,
        &host,
        (id == 0) ? SDL_GetKeyboardState(NULL) : NULL,
        &reading->hostX,
        &reading->hostY
    );
    MapHostStick(shape, reading->hostX, reading->hostY, &pad.stick_x, &pad.stick_y);
    reading->stickX = pad.stick_x;
    reading->stickY = pad.stick_y;
    return true;
}

void ShareControllers(u8 portBits, int localPort, SharedPadSource source) {
    SDL_LockMutex(f_Lock);
    f_SharedSource = source;
    f_SharedPortBits = portBits;
    f_SharedLocalPort = localPort;
    SDL_UnlockMutex(f_Lock);
}

void TakeFirstPortPad(long frame, OSContPad *pad) {
    SDL_LockMutex(f_Lock);
    *pad = f_Ports[0].pad;
    pad->button |= f_Ports[0].unreadButtons;
    f_Ports[0].unreadButtons = 0;
    AimWithMouse(pad);
    CountWheelReads();
    if (f_Script != NULL) {
        (void)FindScriptedPad(f_Script, frame, pad);
    }

    SDL_UnlockMutex(f_Lock);
}

void PlayInputScript(const InputScript *script) {
    SDL_LockMutex(f_Lock);
    f_Script = script;
    f_FirstPortReadCount = 0;
    SDL_UnlockMutex(f_Lock);
}

// --- NuSystem's side ---

u8 PcGetConnectedControllers(void) {
    u8 bits = 0;
    int i;

    SDL_LockMutex(f_Lock);
    if (f_SharedSource != NULL) {
        bits = f_SharedPortBits;
        SDL_UnlockMutex(f_Lock);
        return bits;
    }

    for (i = 0; i < PORT_COUNT; i++) {
        bits |= f_Ports[i].isConnected ? (u8)(1u << i) : 0;
    }

    SDL_UnlockMutex(f_Lock);
    return bits;
}

// The first port's read also counts the game's frame, plays the script and
// records
long CountGameFrames(void) {
    long count;

    SDL_LockMutex(f_Lock);
    count = f_FirstPortReadCount;
    SDL_UnlockMutex(f_Lock);
    return count;
}

void RecordFirstPort(InputRecorder *recorder) {
    SDL_LockMutex(f_Lock);
    f_Recorder = recorder;
    f_HasRecordingFailed = false;
    SDL_UnlockMutex(f_Lock);
}

// Records a frame's pad, and says so the first time that it can't
static void RecordFirstPortFrame(long frame, const OSContPad *pad) {
    if (!RecordInputFrame(f_Recorder, frame, pad) && !f_HasRecordingFailed) {
        SDL_Log("Can't write the input recording: %s", SDL_GetError());
        f_HasRecordingFailed = true;
    }
}

// The game reads its ports in order once a frame, the first first, which
// counts the frame
static void ReadSharedPad(int port, OSContPad *pad) {
    const long frame = (port == 0) ? f_FirstPortReadCount : f_FirstPortReadCount - 1;

    if (!(f_SharedPortBits & (1u << port)) || !f_SharedSource(frame, port, pad)) {
        SDL_zerop(pad);
    }

    if (port == 0) {
        if (f_Recorder != NULL) {
            RecordFirstPortFrame(f_FirstPortReadCount, pad);
        }

        f_FirstPortReadCount++;
    }
}

void PcReadControllerPad(int port, OSContPad *pad) {
    SDL_assert(pad != NULL);
    SDL_zerop(pad);
    if (port >= 0 && port < PORT_COUNT && f_SharedSource != NULL) {
        SDL_LockMutex(f_Lock);
        ReadSharedPad(port, pad);
        SDL_UnlockMutex(f_Lock);
    }
    else if (port >= 0 && port < PORT_COUNT) {
        SDL_LockMutex(f_Lock);
        *pad = f_Ports[port].pad;
        pad->button |= f_Ports[port].unreadButtons;
        f_Ports[port].unreadButtons = 0;
        if (port == 0) {
            AimWithMouse(pad);
            CountWheelReads();
            if (f_Script != NULL) {
                (void)FindScriptedPad(f_Script, f_FirstPortReadCount, pad);
            }

            if (f_Recorder != NULL) {
                RecordFirstPortFrame(f_FirstPortReadCount, pad);
            }

            f_FirstPortReadCount++;
        }

        SDL_UnlockMutex(f_Lock);
    }
}

// The device port that plays the game's port: in online play, the first
// port's devices play the local player's, and no device plays the others'.
// Takes f_Lock.
static int FindDevicePort(int port) {
    if (f_SharedSource != NULL) {
        return (port == f_SharedLocalPort) ? 0 : -1;
    }

    return port;
}

int PcHasRumble(int port) {
    int canRumble = 0;

    if (port >= 0 && port < PORT_COUNT) {
        SDL_LockMutex(f_Lock);
        const int devicePort = FindDevicePort(port);

        canRumble = (devicePort >= 0) && f_Ports[devicePort].canRumble;
        SDL_UnlockMutex(f_Lock);
    }

    return canRumble;
}

// Wakes the game's thread that waits on a controller's command, from the
// reader's thread, which acts as the N64's serial interface
static void FinishControllerCommand(void *queue) {
    (void)osSendMesg(queue, NULL, OS_MESG_NOBLOCK);
}

// Only a controller read straight through a raphnet adapter answers the
// N64's own commands, as for a Transfer Pak; and none does online or in a
// scripted run, as what a cartridge holds would make the games differ
bool PcStartControllerCommand(
    int port,
    const u8 *command,
    int commandSize,
    u8 *answer,
    int answerSize,
    int *answerLength,
    OSMesgQueue *queue
) {
    int claim = -1;

    if (port >= 0 && port < PORT_COUNT) {
        SDL_LockMutex(f_Lock);
        if (f_SharedSource == NULL && f_Script == NULL) {
            claim = f_Ports[port].rawChannel;
        }

        SDL_UnlockMutex(f_Lock);
    }

    return claim >= 0 &&
        StartRaphnetCommand(
            claim,
            command,
            commandSize,
            answer,
            answerSize,
            answerLength,
            FinishControllerCommand,
            queue
        );
}

static Uint64 SDLCALL FinishTimer(void *queue, SDL_TimerID timer, Uint64 interval) {
    (void)timer;
    (void)interval;
    (void)osSendMesg(queue, NULL, OS_MESG_NOBLOCK);
    return 0;
}

void PcStartTimer(u32 microseconds, OSMesgQueue *queue) {
    if (SDL_AddTimerNS((Uint64)microseconds * SDL_NS_PER_US, FinishTimer, queue) == 0) {
        // Without a timer, at once, rather than never
        (void)osSendMesg(queue, NULL, OS_MESG_NOBLOCK);
    }
}

// The platform's thread starts the motor at its next update: SDL's gamepads
// belong to it
void PcSetRumble(int port, int isOn) {
    if (port >= 0 && port < PORT_COUNT) {
        SDL_LockMutex(f_Lock);
        const int devicePort = FindDevicePort(port);

        if (devicePort >= 0) {
            f_Ports[devicePort].wantsRumble = isOn != 0;
        }

        SDL_UnlockMutex(f_Lock);
    }
}

void HandleKeyEvent(const SDL_Event *event) {
    SDL_assert(event != NULL);
    if (event->type == SDL_EVENT_KEY_DOWN && (unsigned)event->key.scancode < SDL_SCANCODE_COUNT) {
        f_TappedKeys[event->key.scancode] = true;
    }
}

// --- The touch controls ---

void SetTouchScreen(const TouchScreen *screen) {
    SDL_assert(screen != NULL);
    f_TouchScreen = *screen;
    ArrangeTouchControls(&f_TouchScreen, &f_TouchLayout);
}

void HandleTouchEvent(const SDL_Event *event) {
    float x;
    float y;

    SDL_assert(event != NULL);
    // Without a screen, there are no controls to touch
    if (f_TouchScreen.width <= 0.0f) {
        return;
    }

    x = event->tfinger.x * f_TouchScreen.width;
    y = event->tfinger.y * f_TouchScreen.height;

    switch (event->type) {
        case SDL_EVENT_FINGER_DOWN:
            PressTouch(&f_TouchPad, &f_TouchLayout, event->tfinger.fingerID, x, y);
            f_IsTouchShown = true;
            break;
        case SDL_EVENT_FINGER_MOTION:
            MoveTouch(&f_TouchPad, event->tfinger.fingerID, x, y);
            break;
        case SDL_EVENT_FINGER_UP:
            LiftTouch(&f_TouchPad, event->tfinger.fingerID);
            break;
        case SDL_EVENT_FINGER_CANCELED:
            CancelTouch(&f_TouchPad, event->tfinger.fingerID);
            break;
        default:
            break;
    }
}

void LiftTouchControls(void) {
    LiftAllTouches(&f_TouchPad);
}

int DescribeShownTouchControls(OverlayShape *shapes) {
    return f_IsTouchShown ? DescribeTouchControls(&f_TouchPad, &f_TouchLayout, shapes) : 0;
}
