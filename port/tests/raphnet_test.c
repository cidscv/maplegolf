/*
 * Tests of raphnetraw's side of raphnet's adapters, against a stand-in that
 * answers as the adapters' firmware does (gc_n64_usb-v3's hiddata.c): the
 * models by product and interface, and a controller's status asked and read
 * back, with the answers that aren't ready, aren't this command's, or don't
 * come.
 */

#include <SDL3/SDL.h>
#include <ultra64.h>

#include "raphnet.h"
#include "test_support.h"

// The firmware's side: the last command, and its answer once the reads
// that come back empty are done
typedef struct FakeAdapter {
    Uint8 command[RAPHNET_REPORT_SIZE + 1];
    size_t commandSize;
    int sends;
    bool failsSend;
    int emptyReads; // Before the answer, of no bytes
    int zeroReads; // Before the answer, of a whole report of zeros
    bool answersOtherChannel; // Once, before its own
    bool hasController;
    bool neverAnswers;
    Uint8 status[4];
} FakeAdapter;

static int SendFake(void *context, const Uint8 *report, size_t size) {
    FakeAdapter *adapter = context;

    adapter->sends++;
    if (adapter->failsSend) {
        return -1;
    }

    SDL_memcpy(adapter->command, report, SDL_min(size, sizeof(adapter->command)));
    adapter->commandSize = size;
    return (int)size;
}

static int ReceiveFake(void *context, Uint8 *buffer, size_t size) {
    FakeAdapter *adapter = context;

    if (adapter->neverAnswers) {
        return 0;
    }

    if (adapter->emptyReads > 0) {
        adapter->emptyReads--;
        return 0;
    }

    if (adapter->zeroReads > 0) {
        adapter->zeroReads--;
        SDL_memset(buffer, 0, size);
        return (int)size;
    }

    // The answer: the command, the port, the answer's length, the answer
    buffer[0] = 0;
    buffer[1] = 0x80;
    buffer[2] = adapter->command[2];
    if (adapter->answersOtherChannel) {
        adapter->answersOtherChannel = false;
        buffer[2] ^= 1;
    }

    if (!adapter->hasController) {
        buffer[3] = 0;
        return 4;
    }

    buffer[3] = 4;
    SDL_memcpy(buffer + 4, adapter->status, 4);
    return 8;
}

static RaphnetIo MakeIo(FakeAdapter *adapter) {
    const RaphnetIo io = {adapter, SendFake, ReceiveFake};

    return io;
}

// The adapters' products, by the interface that takes commands
static void TestModels(void) {
    RaphnetModel model = FindRaphnetModel(0x0060, 1);

    EXPECT(model.channelCount == 1 && model.reportSize == RAPHNET_REPORT_SIZE);
    // The two-player adapters of firmware 3.5 and later take commands on
    // their third interface
    model = FindRaphnetModel(0x0064, 2);
    EXPECT(model.channelCount == 2 && model.reportSize == RAPHNET_REPORT_SIZE);
    EXPECT(FindRaphnetModel(0x0064, 1).channelCount == 0);
    // Firmware before 3.4 has the smaller report
    model = FindRaphnetModel(0x0017, 1);
    EXPECT(model.channelCount == 1 && model.reportSize == RAPHNET_OLD_REPORT_SIZE);
    // The joystick's interface, and a product that isn't one
    EXPECT(FindRaphnetModel(0x0060, 0).channelCount == 0);
    EXPECT(FindRaphnetModel(0x1234, 1).channelCount == 0);
}

// The status command goes out as a whole report, and its answer, once it's
// ready, gives the buttons as libultra has them, less the reserved bits,
// and the stick past the official range
static void TestReadsStatus(void) {
    FakeAdapter adapter;
    const RaphnetIo io = MakeIo(&adapter);
    OSContPad pad;

    SDL_zero(adapter);
    adapter.hasController = true;
    adapter.emptyReads = 3;
    // A and Start; then the reset bit, which L, R and Start held set, L, C Up
    // and C Down; then x -80 and y 85
    adapter.status[0] = 0x90;
    adapter.status[1] = 0x80 | 0x20 | 0x08 | 0x04;
    adapter.status[2] = (Uint8)-80;
    adapter.status[3] = 85;
    EXPECT(ReadRaphnetStatus(&io, RAPHNET_REPORT_SIZE, 1, &pad) == RAPHNET_READ_OK);
    EXPECT(adapter.sends == 1 && adapter.commandSize == RAPHNET_REPORT_SIZE + 1);
    EXPECT(adapter.command[0] == 0 && adapter.command[1] == 0x80 && adapter.command[2] == 1);
    EXPECT(adapter.command[3] == 1 && adapter.command[4] == 0x01 && adapter.command[5] == 0);
    EXPECT(pad.button == (A_BUTTON | START_BUTTON | L_TRIG | U_CBUTTONS | D_CBUTTONS));
    EXPECT(pad.stick_x == -80 && pad.stick_y == 85);

    // Every other button, and the old firmware's smaller report
    SDL_zero(adapter);
    adapter.hasController = true;
    adapter.status[0] = 0x6F;
    adapter.status[1] = 0x13;
    EXPECT(ReadRaphnetStatus(&io, RAPHNET_OLD_REPORT_SIZE, 0, &pad) == RAPHNET_READ_OK);
    EXPECT(adapter.commandSize == RAPHNET_OLD_REPORT_SIZE + 1);
    EXPECT(
        pad.button ==
        (B_BUTTON | Z_TRIG | U_JPAD | D_JPAD | L_JPAD | R_JPAD | R_TRIG | L_CBUTTONS | R_CBUTTONS)
    );
    EXPECT(pad.stick_x == 0 && pad.stick_y == 0);
}

