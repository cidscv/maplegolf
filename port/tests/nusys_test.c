/*
 * Tests of the port's NuSystem: the ring of frame buffers that the game
 * switches between two and three of, the pacing of the frames shown, the
 * screen coming on, the save memory and the controllers.
 *
 * The test's main thread plays the hardware: it raises the retraces, as
 * the platform layer does, and the game's main thread runs the checks.
 */

#include <SDL3/SDL.h>
#include <framebuffer_count.h>
#include <nusys.h>

#include "port/nusys_host.h"
#include "port/os_host.h"
#include "test_support.h"

#define FRAMEBUFFER_SIZE (SCREEN_WIDTH_FOR_TEST * SCREEN_HEIGHT_FOR_TEST)
#define SCREEN_WIDTH_FOR_TEST 320
#define SCREEN_HEIGHT_FOR_TEST 240
#define FAKE_ROM_SIZE 0x1000

// The depth buffer that NuSystem moves, which game.h declares for the game
extern u16 *g_DepthBuffer;

static u16 f_Framebuffers[3][FRAMEBUFFER_SIZE];
static u16 *f_FramebufferList[3] = {f_Framebuffers[0], f_Framebuffers[1], f_Framebuffers[2]};
static SDL_Semaphore *f_TestDone;
static SDL_AtomicInt f_RetracesWanted;
static int f_GfxTaskCount;
static void *f_DrawnFramebuffer;
static int f_ShownDrawCount;
static u8 f_StoredSram[PC_SRAM_SIZE];
static int f_StoreCount;
static OSContPad f_Pads[4];
static int f_MotorOn[4];
static u8 f_Rom[FAKE_ROM_SIZE];

// Link seams: what the platform provides
void PcRunGfxTask(Gfx *displayList, u32 size, const void *framebuffer, bool endsFrame) {
    (void)framebuffer;
    (void)endsFrame;
    (void)displayList;
    (void)size;
    f_GfxTaskCount++;
    if (osViGetCurrentFramebuffer() == f_DrawnFramebuffer ||
        osViGetNextFramebuffer() == f_DrawnFramebuffer) {
        f_ShownDrawCount++;
    }
}

u8 PcGetConnectedControllers(void) {
    return 0x05;
}

void PcReadControllerPad(int port, OSContPad *pad) {
    *pad = f_Pads[port];
}

int PcHasRumble(int port) {
    return port == 0;
}

void PcSetRumble(int port, int isOn) {
    f_MotorOn[port] = isOn;
}

void PcLoadSaveMemory(u8 *image, u32 size) {
    SDL_memcpy(image, f_StoredSram, size);
}

void PcStoreSaveMemory(const u8 *image, u32 size) {
    SDL_memcpy(f_StoredSram, image, size);
    f_StoreCount++;
}

// --- A Transfer Pak with a Game Boy cartridge, in the second port ---

#define PAK_PORT 1
#define GB_ROM_SIZE 0x8000
#define GB_RAM_SIZE 0x2000

typedef struct FakeTransferPak {
    int isPowered;
    int isAccessOn;
    u8 bank;
    int isRamEnabled;
    int badCrcAnswers; // The next answers with a wrong CRC, as on a bad line
    u8 rom[GB_ROM_SIZE];
    u8 ram[GB_RAM_SIZE];
} FakeTransferPak;

static FakeTransferPak f_Pak;
static int f_BackupCount;
static int f_IsBackupRefused;
static u8 f_Backup[GB_RAM_SIZE];

static u8 ReadGameBoy(u32 address) {
    if (address < GB_ROM_SIZE) {
        return f_Pak.rom[address];
    }

    if (address >= 0xA000 && address < 0xA000 + GB_RAM_SIZE && f_Pak.isRamEnabled) {
        return f_Pak.ram[address - 0xA000];
    }

    return 0xFF;
}

static void WriteGameBoy(u32 address, u8 value) {
    if (address < 0x2000) {
        f_Pak.isRamEnabled = (value & 0x0F) == 0x0A;
    }
    else if (address >= 0xA000 && address < 0xA000 + GB_RAM_SIZE && f_Pak.isRamEnabled) {
        f_Pak.ram[address - 0xA000] = value;
    }
}

