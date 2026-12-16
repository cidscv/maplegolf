/*
 * raphnetraw: reading N64 controllers straight through raphnet's USB
 * adapters, rather than as the joysticks that the adapters make of them,
 * so that the game gets each controller's own buttons and stick, its full
 * throw and all, as a real N64 would.
 *
 * Besides its joystick, each adapter has a second HID interface that takes
 * the N64's own commands for a controller port and gives back the
 * controller's answer (raphnet's gc_n64_usb-v3 firmware, hiddata.c, and
 * its raphnetraw plugins for emulators document it). A feature report
 * sends a command: report 0, then RQ_GCN64_RAW_SI_COMMAND (0x80), the
 * port, the command's length and the command; the answer comes back by
 * polling the feature report, which is empty until it's ready: 0x80, the
 * port, the answer's length and the answer. The N64's status command, 0x01,
 * answers with four bytes: the buttons, high byte first, as libultra has
 * them, then the stick's x and y.
 *
 * The adapter keeps polling the controller for its joystick meanwhile, so
 * that still plays the menus. A thread of its own reads each port in a
 * loop, so that the USB's round trips never hold up a frame, and the game
 * takes the latest answer.
 */

#ifndef PORT_PLATFORM_RAPHNET_H
#define PORT_PLATFORM_RAPHNET_H

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stddef.h>
#include <ultra64.h>

#define RAPHNET_VENDOR_ID 0x289B
// The feature report's size after its ID: 63 bytes from firmware 3.4, and
// 40 before
#define RAPHNET_REPORT_SIZE 63
#define RAPHNET_OLD_REPORT_SIZE 40

// What an adapter's product ID and interface number say of it: the HID
// interface that takes commands, and how many controller ports it has
typedef struct RaphnetModel {
    int channelCount; // 0 when it's no adapter that takes commands
    int reportSize;
} RaphnetModel;

// The adapter, by its USB product ID, if this is its command interface
RaphnetModel FindRaphnetModel(Uint16 product, int interfaceNumber);

// --- One command's exchange, over any transport ---

// Sends a feature report, with its ID first, and gets one back into buffer,
// giving its length with the ID, 0 for none yet, or -1 for a failure
typedef struct RaphnetIo {
    void *context;
    int (*send)(void *context, const Uint8 *report, size_t size);
    int (*receive)(void *context, Uint8 *buffer, size_t size);
} RaphnetIo;

typedef enum RaphnetRead {
    RAPHNET_READ_FAILED, // The adapter didn't take the command, or answer
    RAPHNET_READ_NO_CONTROLLER, // Nothing answered on the port
    RAPHNET_READ_OK,
} RaphnetRead;

// Sends one of the N64's commands to a port's controller, and gives its
// answer's length, up to answerSize, 0 for no answer, or -1 if the adapter
// failed
int ExchangeRaphnetCommand(
    const RaphnetIo *io,
    int reportSize,
    int channel,
    const Uint8 *command,
    int commandLength,
    Uint8 *answer,
    int answerSize
);

// Asks a port's controller for its status, and gives its buttons and stick
RaphnetRead ReadRaphnetStatus(const RaphnetIo *io, int reportSize, int channel, OSContPad *pad);

// --- The adapters plugged in ---

// How a controller's claim on an adapter's port fares
typedef enum RaphnetState {
    RAPHNET_WAITING, // No adapter's port yet: it's looked for every so often
    RAPHNET_SILENT, // A port, but no controller answering steadily on it yet
    RAPHNET_READING, // Its controller has answered steadily
} RaphnetState;

// Asks for a port of an adapter with this product ID, and serial if it's
// known, which no other claim has; the thread finds and opens the
// adapters, again every so often while a claim has no port, as when its
// adapter failed, and keeps the claim's port by the adapter's serial. Gives
// the claim's handle, or -1 if there's no room or no thread.
int ClaimRaphnetChannel(Uint16 product, const char *serial);
void ReleaseRaphnetChannel(int handle);

// The claim's controller's latest status, once it has answered steadily
// for a moment, or false while it hasn't, or has stopped
bool ReadRaphnetChannel(int handle, OSContPad *pad);
RaphnetState GetRaphnetState(int handle);

// The longest command: a pak write's, of its code, address and 32 bytes
#define RAPHNET_COMMAND_MAX 35

// Has the reader send one of the N64's commands to the claim's controller,
// as for a Transfer Pak, before its next read; once the answer, up to
// answerSize, is in answer and its length in answerLength, 0 for none,
// calls done from the reader's thread. Gives false, starting nothing, if
// the claim has no port or a command already waits.
bool StartRaphnetCommand(
    int handle,
    const Uint8 *command,
    int commandLength,
    Uint8 *answer,
    int answerSize,
    int *answerLength,
    void (*done)(void *context),
    void *doneContext
);

// Closes every adapter, ends the claims and stops the thread
void StopRaphnetAdapters(void);

// --- For tests: what stands in for SDL's HID, and its timings ---

#define RAPHNET_PATH_SIZE 256
#define RAPHNET_SERIAL_SIZE 64

typedef struct RaphnetFound {
    Uint16 product;
    int interfaceNumber;
    char serial[RAPHNET_SERIAL_SIZE];
    char path[RAPHNET_PATH_SIZE];
} RaphnetFound;

typedef struct RaphnetBackend {
    // Lists the vendor's HID interfaces, up to max, giving how many
    int (*find)(RaphnetFound *found, int max);
    void *(*open)(const char *path); // NULL, with SDL's error set, if it can't
    void (*close)(void *device);
    int (*send)(void *device, const Uint8 *report, size_t size);
    int (*receive)(void *device, Uint8 *buffer, size_t size);
    // The waits after each failed look for adapters in turn, the last
    // repeated, and how long a controller answers before it counts
    Uint64 retryNs[4];
    Uint64 steadyNs;
} RaphnetBackend;

// Uses the backend from the next claim on, or SDL's HID with NULL; only
// while no claim is held
void SetRaphnetBackend(const RaphnetBackend *backend);

#endif
