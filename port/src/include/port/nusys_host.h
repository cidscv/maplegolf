/*
 * What the port's NuSystem needs from the rest of the port: a renderer to
 * run the game's display lists, the host's controllers, and somewhere to
 * keep the cartridge's save memory. The platform layer provides them; the
 * tests provide doubles.
 */

#ifndef PORT_NUSYS_HOST_H
#define PORT_NUSYS_HOST_H

#include <stdbool.h>
#include <ultra64.h>

// The cartridge's battery-backed SRAM
#define PC_SRAM_SIZE 0x8000

// Runs a graphics task's display list to its end, as the RSP and RDP
// would, drawing into the color images that it names
// Runs a graphics task's display list, which draws into the frame buffer
// at framebuffer, and with endsFrame finishes a frame to show
void PcRunGfxTask(Gfx *displayList, u32 size, const void *framebuffer, bool endsFrame);

// A bit for each controller port with a controller in it
u8 PcGetConnectedControllers(void);

// The state of the controller in a port: zeros for an empty port
void PcReadControllerPad(int port, OSContPad *pad);

// Whether the controller in a port can rumble, and turning its motor on
// and off
int PcHasRumble(int port);
void PcSetRumble(int port, int isOn);

// Sends one of the N64's controller commands, such as a Transfer Pak's
// read or write, to the controller in a port, as the N64's serial
// interface does, and sends a message to queue once the answer, up to
// answerSize bytes, is in answer and its length in answerLength, 0 for
// none. Gives false at once, sending nothing, for a port whose controller
// can't be reached so; most can't.
bool PcStartControllerCommand(
    int port,
    const u8 *command,
    int commandSize,
    u8 *answer,
    int answerSize,
    int *answerLength,
    OSMesgQueue *queue
);

// Sends a message to queue after the time, as the N64's timers would
void PcStartTimer(u32 microseconds, OSMesgQueue *queue);

// Keeps a copy of a Game Boy cartridge's save memory, which the game is
// about to write to for the first time; false if it can't
bool PcBackUpGameBoySave(const u8 *save, u32 size);

// Fills image with the save memory kept from before, or leaves it alone
// when there is none
void PcLoadSaveMemory(u8 *image, u32 size);

// Keeps the save memory for the next run
void PcStoreSaveMemory(const u8 *image, u32 size);

// Starts the game on NuSystem's main thread: the N64's nuBoot. The main
// thread runs mainproc, which the game defines. The reset button is
// PcRaiseEvent(OS_EVENT_PRENMI).
void PcBootNuSystem(void);

#endif
