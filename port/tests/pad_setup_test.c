/*
 * Tests of the controllers' setup: the layouts that it writes from the
 * player's presses, the file that keeps them, and a whole setup of one of
 * SDL's virtual controllers that SDL has no layout for, which then plays
 * the game as a gamepad.
 */

#include <SDL3/SDL.h>
#include <ultra64.h>

#include "input.h"
#include "pad_setup.h"
#include "port/nusys_host.h"
#include "test_support.h"

#define LAYOUT_PATH "pad_setup_test_layouts.txt"
#define GUID_A "03000000ffff0000ffff000000000000"
#define GUID_B "03000000ffff0000fffe000000000000"

// --- Layouts, without a device ---

static void SetInput(PadSetupInput *input, int kind, int index, int hatValue) {
    input->kind = kind;
    input->index = index;
    input->hatValue = hatValue;
}

// Each N64 control goes where the default bindings look for it, in the
// layout's own words, and the skipped ones are left out
static void TestWritesLayout(void) {
    PadSetupInput inputs[PAD_N64_CONTROL_COUNT];
    char line[PAD_LAYOUT_LINE_MAX];

    SDL_zeroa(inputs);
    SetInput(&inputs[PAD_CONTROL_A], PAD_SETUP_INPUT_BUTTON, 0, 0);
    SetInput(&inputs[PAD_CONTROL_B], PAD_SETUP_INPUT_BUTTON, 1, 0);
    SetInput(&inputs[PAD_CONTROL_Z], PAD_SETUP_INPUT_AXIS_WHOLE, 4, 0);
    SetInput(&inputs[PAD_CONTROL_START], PAD_SETUP_INPUT_BUTTON, 9, 0);
    SetInput(&inputs[PAD_CONTROL_R], PAD_SETUP_INPUT_AXIS_WHOLE_INVERTED, 5, 0);
    SetInput(&inputs[PAD_CONTROL_C_UP], PAD_SETUP_INPUT_AXIS_MINUS, 3, 0);
    SetInput(&inputs[PAD_CONTROL_D_LEFT], PAD_SETUP_INPUT_HAT, 0, SDL_HAT_LEFT);
    SetInput(&inputs[PAD_CONTROL_STICK_UP], PAD_SETUP_INPUT_AXIS_PLUS, 1, 0);
    EXPECT(WritePadLayout(GUID_A, "Pad, with a comma", "Linux", inputs, line, sizeof(line)));
    EXPECT_STRING(
        line,
        GUID_A ",Pad  with a comma,a:b0,x:b1,lefttrigger:a4,start:b9,rightshoulder:a5~,"
               "-righty:-a3,dpleft:h0.8,-lefty:+a1,platform:Linux,"
    );

    // A line that doesn't fit is refused
    EXPECT(!WritePadLayout(GUID_A, "Pad", "Linux", inputs, line, 40));
}

static SDL_Event MakeAxisEvent(int axis, int value) {
    SDL_Event event;

    SDL_zero(event);
    event.type = SDL_EVENT_JOYSTICK_AXIS_MOTION;
    event.jaxis.axis = (Uint8)axis;
    event.jaxis.value = (Sint16)value;
    return event;
}