// A block of the pak's address space: its power, bank and status
// registers, and its window on the cartridge
static void ReadPakSpace(u32 address, u8 *block) {
    for (int i = 0; i < 32; i++) {
        if (address >= 0xC000) {
            block[i] = f_Pak.isAccessOn ?
                ReadGameBoy(((u32)f_Pak.bank * 0x4000) + (address - 0xC000) + (u32)i) :
                0;
        }
        else if (address >= 0xB000) {
            block[i] = (u8)(OS_GBPAK_GBCART_ON | (f_Pak.isAccessOn ? 0x09 : 0));
        }
        else if (address >= 0xA000) {
            block[i] = f_Pak.bank;
        }
        else if (address >= 0x8000) {
            block[i] = f_Pak.isPowered ? 0x84 : 0x00;
        }
        else {
            block[i] = 0;
        }
    }
}

static void WritePakSpace(u32 address, const u8 *block) {
    if (address >= 0xC000) {
        for (int i = 0; i < 32; i++) {
            WriteGameBoy(((u32)f_Pak.bank * 0x4000) + (address - 0xC000) + (u32)i, block[i]);
        }
    }
    else if (address >= 0xB000) {
        f_Pak.isAccessOn = block[0] & 1;
    }
    else if (address >= 0xA000) {
        f_Pak.bank = block[0];
    }
    else if (address >= 0x8000) {
        f_Pak.isPowered = block[0] == 0x84;
    }
}

// libultra's data CRC, written plainly
static u8 DataCrc(const u8 *data) {
    u8 crc = 0;

    for (int i = 0; i < 32; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) {
            crc = (u8)((crc & 0x80) ? ((crc << 1) ^ 0x85) : (crc << 1));
        }
    }

    return crc;
}

bool PcStartControllerCommand(
    int port,
    const u8 *command,
    int commandSize,
    u8 *answer,
    int answerSize,
    int *answerLength,
    OSMesgQueue *queue
) {
    // A block read's or write's address, which a status command hasn't got
    const u32 address = (commandSize >= 3) ? (((u32)command[1] << 8 | command[2]) & ~0x1Fu) : 0;

    if (port != PAK_PORT) {
        return false;
    }

    *answerLength = 0;
    if (command[0] == 0x00 && commandSize == 1 && answerSize >= 3) {
        answer[0] = 0x05;
        answer[1] = 0x00;
        answer[2] = 0x01;
        *answerLength = 3;
    }
    else if (command[0] == 0x02 && commandSize == 3 && answerSize >= 33) {
        ReadPakSpace(address, answer);
        answer[32] = (u8)(DataCrc(answer) ^ (f_Pak.badCrcAnswers > 0 ? 0xFF : 0));
        f_Pak.badCrcAnswers -= (f_Pak.badCrcAnswers > 0);
        *answerLength = 33;
    }
    else if (command[0] == 0x03 && commandSize == 35 && answerSize >= 1) {
        WritePakSpace(address, command + 3);
        answer[0] = DataCrc(command + 3);
        *answerLength = 1;
    }

    (void)osSendMesg(queue, NULL, OS_MESG_NOBLOCK);
    return true;
}

void PcStartTimer(u32 microseconds, OSMesgQueue *queue) {
    (void)microseconds;
    (void)osSendMesg(queue, NULL, OS_MESG_NOBLOCK);
}

bool PcBackUpGameBoySave(const u8 *save, u32 size) {
    if (f_IsBackupRefused) {
        return false;
    }

    f_BackupCount++;
    SDL_memcpy(f_Backup, save, SDL_min(size, sizeof(f_Backup)));
    return size == GB_RAM_SIZE;
}