// An answer that's all zeros, as Windows may give for one not ready, or for
// another port, isn't the answer; a port without a controller answers with
// nothing; an adapter that takes no command, or never answers, has failed
static void TestUnreadyAndMissingAnswers(void) {
    FakeAdapter adapter;
    const RaphnetIo io = MakeIo(&adapter);
    OSContPad pad;

    SDL_zero(adapter);
    adapter.hasController = true;
    adapter.zeroReads = 2;
    adapter.answersOtherChannel = true;
    adapter.status[0] = 0x80;
    EXPECT(ReadRaphnetStatus(&io, RAPHNET_REPORT_SIZE, 0, &pad) == RAPHNET_READ_OK);
    EXPECT(pad.button == A_BUTTON);

    SDL_zero(adapter);
    EXPECT(ReadRaphnetStatus(&io, RAPHNET_REPORT_SIZE, 0, &pad) == RAPHNET_READ_NO_CONTROLLER);

    SDL_zero(adapter);
    adapter.failsSend = true;
    EXPECT(ReadRaphnetStatus(&io, RAPHNET_REPORT_SIZE, 0, &pad) == RAPHNET_READ_FAILED);

    SDL_zero(adapter);
    adapter.neverAnswers = true;
    EXPECT(ReadRaphnetStatus(&io, RAPHNET_REPORT_SIZE, 0, &pad) == RAPHNET_READ_FAILED);
}

// --- The adapters plugged in, through a stand-in for SDL's HID ---

// A plugged-in adapter, as the reader's thread and the test both see it
typedef struct FakeDevice {
    const char *path;
    const char *serial;
    Uint16 product;
    SDL_AtomicInt isPresent;
    SDL_AtomicInt isLocked; // Can't be opened, as without a udev rule
    SDL_AtomicInt isFailing; // Takes no commands, as after a USB hiccup
    SDL_AtomicInt opens;
    Uint8 command[RAPHNET_REPORT_SIZE + 1];
    Uint8 x; // Its controller's stick, to tell adapters apart
} FakeDevice;

static FakeDevice f_Devices[2];
static SDL_AtomicInt f_Finds;

static int FindFakes(RaphnetFound *found, int max) {
    int count = 0;

    SDL_AddAtomicInt(&f_Finds, 1);
    for (int i = 0; i < 2 && count < max; i++) {
        if (SDL_GetAtomicInt(&f_Devices[i].isPresent) != 0) {
            RaphnetFound *entry = &found[count++];

            SDL_zerop(entry);
            entry->product = f_Devices[i].product;
            entry->interfaceNumber = 1;
            SDL_strlcpy(entry->serial, f_Devices[i].serial, sizeof(entry->serial));
            SDL_strlcpy(entry->path, f_Devices[i].path, sizeof(entry->path));
        }
    }

    return count;
}

static void *OpenFake(const char *path) {
    for (int i = 0; i < 2; i++) {
        if (SDL_strcmp(path, f_Devices[i].path) == 0) {
            if (SDL_GetAtomicInt(&f_Devices[i].isLocked) != 0) {
                SDL_SetError("Permission denied");
                return NULL;
            }

            SDL_AddAtomicInt(&f_Devices[i].opens, 1);
            return &f_Devices[i];
        }
    }

    return NULL;
}

static void CloseFake(void *device) {
    (void)device;
}

static int SendToFake(void *device, const Uint8 *report, size_t size) {
    FakeDevice *fake = device;

    if (SDL_GetAtomicInt(&fake->isFailing) != 0) {
        return -1;
    }

    SDL_memcpy(fake->command, report, SDL_min(size, sizeof(fake->command)));
    return (int)size;
}

static int ReceiveFromFake(void *device, Uint8 *buffer, size_t size) {
    FakeDevice *fake = device;

    (void)size;
    if (SDL_GetAtomicInt(&fake->isFailing) != 0) {
        return -1;
    }

    buffer[0] = 0;
    buffer[1] = 0x80;
    buffer[2] = fake->command[2];
    buffer[3] = 4;
    buffer[4] = 0x80; // A
    buffer[5] = 0;
    buffer[6] = fake->x;
    buffer[7] = 0;
    return 8;
}

static const RaphnetBackend f_FakeBackend = {
    FindFakes,
    OpenFake,
    CloseFake,
    SendToFake,
    ReceiveFromFake,
    {SDL_NS_PER_MS * 50, SDL_NS_PER_MS * 100, SDL_NS_PER_MS * 150, SDL_NS_PER_MS * 200},
    SDL_NS_PER_MS * 30,
};