// Buttons going down and hats going one way are taken; an axis is taken
// past half way from where it rests, by which way it went, or whole for one
// that rests at an end, as a trigger does
static void TestReadsInputs(void) {
    const Sint16 rests[3] = {0, -32768, 32767};
    PadSetupInput input;
    SDL_Event event;

    SDL_zero(event);
    event.type = SDL_EVENT_JOYSTICK_BUTTON_DOWN;
    event.jbutton.button = 7;
    EXPECT(ReadPadSetupInput(&event, rests, 3, &input));
    EXPECT(input.kind == PAD_SETUP_INPUT_BUTTON && input.index == 7);
    event.type = SDL_EVENT_JOYSTICK_BUTTON_UP;
    EXPECT(!ReadPadSetupInput(&event, rests, 3, &input));

    SDL_zero(event);
    event.type = SDL_EVENT_JOYSTICK_HAT_MOTION;
    event.jhat.hat = 1;
    event.jhat.value = SDL_HAT_DOWN;
    EXPECT(ReadPadSetupInput(&event, rests, 3, &input));
    EXPECT(input.kind == PAD_SETUP_INPUT_HAT && input.index == 1 && input.hatValue == SDL_HAT_DOWN);
    event.jhat.value = SDL_HAT_RIGHTDOWN;
    EXPECT(!ReadPadSetupInput(&event, rests, 3, &input));
    event.jhat.value = SDL_HAT_CENTERED;
    EXPECT(!ReadPadSetupInput(&event, rests, 3, &input));

    event = MakeAxisEvent(0, 12000);
    EXPECT(!ReadPadSetupInput(&event, rests, 3, &input));
    event = MakeAxisEvent(0, 30000);
    EXPECT(ReadPadSetupInput(&event, rests, 3, &input));
    EXPECT(input.kind == PAD_SETUP_INPUT_AXIS_PLUS && input.index == 0);
    event = MakeAxisEvent(0, -30000);
    EXPECT(ReadPadSetupInput(&event, rests, 3, &input));
    EXPECT(input.kind == PAD_SETUP_INPUT_AXIS_MINUS);

    // A trigger resting at the bottom, halfway down, is still short
    event = MakeAxisEvent(1, -20000);
    EXPECT(!ReadPadSetupInput(&event, rests, 3, &input));
    event = MakeAxisEvent(1, 10000);
    EXPECT(ReadPadSetupInput(&event, rests, 3, &input));
    EXPECT(input.kind == PAD_SETUP_INPUT_AXIS_WHOLE && input.index == 1);
    event = MakeAxisEvent(2, -10000);
    EXPECT(ReadPadSetupInput(&event, rests, 3, &input));
    EXPECT(input.kind == PAD_SETUP_INPUT_AXIS_WHOLE_INVERTED && input.index == 2);

    // An axis that the device hasn't got
    event = MakeAxisEvent(3, 30000);
    EXPECT(!ReadPadSetupInput(&event, rests, 3, &input));
}

static char *ReadLayoutFile(void) {
    char *text = SDL_LoadFile(LAYOUT_PATH, NULL);

    EXPECT(text != NULL);
    return (text != NULL) ? text : SDL_strdup("");
}

// A layout takes the place of the same controller's on the same platform,
// and leaves the others and the comments be; a removal takes it out
static void TestStoresLayouts(void) {
    char *text;

    (void)SDL_RemovePath(LAYOUT_PATH);
    EXPECT(StorePadLayout(LAYOUT_PATH, GUID_A, "Linux", GUID_A ",One,a:b0,platform:Linux,"));
    EXPECT(StorePadLayout(LAYOUT_PATH, GUID_B, "Linux", GUID_B ",Two,a:b1,platform:Linux,"));
    EXPECT(StorePadLayout(LAYOUT_PATH, GUID_A, "Windows", GUID_A ",One,a:b2,platform:Windows,"));
    EXPECT(StorePadLayout(LAYOUT_PATH, GUID_A, "Linux", GUID_A ",One,a:b3,platform:Linux,"));
    text = ReadLayoutFile();
    EXPECT(text[0] == '#');
    EXPECT(SDL_strstr(text, "a:b0") == NULL);
    EXPECT(SDL_strstr(text, GUID_B ",Two,a:b1,platform:Linux,\n") != NULL);
    EXPECT(SDL_strstr(text, GUID_A ",One,a:b2,platform:Windows,\n") != NULL);
    EXPECT(SDL_strstr(text, GUID_A ",One,a:b3,platform:Linux,\n") != NULL);
    SDL_free(text);

    EXPECT(StorePadLayout(LAYOUT_PATH, GUID_B, "Linux", NULL));
    text = ReadLayoutFile();
    EXPECT(SDL_strstr(text, GUID_B) == NULL);
    EXPECT(SDL_strstr(text, GUID_A ",One,a:b3,platform:Linux,\n") != NULL);
    SDL_free(text);
    (void)SDL_RemovePath(LAYOUT_PATH);
}