// Mario Golf's cartridge: the logo that the Game Boy checks, the title and
// company that the game checks, the header's checksum, and a save
static void InsertFakeCartridge(void) {
    static const u8 logo[48] = {
        0xCE,
        0xED,
        0x66,
        0x66,
        0xCC,
        0x0D,
        0x00,
        0x0B,
        0x03,
        0x73,
        0x00,
        0x83,
        0x00,
        0x0C,
        0x00,
        0x0D,
        0x00,
        0x08,
        0x11,
        0x1F,
        0x88,
        0x89,
        0x00,
        0x0E,
        0xDC,
        0xCC,
        0x6E,
        0xE6,
        0xDD,
        0xDD,
        0xD9,
        0x99,
        0xBB,
        0xBB,
        0x67,
        0x63,
        0x6E,
        0x0E,
        0xEC,
        0xCC,
        0xDD,
        0xDC,
        0x99,
        0x9F,
        0xBB,
        0xB9,
        0x33,
        0x3E,
    };
    u8 sum = 0;

    SDL_zero(f_Pak);
    SDL_memcpy(f_Pak.rom + 0x104, logo, sizeof(logo));
    SDL_memcpy(f_Pak.rom + 0x134, "MARIO GOLF\0AWXE", 16);
    f_Pak.rom[0x144] = '0';
    f_Pak.rom[0x145] = '1';
    f_Pak.rom[0x147] = 0x1B; // MBC5 with RAM and a battery
    f_Pak.rom[0x149] = 0x02; // 8 KB of RAM
    f_Pak.rom[0x14E] = 0x12;
    f_Pak.rom[0x14F] = 0x34;
    for (int i = 0x134; i < 0x14D; i++) {
        sum = (u8)(sum + f_Pak.rom[i]);
    }

    f_Pak.rom[0x14D] = (u8)(-(sum + 0x19));
    for (int i = 0; i < GB_RAM_SIZE; i++) {
        f_Pak.ram[i] = (u8)(i * 7 + 3);
    }

    f_BackupCount = 0;
    f_IsBackupRefused = 0;
}

// Asks the hardware for retraces and waits until the scheduler has counted
// them. The test runs below every NuSystem thread, so when it goes on, the
// threads that the retraces woke have done with them.
static void WaitForRetraces(int count) {
    u32 target = nuScRetraceCounter + (u32)count;

    SDL_AddAtomicInt(&f_RetracesWanted, count);
    while (nuScRetraceCounter < target) {
        osPcWaitForInterrupt();
    }
}

// nuGfxTaskAllEndWait, with the retraces that retiring the tasks takes
static void RetireAllTasks(void) {
    while (nuGfxTaskSpool != 0) {
        WaitForRetraces(1);
    }

    nuGfxTaskAllEndWait();
}

static int FramebufferIndex(void *framebuffer) {
    int i;

    for (i = 0; i < 3; i++) {
        if (framebuffer == f_Framebuffers[i]) {
            return i;
        }
    }

    return -1;
}

static void TestFramebufferRing(void) {
    nuGfxSetCfb(f_FramebufferList, TRIPLE_BUFFERING);
    EXPECT(nuGfxCfb_ptr == f_Framebuffers[0]);
    EXPECT(g_DepthBuffer == (u16 *)PcRdramAddress(0x802EA000));

    // Two buffers: the one about to be drawn into holds the depth, and
    // the other two take turns
    SetFramebufferCount(DOUBLE_BUFFERING);
    EXPECT(g_DepthBuffer == f_Framebuffers[0]);
    EXPECT(nuGfxCfbCounter == 1);
    nuGfxTaskStart(NULL, 0, NU_GFX_UCODE_F3DEX, NU_SC_SWAPBUFFER);
    EXPECT(nuGfxCfbCounter == 2);
    nuGfxTaskStart(NULL, 0, NU_GFX_UCODE_F3DEX, NU_SC_SWAPBUFFER);
    EXPECT(nuGfxCfbCounter == 1);

    // Three again: the spare is drawn into next, then the ring goes on
    // in the order that the other two had
    SetFramebufferCount(TRIPLE_BUFFERING);
    EXPECT(nuGfxCfbCounter == 0);
    EXPECT(g_DepthBuffer == (u16 *)PcRdramAddress(0x802EA000));
    nuGfxTaskStart(NULL, 0, NU_GFX_UCODE_F3DEX, NU_SC_SWAPBUFFER);
    EXPECT(nuGfxCfbCounter == 1);
    nuGfxTaskStart(NULL, 0, NU_GFX_UCODE_F3DEX, NU_SC_SWAPBUFFER);
    EXPECT(nuGfxCfbCounter == 2);
    nuGfxTaskStart(NULL, 0, NU_GFX_UCODE_F3DEX, NU_SC_SWAPBUFFER);
    EXPECT(nuGfxCfbCounter == 0);
    EXPECT(f_GfxTaskCount == 5);
    RetireAllTasks();
}

