/*
 * The pad mapping: how the host's gamepads and keyboard play an N64
 * controller. Each of the N64's controls, a button or one of the stick's
 * four directions, is bound to up to PAD_SOURCES_PER_CONTROL of the host's
 * keys, gamepad buttons and half-axes.
 *
 * Each source is pushed from 0 to PAD_AXIS_MAX: a key or button all the
 * way when held, a half-axis by how far its axis goes its way. A control
 * takes the furthest of its sources. A button is pressed past half way,
 * and the stick goes right by how far its right control is pushed less its
 * left, and up by its up less its down.
 */

#ifndef PORT_PLATFORM_PAD_MAPPING_H
#define PORT_PLATFORM_PAD_MAPPING_H

#include <stdbool.h>
#include <stdint.h>
#include <ultra64.h>

#define PAD_AXIS_MAX 32767
#define PAD_SOURCES_PER_CONTROL 4
// The N64 stick's full throw, which input scripts hold to
#define PAD_STICK_RANGE_MAX 80

// What a host gamepad holds at one moment, in SDL's terms: a bit for each
// SDL_GamepadButton, and each SDL_GamepadAxis's value
typedef struct HostPadState {
    uint32_t buttons;
    int16_t axes[6];
    uint32_t mouse; // A bit for each PadMouseInput held, or turned since
} HostPadState;

typedef enum PadControl {
    PAD_CONTROL_A,
    PAD_CONTROL_B,
    PAD_CONTROL_Z,
    PAD_CONTROL_START,
    PAD_CONTROL_L,
    PAD_CONTROL_R,
    PAD_CONTROL_C_UP,
    PAD_CONTROL_C_DOWN,
    PAD_CONTROL_C_LEFT,
    PAD_CONTROL_C_RIGHT,
    PAD_CONTROL_D_UP,
    PAD_CONTROL_D_DOWN,
    PAD_CONTROL_D_LEFT,
    PAD_CONTROL_D_RIGHT,
    PAD_CONTROL_STICK_UP,
    PAD_CONTROL_STICK_DOWN,
    PAD_CONTROL_STICK_LEFT,
    PAD_CONTROL_STICK_RIGHT,
    // The port's own: held, the stick tilts only part of the way
    PAD_CONTROL_STICK_SLOW,
    PAD_CONTROL_COUNT
} PadControl;

// The N64 controller's own controls, which come first
#define PAD_N64_CONTROL_COUNT (PAD_CONTROL_STICK_RIGHT + 1)

typedef enum PadSourceKind {
    PAD_SOURCE_NONE,
    PAD_SOURCE_KEY, // code is an SDL_Scancode
    PAD_SOURCE_BUTTON, // code is an SDL_GamepadButton
    PAD_SOURCE_AXIS_PLUS, // code is an SDL_GamepadAxis, pushed positive
    PAD_SOURCE_AXIS_MINUS, // The same, pushed negative
    PAD_SOURCE_MOUSE // code is a PadMouseInput
} PadSourceKind;

// The mouse's buttons and its wheel's turns, which play the first port
typedef enum PadMouseInput {
    PAD_MOUSE_LEFT,
    PAD_MOUSE_MIDDLE,
    PAD_MOUSE_RIGHT,
    PAD_MOUSE_X1,
    PAD_MOUSE_X2,
    PAD_MOUSE_WHEEL_UP,
    PAD_MOUSE_WHEEL_DOWN,
    PAD_MOUSE_INPUT_COUNT
} PadMouseInput;

typedef struct PadSource {
    uint16_t kind; // A PadSourceKind
    uint16_t code;
} PadSource;

// How the stick's throw, from 0 to PAD_AXIS_MAX, becomes the N64's: none
// up to deadZone, then in proportion up to range at fullThrow and past it.
// A one-to-one stick ignores those, and takes each axis on its own, the
// whole of it to the N64's official range of 80, as adapters of real N64
// controllers scale it, so that the N64 stick's own values come through.
typedef struct StickShape {
    int deadZone; // From 0, less than fullThrow
    int fullThrow; // Up to PAD_AXIS_MAX
    int range; // From 1 to PAD_STICK_RANGE_MAX
    bool isOneToOne;
} StickShape;