// --- A whole setup ---

typedef struct VirtualDevice {
    SDL_JoystickID id;
    SDL_Joystick *joystick;
} VirtualDevice;

// Plugs in a controller of 8 buttons, 4 axes and a hat that SDL has no
// layout for, or a gamepad that it has one for
static void AttachDevice(VirtualDevice *device, bool isGamepad, Uint16 product) {
    SDL_VirtualJoystickDesc desc;

    SDL_zerop(device);
    SDL_INIT_INTERFACE(&desc);
    desc.vendor_id = 0xFFFF;
    desc.product_id = product;
    if (isGamepad) {
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
        desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
        desc.name = "pad_setup_test gamepad";
    }
    else {
        desc.type = SDL_JOYSTICK_TYPE_UNKNOWN;
        desc.naxes = 4;
        desc.nbuttons = 8;
        desc.nhats = 1;
        desc.name = "pad_setup_test adapter";
    }

    device->id = SDL_AttachVirtualJoystick(&desc);
    EXPECT(device->id != 0);
    device->joystick = SDL_OpenJoystick(device->id);
    EXPECT(device->joystick != NULL);
}

static void DetachDevice(VirtualDevice *device) {
    SDL_CloseJoystick(device->joystick);
    EXPECT(SDL_DetachVirtualJoystick(device->id));
}

// Hands the events that SDL has to the setup, as main.c does, and to the
// controllers' ports
static void PumpEvents(void) {
    SDL_Event event;

    SDL_UpdateJoysticks();
    while (SDL_PollEvent(&event)) {
        if (HandlePadSetupEvent(&event)) {
            continue;
        }

        if (event.type == SDL_EVENT_JOYSTICK_ADDED) {
            ConnectJoystick(event.jdevice.which);
        }
        else if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
            ConnectGamepad(event.gdevice.which);
        }
        else if (event.type == SDL_EVENT_JOYSTICK_REMOVED) {
            DisconnectJoystick(event.jdevice.which);
        }
        else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            DisconnectGamepad(event.gdevice.which);
        }
    }
}

static void PressButton(VirtualDevice *device, int button) {
    EXPECT(SDL_SetJoystickVirtualButton(device->joystick, button, true));
    PumpEvents();
    EXPECT(SDL_SetJoystickVirtualButton(device->joystick, button, false));
    PumpEvents();
}

static void PushAxis(VirtualDevice *device, int axis, int value) {
    EXPECT(SDL_SetJoystickVirtualAxis(device->joystick, axis, (Sint16)value));
    PumpEvents();
    EXPECT(SDL_SetJoystickVirtualAxis(device->joystick, axis, 0));
    PumpEvents();
}

static void PushHat(VirtualDevice *device, Uint8 value) {
    EXPECT(SDL_SetJoystickVirtualHat(device->joystick, 0, value));
    PumpEvents();
    EXPECT(SDL_SetJoystickVirtualHat(device->joystick, 0, SDL_HAT_CENTERED));
    PumpEvents();
}

static int GetSetupStep(void) {
    PadSetupState state;

    DescribePadSetup(&state);
    return state.step;
}

// The listing of a controller, which a real one plugged in can't upset
static bool FindController(SDL_JoystickID id, ControllerInfo *info) {
    ControllerInfo controllers[16];
    const int count = ListControllers(controllers, 16);

    for (int i = 0; i < count; i++) {
        if (controllers[i].id == id) {
            *info = controllers[i];
            return true;
        }
    }

    return false;
}

static OSContPad ReadPort(int port) {
    OSContPad pad;

    UpdateControllers();
    PcReadControllerPad(port, &pad);
    return pad;
}