// Frames finished together are shown two retraces apart, in order, and
// the screen comes on with the first
static void TestSwapPacing(void) {
    RetireAllTasks();
    WaitForRetraces(2);
    nuGfxSetCfb(f_FramebufferList, TRIPLE_BUFFERING);
    nuGfxDisplayOff();
    nuGfxDisplayOn();
    EXPECT(nuGfxDisplay == NU_GFX_DISPLAY_ON_TRIGGER);
    nuGfxTaskStart(NULL, 0, NU_GFX_UCODE_F3DEX, NU_SC_SWAPBUFFER);
    nuGfxTaskStart(NULL, 0, NU_GFX_UCODE_F3DEX, NU_SC_SWAPBUFFER);
    // The first goes out at once, since retraces have passed since the last
    EXPECT(FramebufferIndex(osViGetNextFramebuffer()) == 0);
    EXPECT(nuGfxDisplay == NU_GFX_DISPLAY_ON);
    EXPECT(nuGfxTaskSpool == 1);
    WaitForRetraces(1);
    EXPECT(FramebufferIndex(osViGetNextFramebuffer()) == 0);
    WaitForRetraces(1);
    EXPECT(FramebufferIndex(osViGetNextFramebuffer()) == 1);
    EXPECT(nuGfxTaskSpool == 0);
}

static void TestSaveMemory(void) {
    u8 written[16];
    u8 read[16];
    int i;

    for (i = 0; i < 16; i++) {
        written[i] = (u8)(i * 7);
        f_StoredSram[0x4000 + i] = 0xEE;
    }

    nuPiInitSram();
    nuPiReadSram(PI_DOM2_ADDR2 + 0x4000, read, sizeof(read));
    EXPECT(read[0] == 0xEE && read[15] == 0xEE);
    nuPiWriteSram(PI_DOM2_ADDR2 + 0x10, written, sizeof(written));
    EXPECT(f_StoreCount == 1);
    EXPECT(f_StoredSram[0x10 + 15] == written[15]);
    nuPiReadSram(PI_DOM2_ADDR2 + 0x10, read, sizeof(read));
    EXPECT(SDL_memcmp(read, written, sizeof(read)) == 0);
}

static void TestRomReads(void) {
    u8 read[4];

    nuPiReadRom(0x100, read, sizeof(read));
    EXPECT(read[0] == f_Rom[0x100] && read[3] == f_Rom[0x103]);
}

static void TestControllers(void) {
    NUContData data;

    EXPECT(nuContInit() == 0x05);
    f_Pads[0].button = A_BUTTON;
    f_Pads[0].stick_x = 40;
    nuContDataGetEx(&data, 0);
    EXPECT(data.button == A_BUTTON && data.trigger == A_BUTTON && data.stick_x == 40);
    f_Pads[0].button = A_BUTTON | B_BUTTON;
    nuContDataGetEx(&data, 0);
    EXPECT(data.trigger == B_BUTTON);

    EXPECT(nuContRmbCheck(0) == 0);
    EXPECT(nuContRmbCheck(1) == PFS_ERR_NOPACK);
    EXPECT(nuContRmbCheck(2) == PFS_ERR_NOPACK);
    nuContRmbModeSet(0, NU_CONT_RMB_MODE_AUTORUN);
    nuContRmbStart(0, 256, 2);
    WaitForRetraces(1);
    EXPECT(f_MotorOn[0]);
    WaitForRetraces(2);
    EXPECT(!f_MotorOn[0]);

    // Held off until the game lets it go again
    nuContRmbStart(0, 256, 10);
    nuContRmbForceStop();
    WaitForRetraces(1);
    EXPECT(!f_MotorOn[0]);
    nuContRmbStart(0, 256, 10);
    EXPECT(!f_MotorOn[0]);
    nuSiSendMesg(NU_CONT_RMB_FORCESTOPEND_MSG, NULL);
    nuContRmbStart(0, 256, 10);
    WaitForRetraces(1);
    EXPECT(f_MotorOn[0]);
}