static void PlugFake(int index, const char *path, const char *serial, Uint8 x) {
    FakeDevice *fake = &f_Devices[index];

    SDL_zerop(fake);
    fake->path = path;
    fake->serial = serial;
    fake->product = 0x0060;
    fake->x = x;
    SDL_SetAtomicInt(&fake->isPresent, 1);
}

// Waits up to a second for the claim to come to the state
static bool AwaitState(int handle, RaphnetState state) {
    const Uint64 deadline = SDL_GetTicks() + 1000;

    while (SDL_GetTicks() < deadline) {
        if (GetRaphnetState(handle) == state) {
            return true;
        }

        SDL_Delay(2);
    }

    return false;
}

// A claim finds its adapter, and reads it once its controller has answered
// for a moment; an adapter that stops taking commands is let go, its claim
// falls back, and it's found again and read once it's back
static void TestClaimReadsAndRecovers(void) {
    int handle;
    OSContPad pad;

    SDL_zeroa(f_Devices);
    PlugFake(0, "/fake/0", "S0", 7);
    SetRaphnetBackend(&f_FakeBackend);
    handle = ClaimRaphnetChannel(0x0060, "S0");
    EXPECT(handle >= 0);
    // Not before it has answered steadily
    EXPECT(GetRaphnetState(handle) != RAPHNET_READING);
    EXPECT(AwaitState(handle, RAPHNET_READING));
    EXPECT(ReadRaphnetChannel(handle, &pad));
    EXPECT(pad.button == A_BUTTON && pad.stick_x == 7);

    SDL_SetAtomicInt(&f_Devices[0].isFailing, 1);
    EXPECT(AwaitState(handle, RAPHNET_WAITING));
    EXPECT(!ReadRaphnetChannel(handle, &pad));
    SDL_SetAtomicInt(&f_Devices[0].isFailing, 0);
    EXPECT(AwaitState(handle, RAPHNET_READING));
    EXPECT(ReadRaphnetChannel(handle, &pad) && pad.stick_x == 7);
    EXPECT(SDL_GetAtomicInt(&f_Devices[0].opens) == 2);

    ReleaseRaphnetChannel(handle);
    EXPECT(GetRaphnetState(handle) == RAPHNET_WAITING);
    EXPECT(!ReadRaphnetChannel(handle, &pad));
    StopRaphnetAdapters();
}

// An adapter that can't be opened is tried again, each wait longer than the
// last rather than at every round, and read once it can be
static void TestLockedAdapterBacksOff(void) {
    int handle;
    int finds;

    SDL_zeroa(f_Devices);
    PlugFake(0, "/fake/0", "", 3);
    SDL_SetAtomicInt(&f_Devices[0].isLocked, 1);
    SDL_SetAtomicInt(&f_Finds, 0);
    SetRaphnetBackend(&f_FakeBackend);
    handle = ClaimRaphnetChannel(0x0060, NULL);
    EXPECT(handle >= 0);
    // Looks at 0, 50, 150, 300 and 500 ms
    SDL_Delay(550);
    finds = SDL_GetAtomicInt(&f_Finds);
    EXPECT(finds >= 3 && finds <= 7);
    EXPECT(GetRaphnetState(handle) == RAPHNET_WAITING);

    SDL_SetAtomicInt(&f_Devices[0].isLocked, 0);
    EXPECT(AwaitState(handle, RAPHNET_READING));
    StopRaphnetAdapters();
}

// Of two adapters of the same product, a claim takes the one of its serial,
// and the next claim the other
static void TestClaimsBySerial(void) {
    int second;
    int first;
    OSContPad pad;

    SDL_zeroa(f_Devices);
    PlugFake(0, "/fake/0", "AAA", 10);
    PlugFake(1, "/fake/1", "BBB", 20);
    SetRaphnetBackend(&f_FakeBackend);
    second = ClaimRaphnetChannel(0x0060, "BBB");
    EXPECT(AwaitState(second, RAPHNET_READING));
    first = ClaimRaphnetChannel(0x0060, NULL);
    EXPECT(AwaitState(first, RAPHNET_READING));
    EXPECT(ReadRaphnetChannel(second, &pad) && pad.stick_x == 20);
    EXPECT(ReadRaphnetChannel(first, &pad) && pad.stick_x == 10);
    // A third has no free port, and waits
    EXPECT(GetRaphnetState(ClaimRaphnetChannel(0x0060, NULL)) == RAPHNET_WAITING);
    StopRaphnetAdapters();
    SetRaphnetBackend(NULL);
}

int main(void) {
    if (!SDL_Init(0)) {
        SDL_Log("Can't start SDL: %s", SDL_GetError());
        return 77;
    }

    TestModels();
    TestReadsStatus();
    TestUnreadyAndMissingAnswers();
    TestClaimReadsAndRecovers();
    TestLockedAdapterBacksOff();
    TestClaimsBySerial();
    SDL_Quit();
    return ReportTestResults("raphnet_test");
}