// A controller that SDL has no layout for is listed as not set up; its setup
// takes a control from each press, leaves out a skipped one, and makes it a
// gamepad that plays the game by the default bindings, its upside-down
// stick the right way up, and its layout saved for the next time
static void TestSetsUpUnknownController(void) {
    VirtualDevice device;
    ControllerInfo info;
    PadSetupState state;
    OSContPad pad;
    char *text;

    (void)SDL_RemovePath(LAYOUT_PATH);
    LoadPadLayouts(LAYOUT_PATH);
    InitControllers();
    AttachDevice(&device, false, 0xFFF0);
    PumpEvents();
    EXPECT(!SDL_IsGamepad(device.id));
    EXPECT(FindController(device.id, &info));
    EXPECT(info.port == -1 && !info.hasSavedLayout);

    EXPECT(BeginPadSetup(device.id));
    EXPECT(IsPadSetupWaiting());
    PressButton(&device, 0); // A
    // The same button again doesn't give B, which waits on
    PressButton(&device, 0);
    EXPECT(GetSetupStep() == PAD_CONTROL_B);
    PressButton(&device, 1); // B
    PressButton(&device, 2); // Z
    PressButton(&device, 3); // Start
    PressButton(&device, 4); // L
    PressButton(&device, 5); // R
    PushAxis(&device, 3, -32767); // C Up
    PushAxis(&device, 3, 32767); // C Down
    PushAxis(&device, 2, -32767); // C Left
    PushAxis(&device, 2, 32767); // C Right
    PushHat(&device, SDL_HAT_UP);
    PushHat(&device, SDL_HAT_DOWN);
    PushHat(&device, SDL_HAT_LEFT);
    SkipPadSetupStep(); // D-pad Right
    // The stick reads upside down: up is positive
    PushAxis(&device, 1, 32767);
    PushAxis(&device, 1, -32767);
    PushAxis(&device, 0, -32767);
    EXPECT(GetSetupStep() == PAD_CONTROL_STICK_RIGHT);
    PushAxis(&device, 0, 32767);

    DescribePadSetup(&state);
    EXPECT(state.status == PAD_SETUP_DONE);
    EXPECT(!IsPadSetupWaiting());
    EXPECT(SDL_IsGamepad(device.id));
    EXPECT(FindController(device.id, &info));
    EXPECT(info.port == 0 && info.hasSavedLayout);

    // It plays by the default bindings
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 0, true));
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 2, true));
    EXPECT(SDL_SetJoystickVirtualAxis(device.joystick, 3, -32767));
    EXPECT(SDL_SetJoystickVirtualHat(device.joystick, 0, SDL_HAT_LEFT));
    EXPECT(SDL_SetJoystickVirtualAxis(device.joystick, 1, 32767));
    PumpEvents();
    pad = ReadPort(0);
    EXPECT(pad.button == (A_BUTTON | Z_TRIG | U_CBUTTONS | L_JPAD));
    EXPECT(pad.stick_x == 0 && pad.stick_y == PAD_STICK_RANGE_MAX);
    // The skipped D-pad Right plays nothing
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 0, false));
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 2, false));
    EXPECT(SDL_SetJoystickVirtualAxis(device.joystick, 3, 0));
    EXPECT(SDL_SetJoystickVirtualHat(device.joystick, 0, SDL_HAT_RIGHT));
    EXPECT(SDL_SetJoystickVirtualAxis(device.joystick, 1, -32767));
    EXPECT(SDL_SetJoystickVirtualAxis(device.joystick, 0, -32767));
    PumpEvents();
    pad = ReadPort(0);
    EXPECT(pad.button == 0);
    // Down and left, within the N64's range, in the stick's own direction
    EXPECT(pad.stick_x < -50 && pad.stick_y < -50 && pad.stick_x == pad.stick_y);

    // The file has its layout, which forgetting takes out
    text = ReadLayoutFile();
    EXPECT(SDL_strstr(text, "pad_setup_test adapter,a:b0,x:b1,lefttrigger:b2,") != NULL);
    EXPECT(SDL_strstr(text, "-lefty:+a1,+lefty:-a1,-leftx:-a0,+leftx:+a0,") != NULL);
    EXPECT(SDL_strstr(text, "dpright") == NULL);
    SDL_free(text);
    EXPECT(HasSavedPadLayout(device.id));
    EXPECT(ForgetPadLayout(device.id));
    EXPECT(!HasSavedPadLayout(device.id));
    text = ReadLayoutFile();
    EXPECT(SDL_strstr(text, "pad_setup_test adapter") == NULL);
    SDL_free(text);

    ShutdownControllers();
    DetachDevice(&device);
    PumpEvents();
    (void)SDL_RemovePath(LAYOUT_PATH);
}