// No controller holds a Transfer Pak, so the game finds no Game Boy
// cartridge, and every access to one fails the same way
// A Transfer Pak opens and powers up, its Game Boy cartridge's header reads
// as the N64 reads it, its save memory reads whole, through bad CRCs, and a
// write to it first backs the save up, once, and goes nowhere when the
// backup can't be made; writes elsewhere, as to the cartridge's mapper,
// need none
static void TestTransferPak(void) {
    static u8 save[GB_RAM_SIZE];
    NUContPakFile file;
    OSGbpakId id;
    u8 status = 0;
    u8 block[32];
    u8 enable[32];

    InsertFakeCartridge();
    nuContGBPakMgrInit();
    SDL_zero(file);
    EXPECT(nuContGBPakOpen(&file, PAK_PORT) == 0 && file.error == 0);
    EXPECT(f_Pak.isPowered);
    EXPECT(nuContGBPakGetStatus(&file, &status) == 0);
    EXPECT((status & OS_GBPAK_GBCART_ON) && !(status & OS_GBPAK_POWER));
    EXPECT(nuContGBPakPower(&file, OS_GBPAK_POWER_ON) == 0 && f_Pak.isAccessOn);
    EXPECT(nuContGBPakReadID(&file, &id, &status) == 0);
    EXPECT(SDL_memcmp(id.game_title, "MARIO GOLF\0AWXE", 16) == 0);
    EXPECT(id.company_code == 0x3031 && id.sum == 0x1234 && id.ram_size == 2);

    // The mapper's RAM enable, at the cartridge's 0x0000, needs no backup
    SDL_memset(enable, 0x0A, sizeof(enable));
    EXPECT(nuContGBPakFwrite(&file, 0x0000, enable, sizeof(enable)) == 0);
    EXPECT(f_Pak.isRamEnabled && f_BackupCount == 0);
    f_Pak.badCrcAnswers = 2;
    EXPECT(nuContGBPakFread(&file, 0xA000, save, sizeof(save)) == 0);
    EXPECT(SDL_memcmp(save, f_Pak.ram, sizeof(save)) == 0);

    // A backup that can't be made stops the write
    f_IsBackupRefused = 1;
    SDL_memset(block, 0x5A, sizeof(block));
    EXPECT(nuContGBPakFwrite(&file, 0xA020, block, sizeof(block)) != 0);
    EXPECT(f_Pak.ram[0x20] == save[0x20] && f_BackupCount == 0);
    f_IsBackupRefused = 0;
    EXPECT(nuContGBPakFwrite(&file, 0xA020, block, sizeof(block)) == 0);
    EXPECT(f_BackupCount == 1 && SDL_memcmp(f_Backup, save, sizeof(save)) == 0);
    EXPECT(f_Pak.ram[0x20] == 0x5A && f_Pak.ram[0x3F] == 0x5A && f_Pak.ram[0x40] == save[0x40]);
    EXPECT(nuContGBPakFwrite(&file, 0xA040, block, sizeof(block)) == 0);
    EXPECT(f_BackupCount == 1);
    EXPECT(nuContGBPakPower(&file, OS_GBPAK_POWER_OFF) == 0 && !f_Pak.isAccessOn);

    // Opened again, it backs up again before its first write
    EXPECT(nuContGBPakOpen(&file, PAK_PORT) == 0);
    EXPECT(nuContGBPakPower(&file, OS_GBPAK_POWER_ON) == 0);
    EXPECT(nuContGBPakFwrite(&file, 0xA060, block, sizeof(block)) == 0);
    EXPECT(f_BackupCount == 2);
    nuContGBPakMgrRemove();
}