// The stick of one controller, by its SDL GUID's text, which has its own
// shape in place of the bindings'; an empty GUID marks an unused one
#define PAD_STICK_PROFILE_MAX 8
#define PAD_GUID_SIZE 33
#define PAD_NAME_SIZE 64

typedef struct PadStickProfile {
    char guid[PAD_GUID_SIZE];
    char name[PAD_NAME_SIZE]; // The controller's, for the player to know it
    StickShape shape;
    // For a raphnet adapter: whether raphnet.h reads its N64 controller
    // straight, buttons and stick, in place of the bindings and the shape
    bool readsDirectly;
} PadStickProfile;

// The slow stick's tilt, as a percentage of the stick's
#define PAD_SLOW_STICK_MIN 10
#define PAD_SLOW_STICK_MAX 90
// Mouse aiming's turn for each pixel the mouse goes, in hundredths of a
// degree
#define PAD_MOUSE_TURN_MIN 1
#define PAD_MOUSE_TURN_MAX 100
// The game frames that a wheel's notch holds its control while aiming
#define PAD_WHEEL_HOLD_MIN 1
#define PAD_WHEEL_HOLD_MAX 15

// Unused sources are PAD_SOURCE_NONE, after the used ones
typedef struct PadBindings {
    PadSource sources[PAD_CONTROL_COUNT][PAD_SOURCES_PER_CONTROL];
    StickShape stick;
    int slowStickPercent; // The stick's tilt while the slow stick is held
    bool isMouseAiming; // Whether the mouse aims a turn's shot
    int mouseTurn; // Hundredths of a degree a pixel
    int wheelHold; // Game frames that a wheel's notch holds while aiming
} PadBindings;

// The layout follows the N64 controller's shape on a modern pad: the face
// buttons give A and B, the triggers Z and R, the left shoulder L, and the
// right stick the C buttons. On the keyboard, X and C are A and B, Z is Z,
// Return is Start, Q and W are L and R, I, J, K and L the C buttons, T, F,
// G and H the D-pad, and the arrow keys the stick.
void SetDefaultPadBindings(PadBindings *bindings);

// The N64 button that a control below the stick's presses, or 0 for the
// stick's directions
u16 GetPadControlButton(PadControl control);

// Whether a stick's shape is one that MapHostStick takes
bool IsStickShapeValid(const StickShape *shape);

// Binds one more source to a control, or gives false when it has
// PAD_SOURCES_PER_CONTROL already
bool AddPadSource(PadBindings *bindings, PadControl control, PadSource source);

// Unbinds all of a control's sources
void ClearPadSources(PadBindings *bindings, PadControl control);

// Makes an N64 controller's state from a host gamepad's and, unless keys is
// NULL, the keyboard's, given as SDL_GetKeyboardState's array
void MapHostPad(
    const PadBindings *bindings,
    const HostPadState *host,
    const bool *keys,
    OSContPad *pad
);

// The stick's tilt across that turns a shot's aim by turn, in the game's
// binary angle (65536 a whole turn), in one of its frames, as the game
// turns it: by half the tilt, times a quarter of the tilt, the faster the
// further it goes. A turn and its tilt have the same sign, the stick's
// right positive.
s8 FindAimingStick(long turn);

// The aim's turn, as above, for the mouse going pixels across, at turn
// hundredths of a degree a pixel, its fraction kept
float FindMouseTurn(float pixels, int turn);

// Scales a stick's position, each axis from -PAD_AXIS_MAX to PAD_AXIS_MAX
// with up positive, to the N64's, keeping its direction
void MapHostStick(const StickShape *shape, int x, int y, s8 *stickX, s8 *stickY);

// Where the bindings put the stick, before its shape: each axis from
// -PAD_AXIS_MAX to PAD_AXIS_MAX, with up positive
void MeasureHostStick(
    const PadBindings *bindings,
    const HostPadState *host,
    const bool *keys,
    int *x,
    int *y
);

// Puts a GameCube controller's buttons where the N64's are, as Nintendo's
// own N64 games on the GameCube had them: its L trigger, under the left
// index finger as the N64's Z is, is already Z, and its R trigger R, so its
// Z button, which SDL calls the right shoulder, becomes the left shoulder,
// the N64's L
void ArrangeGameCubePad(HostPadState *host);

#endif