// While a setup waits, no controller plays the game, and the controllers'
// events go to the setup alone; Escape cancels it, changing nothing, and a
// controller going away ends it
static void TestSetupHoldsBackAndCancels(void) {
    VirtualDevice gamepad;
    VirtualDevice device;
    PadSetupState state;
    SDL_Event event;

    (void)SDL_RemovePath(LAYOUT_PATH);
    LoadPadLayouts(LAYOUT_PATH);
    InitControllers();
    AttachDevice(&gamepad, true, 0xFFF1);
    AttachDevice(&device, false, 0xFFF2);
    PumpEvents();
    EXPECT(SDL_IsGamepad(gamepad.id) && !SDL_IsGamepad(device.id));

    EXPECT(BeginPadSetup(device.id));
    EXPECT(SDL_SetJoystickVirtualButton(gamepad.joystick, SDL_GAMEPAD_BUTTON_SOUTH, true));
    PumpEvents();
    EXPECT(ReadPort(0).button == 0);
    EXPECT(GetSetupStep() == PAD_CONTROL_A);

    SDL_zero(event);
    event.type = SDL_EVENT_KEY_DOWN;
    event.key.scancode = SDL_SCANCODE_ESCAPE;
    EXPECT(HandlePadSetupEvent(&event));
    DescribePadSetup(&state);
    EXPECT(state.status == PAD_SETUP_CANCELLED);
    EXPECT(!SDL_IsGamepad(device.id));
    EXPECT(SDL_LoadFile(LAYOUT_PATH, NULL) == NULL);
    // The gamepad plays again
    EXPECT(ReadPort(0).button == A_BUTTON);

    EXPECT(BeginPadSetup(device.id));
    PressButton(&device, 0);
    ShutdownControllers();
    DetachDevice(&device);
    PumpEvents();
    DescribePadSetup(&state);
    EXPECT(state.status == PAD_SETUP_FAILED);
    EXPECT(SDL_LoadFile(LAYOUT_PATH, NULL) == NULL);
    DetachDevice(&gamepad);
    PumpEvents();
}

