/*
 * The player's controllers, standing in for the N64's: SDL gamepads fill
 * the ports in the order they connect, and the keyboard and the touch
 * controls play the first port too.
 *
 * The platform's thread reads the devices once a retrace with
 * UpdateControllers, and the game's threads read what it found through
 * nusys_host.h's PcReadControllerPad and its siblings, which may be called
 * from any thread. A press that an update saw lasts until the game reads
 * its port, as the game may read less often than the updates come.
 */

#ifndef PORT_PLATFORM_INPUT_H
#define PORT_PLATFORM_INPUT_H

#include <SDL3/SDL_events.h>
#include <stdbool.h>
#include <stdint.h>
#include <ultra64.h>

#include "input_recorder.h"
#include "input_script.h"
#include "pad_mapping.h"
#include "port/overlay_shape.h"
#include "touch_controls.h"

// Starts and ends the platform's use of the gamepads; SDL's gamepad
// subsystem must be up
void InitControllers(void);
void ShutdownControllers(void);

// Maps the controllers with these bindings from the next update on, in
// place of the defaults; from the platform's thread
void SetPadBindings(const PadBindings *bindings);

// Gives the controllers whose sticks have shapes of their own, by their
// GUIDs, PAD_STICK_PROFILE_MAX of them, the unused ones with empty GUIDs;
// from the platform's thread
void SetStickProfiles(const PadStickProfile *profiles);

// What a controller would play now, by these bindings and its own stick,
// or with id 0 the keyboard, for the settings menu to show, taking nothing
// from the game. From the platform's thread.
void PreviewController(uint32_t id, const PadBindings *bindings, OSContPad *pad);

// Waits, up to the time, for each controller set to be read straight
// through a raphnet adapter to answer, so that the game finds its Transfer
// Pak as it starts; at once when there's none. From the platform's thread.
void AwaitDirectReading(int timeoutMs);

// Where a controller's stick is now, by the bindings, and where a shape
// would put the N64's: id is its SDL joystick, or 0 for the first port's
// gamepad, if any, with the keyboard. Gives false for an id that plays no
// port. From the platform's thread.
typedef struct StickReading {
    int hostX; // From -PAD_AXIS_MAX to PAD_AXIS_MAX, with up positive
    int hostY;
    int stickX; // The N64's
    int stickY;
} StickReading;

bool ReadControllerStick(uint32_t id, const StickShape *shape, StickReading *reading);

// Takes a gamepad that SDL found into the first free port, or lets one go
void ConnectGamepad(uint32_t instanceId);
void DisconnectGamepad(uint32_t instanceId);

// Logs what a controller that SDL found is, and keeps one that SDL has no
// gamepad layout for open, for pad_setup.h's setup; or lets one go
void ConnectJoystick(uint32_t instanceId);
void DisconnectJoystick(uint32_t instanceId);

// How a raphnet adapter set to be read straight fares
typedef enum ControllerDirectState {
    CONTROLLER_DIRECT_OFF, // It isn't set to be
    CONTROLLER_DIRECT_READING, // Its controller answers
    CONTROLLER_DIRECT_SILENT, // Its port is claimed, but nothing answers now
    CONTROLLER_DIRECT_UNOPENED, // No adapter's port yet, which is tried for now and then
} ControllerDirectState;

// A connected controller, as the settings menu lists them
typedef struct ControllerInfo {
    uint32_t id; // SDL's joystick instance
    int port; // The port it plays, or -1 for one without a layout
    bool hasLayout; // Whether it plays as a gamepad
    bool hasSavedLayout; // Whether the player's file lays it out
    char name[64];
    char guid[PAD_GUID_SIZE];
    bool isRaphnet; // A raphnet adapter, which raphnet.h may read straight
    int directState; // A ControllerDirectState
} ControllerInfo;

// The gamepads in the ports, in order, then the controllers without a
// layout, up to max; from the platform's thread
int ListControllers(ControllerInfo *controllers, int max);

// Reads every port's controller, and starts or stops the rumble that the
// game asked for since the last time
void UpdateControllers(void);

// Keeps from the game what the controllers and keyboard hold now, each
// button until it's let go, and the presses it hasn't read yet, as when
// the settings menu closes on a button that the game would take too
void HoldBackHeldInputs(void);

// Takes a mouse's event: its buttons and wheel play the first port, by the
// bindings, and while it aims, its going across turns the aim
void HandleMouseEvent(const SDL_Event *event);

// Whether the bindings ask for the mouse to aim a turn's shot
bool IsMouseAimingWanted(void);

// Starts or stops the mouse's aiming, as the platform captures the mouse for
// a turn's aim or lets it go: while it aims, the first port's stick turns
// the aim as far as the mouse went across since the game last read it
void SetMouseAiming(bool isAiming);

// Takes a key's event, SDL_EVENT_KEY_DOWN or _UP, so that a key pressed and
// let go between two updates still plays the first port at the next. The
// system's Back key, which Android's Back gesture sends too, is B.
void HandleKeyEvent(const SDL_Event *event);

// Plays a script into the first port from now on, or stops with NULL. The
// game's reads of the port count its frames from 0, and each read gets
// what the script holds at that frame, or the devices' state before the
// script's first line. The script must outlive its use.
void PlayInputScript(const InputScript *script);

// The game's frames counted since the script was last set: its reads of the
// first port
long CountGameFrames(void);

// Records what the game reads from the first port from now on, by the same
// frames, after any script has played; NULL stops. The recorder must
// outlive its use, and a failed write is logged once.
void RecordFirstPort(InputRecorder *recorder);

// --- Online play, where the game plays every player's controllers ---

// Reads the game's controller for a frame and a port from online play's
// session, or gives false if it hasn't one
typedef bool (*SharedPadSource)(long frame, int port, OSContPad *pad);

// From now on, the game sees the ports in portBits connected, and reads
// each from source by its frame, and not from the devices, which play the
// session's local player: what the first port's devices do goes to the
// session through TakeFirstPortPad, and the rumble that the game asks of
// localPort goes to the first port's gamepad. NULL stops.
void ShareControllers(u8 portBits, int localPort, SharedPadSource source);

// What the first port's devices hold now, with the presses since the last
// take, and the script's frame in place of them, if the script holds it,
// for the session to send as the local player's controller for frame
void TakeFirstPortPad(long frame, OSContPad *pad);

// --- The touch controls (touch_controls.h), which play the first port ---

// Lays the touch controls out on the screen, and again whenever it
// changes. Until then, no touch lands on a control.
void SetTouchScreen(const TouchScreen *screen);

// Takes a finger's event from a touch screen: SDL_EVENT_FINGER_DOWN,
// _MOTION, _UP or _CANCELED, at the window's coordinates from 0 to 1. A
// finger coming down shows the controls.
void HandleTouchEvent(const SDL_Event *event);

// Lifts every finger, as when the window loses the focus
void LiftTouchControls(void);

// The shapes that show the touch controls, at least TOUCH_SHAPE_COUNT of
// them, or 0 while the controls are hidden: on a computer until a finger
// touches, and whenever another controller plays the first port
int DescribeShownTouchControls(OverlayShape *shapes);

#endif