static void TestTransferPaksAreAbsent(void) {
    NUContPakFile file;
    u8 status = 0;
    u8 bytes[4] = {0x11, 0x22, 0x33, 0x44};

    nuContGBPakMgrInit();
    file.error = 0;
    EXPECT(nuContGBPakOpen(&file, 0) == PFS_ERR_NOPACK && file.error == PFS_ERR_NOPACK);
    file.error = 0;
    EXPECT(nuContGBPakGetStatus(&file, &status) == PFS_ERR_NOPACK && file.error == PFS_ERR_NOPACK);
    file.error = 0;
    EXPECT(nuContGBPakPower(&file, OS_GBPAK_POWER_ON) == PFS_ERR_NOPACK);
    EXPECT(file.error == PFS_ERR_NOPACK);
    file.error = 0;
    EXPECT(nuContGBPakCheckConnector(&file, &status) == PFS_ERR_NOPACK);
    EXPECT(file.error == PFS_ERR_NOPACK);
    EXPECT(nuContGBPakFread(&file, 0, bytes, sizeof(bytes)) == PFS_ERR_NOPACK);
    EXPECT(nuContGBPakFwrite(&file, 0, bytes, sizeof(bytes)) == PFS_ERR_NOPACK);
    // A failed read leaves the game's buffer as it was
    EXPECT(bytes[0] == 0x11 && bytes[3] == 0x44);
    nuContGBPakMgrRemove();
}

// Starts a task that draws into the frame buffer next in the ring
static void StartFrame(void) {
    f_DrawnFramebuffer = nuGfxCfb_ptr;
    nuGfxTaskStart(NULL, 0, NU_GFX_UCODE_F3DEX, NU_SC_SWAPBUFFER);
}

// A task whose frame buffer the screen shows, or is to show, draws only
// once the retraces have taken it off
static void TestDrawingWaitsForHiddenFramebuffer(void) {
    RetireAllTasks();
    WaitForRetraces(2);
    nuGfxSetCfb(f_FramebufferList, TRIPLE_BUFFERING);
    f_ShownDrawCount = 0;
    StartFrame();
    WaitForRetraces(1);
    EXPECT(FramebufferIndex(osViGetCurrentFramebuffer()) == 0);
    StartFrame();
    StartFrame();
    // The fourth frame's buffer is the first's, which the screen shows, so
    // the task needs the retraces that show the second
    SDL_AddAtomicInt(&f_RetracesWanted, 4);
    StartFrame();
    EXPECT(f_ShownDrawCount == 0);
    EXPECT(FramebufferIndex(osViGetCurrentFramebuffer()) == 1);
    while (SDL_GetAtomicInt(&f_RetracesWanted) > 0) {
        osPcWaitForInterrupt();
    }

    RetireAllTasks();
}

void mainproc(void *argument) {
    (void)argument;
    nuGfxInitEX2();
    TestFramebufferRing();
    TestSwapPacing();
    TestDrawingWaitsForHiddenFramebuffer();
    TestSaveMemory();
    TestRomReads();
    TestControllers();
    TestTransferPaksAreAbsent();
    TestTransferPak();
    SDL_SignalSemaphore(f_TestDone);
}

int main(int argc, char **argv) {
    int i;

    (void)argc;
    (void)argv;
    for (i = 0; i < FAKE_ROM_SIZE; i++) {
        f_Rom[i] = (u8)(i ^ 0x5A);
    }

    f_TestDone = SDL_CreateSemaphore(0);
    PcInitOs();
    PcInsertCartridge(f_Rom, sizeof(f_Rom));
    PcBootNuSystem();
    // Raises only the retraces that the test asks for, so that it knows
    // how many have passed. A software interrupt now and then wakes a wait
    // that began after the retrace that it waited for.
    while (!SDL_WaitSemaphoreTimeout(f_TestDone, 1)) {
        if (SDL_GetAtomicInt(&f_RetracesWanted) > 0) {
            SDL_AddAtomicInt(&f_RetracesWanted, -1);
            PcRaiseRetrace();
        }
        else {
            PcRaiseEvent(OS_EVENT_SW1);
        }
    }

    return ReportTestResults("nusys_test");
}