// raphnet's N64 adapters come with a layout, under the GUID that SDL gives
// a USB joystick, for each mode that takes an N64 controller but not the
// GameCube-only ones; their buttons and stick play as the N64's
static void TestRaphnetLayout(void) {
    SDL_GUID guid;
    char *mapping;
    char *virtualMapping;
    const char *comma;
    VirtualDevice device;
    SDL_VirtualJoystickDesc desc;
    OSContPad pad;
    char guidText[33];

    (void)SDL_RemovePath(LAYOUT_PATH);
    LoadPadLayouts(LAYOUT_PATH);
    guid = SDL_StringToGUID("030000009b2800006000000000000000");
    mapping = SDL_GetGamepadMappingForGUID(guid);
    EXPECT(mapping != NULL && SDL_strstr(mapping, "raphnet N64 adapter") != NULL);
    SDL_free(mapping);
    // The dual N64 adapter of firmware 3.6, and an older single one
    mapping = SDL_GetGamepadMappingForGUID(SDL_StringToGUID("030000009b2800006400000000000000"));
    EXPECT(mapping != NULL && SDL_strstr(mapping, "raphnet") != NULL);
    SDL_free(mapping);
    mapping = SDL_GetGamepadMappingForGUID(SDL_StringToGUID("030000009b2800001700000000000000"));
    EXPECT(mapping != NULL && SDL_strstr(mapping, "raphnet") != NULL);
    SDL_free(mapping);
    // GameCube-only mode
    mapping = SDL_GetGamepadMappingForGUID(SDL_StringToGUID("030000009b2800006200000000000000"));
    EXPECT(mapping == NULL || SDL_strstr(mapping, "raphnet") == NULL);
    SDL_free(mapping);

    // A virtual device laid out the same, as SDL can't make one on the USB bus
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_UNKNOWN;
    desc.vendor_id = 0xFFFF;
    desc.product_id = 0xFFF3;
    desc.naxes = 6;
    desc.nbuttons = 16;
    desc.name = "pad_setup_test raphnet";
    device.id = SDL_AttachVirtualJoystick(&desc);
    EXPECT(device.id != 0);
    mapping = SDL_GetGamepadMappingForGUID(guid);
    comma = (mapping != NULL) ? SDL_strchr(mapping, ',') : NULL;
    EXPECT(comma != NULL);
    SDL_GUIDToString(SDL_GetJoystickGUIDForID(device.id), guidText, sizeof(guidText));
    EXPECT(SDL_asprintf(&virtualMapping, "%s%s", guidText, (comma != NULL) ? comma : ",") > 0);
    EXPECT(SDL_AddGamepadMapping(virtualMapping) >= 0);
    SDL_free(virtualMapping);
    SDL_free(mapping);
    device.joystick = SDL_OpenJoystick(device.id);
    EXPECT(device.joystick != NULL && SDL_IsGamepad(device.id));
    InitControllers();
    PumpEvents();

    // A, C Up, C Left, D-pad Right and the stick right and down, as the
    // adapter gives an N64 value of 40 right and 80 down
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 0, true));
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 6, true));
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 8, true));
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 13, true));
    EXPECT(SDL_SetJoystickVirtualAxis(device.joystick, 0, 16384));
    EXPECT(SDL_SetJoystickVirtualAxis(device.joystick, 1, 32767));
    PumpEvents();
    pad = ReadPort(0);
    EXPECT(pad.button == (A_BUTTON | U_CBUTTONS | L_CBUTTONS | R_JPAD));
    // The default shape keeps a diagonal within the circle
    EXPECT(pad.stick_x > 20 && pad.stick_y < -60);
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 0, false));
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 6, false));
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 8, false));
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 13, false));
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 1, true));
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 2, true));
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 7, true));
    EXPECT(SDL_SetJoystickVirtualButton(device.joystick, 9, true));
    EXPECT(SDL_SetJoystickVirtualAxis(device.joystick, 0, 0));
    EXPECT(SDL_SetJoystickVirtualAxis(device.joystick, 1, 0));
    PumpEvents();
    pad = ReadPort(0);
    EXPECT(pad.button == (B_BUTTON | Z_TRIG | D_CBUTTONS | R_CBUTTONS));
    EXPECT(pad.stick_x == 0 && pad.stick_y == 0);

    ShutdownControllers();
    DetachDevice(&device);
    PumpEvents();
}

int main(void) {
    // Only the virtual devices are gamepads, so that a real one plugged in
    // takes no port
    (void)SDL_SetHint(
        SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT,
        "0xFFFF/0xFFF0,0xFFFF/0xFFF1,0xFFFF/0xFFF2,0xFFFF/0xFFF3"
    );
    (void)SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        SDL_Log("Can't start SDL's gamepads: %s", SDL_GetError());
        return 77;
    }

    TestWritesLayout();
    TestReadsInputs();
    TestStoresLayouts();
    TestSetsUpUnknownController();
    TestSetupHoldsBackAndCancels();
    TestRaphnetLayout();
    SDL_Quit();
    return ReportTestResults("pad_setup_test");
}
