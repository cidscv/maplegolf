/*
 * raphnetraw: N64 controllers read straight through raphnet's adapters.
 */

#include "raphnet.h"

#include <SDL3/SDL.h>

#define RQ_RAW_SI_COMMAND 0x80
#define N64_GET_STATUS 0x01
#define N64_STATUS_LENGTH 4
// The status's two reserved bits, one of which the controller sets for
// L, R and Start held together, which the N64 calls a reset
#define N64_RESERVED_BUTTONS 0x00C0
// How long an answer may take, and a controller's status may stay fresh
#define ANSWER_TIMEOUT_NS (SDL_NS_PER_MS * 50)
#define FRESH_NS (SDL_NS_PER_MS * 200)
// The reader's rest between rounds, and while it has nothing to read
#define ROUND_REST_NS SDL_NS_PER_MS
#define IDLE_REST_NS (SDL_NS_PER_MS * 10)
#define ADAPTER_MAX 4
#define CLAIM_MAX 8
#define FOUND_MAX 16

// raphnet's adapters by product ID, from its raphnetraw plugins' list:
// the interface that takes commands, the ports, and whether the firmware is
// 3.4 or later, with its larger report
typedef struct RaphnetProduct {
    Uint16 product;
    Uint8 interfaceNumber;
    Uint8 channelCount;
    bool isLarge;
} RaphnetProduct;

static const RaphnetProduct f_Products[] = {
    {0x0017, 1, 1, false}, // 3.0 to 3.1.1
    {0x001D, 1, 1, false}, // 3.2.0 to 3.3
    {0x0020, 1, 1, false}, // 3.2.1, N64 mode
    {0x0021, 1, 1, false}, // 3.2.1, GameCube mode
    {0x0022, 1, 2, false}, // 3.3, two GC/N64
    {0x0030, 1, 2, false}, // 3.3.0, two N64
    {0x0031, 1, 2, false}, // 3.3.0, two GameCube
    {0x0032, 1, 1, true}, // 3.4, GC/N64
    {0x0033, 1, 1, true}, // 3.4, N64
    {0x0034, 1, 1, true}, // 3.4, GameCube
    {0x0035, 1, 2, true}, // 3.4, two GC/N64
    {0x0036, 1, 2, true}, // 3.4, two N64
    {0x0037, 1, 2, true}, // 3.4, two GameCube
    {0x0038, 1, 1, true}, // 3.5, GC/N64
    {0x0039, 1, 1, true}, // 3.5, N64
    {0x003A, 1, 1, true}, // 3.5, GameCube
    {0x003B, 2, 2, true}, // 3.5, two GC/N64
    {0x003C, 2, 2, true}, // 3.5, two N64
    {0x003D, 2, 2, true}, // 3.5, two GameCube
    {0x0060, 1, 1, true}, // 3.6, GC/N64
    {0x0061, 1, 1, true}, // 3.6, N64
    {0x0063, 2, 2, true}, // 3.6, two GC/N64
    {0x0064, 2, 2, true}, // 3.6, two N64
    {0x0067, 1, 1, true}, // 3.6, GC/N64 as a GameCube keyboard
};

RaphnetModel FindRaphnetModel(Uint16 product, int interfaceNumber) {
    RaphnetModel model = {0, 0};

    for (size_t i = 0; i < SDL_arraysize(f_Products); i++) {
        if (f_Products[i].product == product && f_Products[i].interfaceNumber == interfaceNumber) {
            model.channelCount = f_Products[i].channelCount;
            model.reportSize =
                f_Products[i].isLarge ? RAPHNET_REPORT_SIZE : RAPHNET_OLD_REPORT_SIZE;
            break;
        }
    }

    return model;
}

// --- One command's exchange ---

int ExchangeRaphnetCommand(
    const RaphnetIo *io,
    int reportSize,
    int channel,
    const Uint8 *command,
    int commandLength,
    Uint8 *answer,
    int answerSize
) {
    Uint8 request[RAPHNET_REPORT_SIZE + 1];
    const Uint64 deadline = SDL_GetTicksNS() + ANSWER_TIMEOUT_NS;

    SDL_assert(reportSize <= RAPHNET_REPORT_SIZE);
    if (commandLength < 1 || commandLength > reportSize - 3) {
        return -1;
    }

    SDL_zeroa(request);
    request[0] = 0; // The report's ID; the adapter has just the one
    request[1] = RQ_RAW_SI_COMMAND;
    request[2] = (Uint8)channel;
    request[3] = (Uint8)commandLength;
    SDL_memcpy(request + 4, command, (size_t)commandLength);
    if (io->send(io->context, request, (size_t)reportSize + 1) < 0) {
        return -1;
    }

    // The report stays empty until the answer is ready; one that isn't this
    // command's answer isn't ready either
    for (;;) {
        Uint8 reply[RAPHNET_REPORT_SIZE + 1];
        int length;

        SDL_zeroa(reply);
        length = io->receive(io->context, reply, (size_t)reportSize + 1);
        if (length < 0) {
            return -1;
        }

        if (length >= 4 && reply[1] == RQ_RAW_SI_COMMAND && reply[2] == (Uint8)channel) {
            // The firmware gives a failed exchange's length as a byte of -1
            const int received = reply[3];

            if (received > answerSize || received > length - 4 || received > reportSize - 3) {
                return 0;
            }

            SDL_memcpy(answer, reply + 4, (size_t)received);
            return received;
        }

        if (SDL_GetTicksNS() >= deadline) {
            return -1;
        }
    }
}

RaphnetRead ReadRaphnetStatus(const RaphnetIo *io, int reportSize, int channel, OSContPad *pad) {
    const Uint8 command = N64_GET_STATUS;
    Uint8 status[N64_STATUS_LENGTH];
    const int length =
        ExchangeRaphnetCommand(io, reportSize, channel, &command, 1, status, sizeof(status));

    if (length < 0) {
        return RAPHNET_READ_FAILED;
    }

    if (length != N64_STATUS_LENGTH) {
        return RAPHNET_READ_NO_CONTROLLER;
    }

    SDL_zerop(pad);
    pad->button = (u16)(((status[0] << 8) | status[1]) & ~N64_RESERVED_BUTTONS);
    pad->stick_x = (s8)status[2];
    pad->stick_y = (s8)status[3];
    return RAPHNET_READ_OK;
}

// --- The adapters plugged in ---

// An adapter that the reader has open; the reader's alone
typedef struct Adapter {
    void *device; // NULL for a free place
    Uint16 product;
    char serial[RAPHNET_SERIAL_SIZE];
    char path[RAPHNET_PATH_SIZE];
    RaphnetModel model;
} Adapter;

// A controller's claim on a port, which the game makes and the reader
// fills in; f_Lock guards them
typedef struct Claim {
    bool isUsed;
    Uint16 product;
    char serial[RAPHNET_SERIAL_SIZE];
    int adapter; // In f_Adapters, or -1 while it has no port
    int port;
    bool hasStatus;
    Uint64 time; // Of the status
    Uint64 steadySince; // Of the answers since it last had none, or 0
    OSContPad pad;
    // A command that the game waits on, which the reader sends next
    bool hasCommand;
    Uint8 command[RAPHNET_COMMAND_MAX];
    int commandLength;
    Uint8 *answer;
    int answerSize;
    int *answerLength;
    void (*done)(void *context);
    void *doneContext;
} Claim;

static SDL_Mutex *f_Lock;
static SDL_Thread *f_Thread;
static SDL_AtomicInt f_IsStopping;
static SDL_AtomicInt f_IsLookDue; // Set for the reader to look for adapters
static RaphnetBackend f_Backend;
static bool f_HasBackend; // Else SDL's HID, which f_IsHidStarted tells of
static bool f_IsHidStarted;
static Claim f_Claims[CLAIM_MAX];
// The reader's own
static Adapter f_Adapters[ADAPTER_MAX];
static int f_FailedLooks; // In a row, which lengthen the wait for the next
static Uint64 f_NextLook;

// --- SDL's HID, as the backend ---

static int FindHidAdapters(RaphnetFound *found, int max) {
    SDL_hid_device_info *list = SDL_hid_enumerate(RAPHNET_VENDOR_ID, 0);
    int count = 0;

    for (SDL_hid_device_info *info = list; info != NULL && count < max; info = info->next) {
        RaphnetFound *entry = &found[count++];

        SDL_zerop(entry);
        entry->product = info->product_id;
        entry->interfaceNumber = info->interface_number;
        SDL_strlcpy(entry->path, (info->path != NULL) ? info->path : "", sizeof(entry->path));
        if (info->serial_number != NULL) {
            char *serial = SDL_iconv_string(
                "UTF-8",
                "WCHAR_T",
                (const char *)info->serial_number,
                (SDL_wcslen(info->serial_number) + 1) * sizeof(wchar_t)
            );

            if (serial != NULL) {
                SDL_strlcpy(entry->serial, serial, sizeof(entry->serial));
                SDL_free(serial);
            }
        }
    }

    SDL_hid_free_enumeration(list);
    return count;
}

static void *OpenHidAdapter(const char *path) {
    return SDL_hid_open_path(path);
}

static void CloseHidAdapter(void *device) {
    SDL_hid_close(device);
}

static int SendHidReport(void *device, const Uint8 *report, size_t size) {
    return SDL_hid_send_feature_report(device, report, size);
}

static int ReceiveHidReport(void *device, Uint8 *buffer, size_t size) {
    return SDL_hid_get_feature_report(device, buffer, size);
}

static const RaphnetBackend f_HidBackend = {
    FindHidAdapters,
    OpenHidAdapter,
    CloseHidAdapter,
    SendHidReport,
    ReceiveHidReport,
    {SDL_NS_PER_SECOND * 2, SDL_NS_PER_SECOND * 5, SDL_NS_PER_SECOND * 10, SDL_NS_PER_SECOND * 30},
    SDL_NS_PER_MS * 500,
};

void SetRaphnetBackend(const RaphnetBackend *backend) {
    f_HasBackend = backend != NULL;
    f_Backend = (backend != NULL) ? *backend : f_HidBackend;
}

// --- The reader ---

static void CloseAdapter(int index) {
    if (f_Adapters[index].device != NULL) {
        f_Backend.close(f_Adapters[index].device);
    }

    SDL_zero(f_Adapters[index]);
}

// Whether a used claim, other than skip, has the adapter's port; f_Lock held
static bool IsPortClaimed(int adapter, int port, int skip) {
    for (int i = 0; i < CLAIM_MAX; i++) {
        if (i != skip &&
            f_Claims[i].isUsed &&
            f_Claims[i].adapter == adapter &&
            f_Claims[i].port == port) {
            return true;
        }
    }

    return false;
}

// Gives a claim without a port the first free one of an adapter of its
// product, by its serial if both have one; f_Lock held
static bool BindClaim(int index) {
    Claim *claim = &f_Claims[index];

    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < ADAPTER_MAX; i++) {
            const Adapter *adapter = &f_Adapters[i];
            const bool isSerialMatch =
                claim->serial[0] != '\0' && SDL_strcmp(claim->serial, adapter->serial) == 0;

            if (adapter->device == NULL ||
                adapter->product != claim->product ||
                (pass == 0 && !isSerialMatch)) {
                continue;
            }

            for (int port = 0; port < adapter->model.channelCount; port++) {
                if (!IsPortClaimed(i, port, index)) {
                    claim->adapter = i;
                    claim->port = port;
                    claim->hasStatus = false;
                    claim->steadySince = 0;
                    SDL_Log(
                        "raphnetraw: reading port %d of the adapter %04x directly",
                        port + 1,
                        claim->product
                    );
                    return true;
                }
            }
        }
    }

    return false;
}

// Opens the adapters that aren't open yet, leaving the open ones be, and
// gives the claims without ports theirs; when one still has none, the next
// look waits longer. Logs a problem only on the first look of a run.
static void LookForAdapters(Uint64 now) {
    RaphnetFound found[FOUND_MAX];
    const int count = f_Backend.find(found, FOUND_MAX);
    bool isEveryClaimBound = true;

    for (int i = 0; i < count; i++) {
        const RaphnetModel model = FindRaphnetModel(found[i].product, found[i].interfaceNumber);
        int free = -1;
        bool isOpen = false;

        for (int k = 0; k < ADAPTER_MAX; k++) {
            if (f_Adapters[k].device == NULL) {
                free = (free < 0) ? k : free;
            }
            else if (SDL_strcmp(f_Adapters[k].path, found[i].path) == 0) {
                isOpen = true;
            }
        }

        if (model.channelCount == 0 || isOpen || free < 0) {
            continue;
        }

        f_Adapters[free].device = f_Backend.open(found[i].path);
        if (f_Adapters[free].device == NULL) {
            if (f_FailedLooks == 0) {
                SDL_Log(
                    "raphnetraw: can't open the adapter %04x: %s%s; trying again now and then",
                    found[i].product,
                    SDL_GetError(),
#ifdef SDL_PLATFORM_LINUX
                    "; a udev rule gives access (see the README)"
#else
                    ""
#endif
                );
            }

            continue;
        }

        f_Adapters[free].product = found[i].product;
        f_Adapters[free].model = model;
        SDL_strlcpy(f_Adapters[free].serial, found[i].serial, sizeof(f_Adapters[free].serial));
        SDL_strlcpy(f_Adapters[free].path, found[i].path, sizeof(f_Adapters[free].path));
        SDL_Log(
            "raphnetraw: opened the adapter %04x, serial %s, with %d port(s)",
            found[i].product,
            (found[i].serial[0] != '\0') ? found[i].serial : "(none)",
            model.channelCount
        );
    }

    SDL_LockMutex(f_Lock);
    for (int i = 0; i < CLAIM_MAX; i++) {
        if (f_Claims[i].isUsed && f_Claims[i].adapter < 0 && !BindClaim(i)) {
            isEveryClaimBound = false;
        }
    }

    SDL_UnlockMutex(f_Lock);
    if (isEveryClaimBound) {
        f_FailedLooks = 0;
        return;
    }

    if (f_FailedLooks == 0) {
        SDL_Log("raphnetraw: no adapter's port to read directly yet; trying again now and then");
    }

    f_NextLook = now + f_Backend.retryNs[SDL_min(f_FailedLooks, 3)];
    f_FailedLooks++;
}

// Lets an adapter go that stopped taking commands, and the claims on it,
// which look for a port again at once
static void DropAdapter(int index) {
    SDL_Log(
        "raphnetraw: lost the adapter %04x; trying again now and then",
        f_Adapters[index].product
    );
    CloseAdapter(index);
    SDL_LockMutex(f_Lock);
    for (int i = 0; i < CLAIM_MAX; i++) {
        if (f_Claims[i].adapter == index) {
            f_Claims[i].adapter = -1;
            f_Claims[i].hasStatus = false;
            f_Claims[i].steadySince = 0;
        }
    }

    SDL_UnlockMutex(f_Lock);
    f_FailedLooks = 0;
    f_NextLook = SDL_GetTicksNS() + f_Backend.retryNs[0];
}

// Ends a claim's command with its answer's length, 0 for none; f_Lock held
static void FinishCommand(Claim *claim, int length) {
    if (claim->hasCommand) {
        claim->hasCommand = false;
        *claim->answerLength = length;
        claim->done(claim->doneContext);
    }
}

// Sends each claim's waiting command; gives whether any was
static bool SendCommands(void) {
    bool hasSent = false;

    for (int i = 0; i < CLAIM_MAX; i++) {
        Uint8 command[RAPHNET_COMMAND_MAX];
        Uint8 answer[RAPHNET_REPORT_SIZE];
        int commandLength;
        int answerSize;
        int adapter;
        int port;
        int length;

        SDL_LockMutex(f_Lock);
        adapter = f_Claims[i].adapter;
        port = f_Claims[i].port;
        commandLength = f_Claims[i].commandLength;
        answerSize = SDL_min(f_Claims[i].answerSize, (int)sizeof(answer));
        SDL_memcpy(command, f_Claims[i].command, sizeof(command));
        if (f_Claims[i].hasCommand && (adapter < 0 || f_Adapters[adapter].device == NULL)) {
            FinishCommand(&f_Claims[i], 0);
        }

        if (!f_Claims[i].hasCommand) {
            SDL_UnlockMutex(f_Lock);
            continue;
        }

        SDL_UnlockMutex(f_Lock);
        {
            const RaphnetIo io = {f_Adapters[adapter].device, f_Backend.send, f_Backend.receive};

            length = ExchangeRaphnetCommand(
                &io,
                f_Adapters[adapter].model.reportSize,
                port,
                command,
                commandLength,
                answer,
                answerSize
            );
        }

        hasSent = true;
        SDL_LockMutex(f_Lock);
        if (f_Claims[i].hasCommand) {
            SDL_memcpy(f_Claims[i].answer, answer, (size_t)SDL_max(length, 0));
            FinishCommand(&f_Claims[i], SDL_max(length, 0));
        }

        SDL_UnlockMutex(f_Lock);
        if (length < 0) {
            DropAdapter(adapter);
        }
    }

    return hasSent;
}

// Reads each claimed port once; gives whether any was
static bool ReadClaims(void) {
    bool hasRead = false;

    for (int i = 0; i < CLAIM_MAX; i++) {
        int adapter;
        int port;
        OSContPad pad;
        RaphnetRead read;

        SDL_LockMutex(f_Lock);
        adapter = f_Claims[i].isUsed ? f_Claims[i].adapter : -1;
        port = f_Claims[i].port;
        SDL_UnlockMutex(f_Lock);
        if (adapter < 0 || f_Adapters[adapter].device == NULL) {
            continue;
        }

        {
            const RaphnetIo io = {f_Adapters[adapter].device, f_Backend.send, f_Backend.receive};

            read = ReadRaphnetStatus(&io, f_Adapters[adapter].model.reportSize, port, &pad);
        }

        hasRead = true;
        if (read == RAPHNET_READ_FAILED) {
            DropAdapter(adapter);
            continue;
        }

        SDL_LockMutex(f_Lock);
        // The claim may have gone, or moved, meanwhile
        if (f_Claims[i].isUsed && f_Claims[i].adapter == adapter && f_Claims[i].port == port) {
            const Uint64 now = SDL_GetTicksNS();

            f_Claims[i].hasStatus = read == RAPHNET_READ_OK;
            f_Claims[i].time = now;
            if (read == RAPHNET_READ_OK) {
                f_Claims[i].pad = pad;
                f_Claims[i].steadySince =
                    (f_Claims[i].steadySince != 0) ? f_Claims[i].steadySince : now;
            }
            else {
                f_Claims[i].steadySince = 0;
            }
        }

        SDL_UnlockMutex(f_Lock);
    }

    return hasRead;
}

static int SDLCALL RunReader(void *data) {
    (void)data;
    while (SDL_GetAtomicInt(&f_IsStopping) == 0) {
        const Uint64 now = SDL_GetTicksNS();
        bool isLookWanted = false;

        SDL_LockMutex(f_Lock);
        for (int i = 0; i < CLAIM_MAX; i++) {
            isLookWanted = isLookWanted || (f_Claims[i].isUsed && f_Claims[i].adapter < 0);
        }

        SDL_UnlockMutex(f_Lock);
        if (SDL_SetAtomicInt(&f_IsLookDue, 0) != 0) {
            f_NextLook = 0;
            f_FailedLooks = 0;
        }

        if (isLookWanted && now >= f_NextLook) {
            LookForAdapters(now);
        }

        {
            const bool hasSent = SendCommands();
            const bool hasRead = ReadClaims();

            // A command waiting goes out without a rest
            SDL_DelayPrecise((hasSent || hasRead) ? ROUND_REST_NS : IDLE_REST_NS);
        }
    }

    return 0;
}

// Starts what the claims need: the lock, SDL's HID and the reader
static bool StartReader(void) {
    if (f_Lock == NULL) {
        f_Lock = SDL_CreateMutex();
        if (f_Lock == NULL) {
            SDL_Log("raphnetraw: can't create its lock: %s", SDL_GetError());
            return false;
        }
    }

    if (!f_HasBackend && !f_IsHidStarted) {
        f_Backend = f_HidBackend;
        if (SDL_hid_init() < 0) {
            SDL_Log("raphnetraw: can't start SDL's HID: %s", SDL_GetError());
            return false;
        }

        f_IsHidStarted = true;
    }

    if (f_Thread == NULL) {
        SDL_SetAtomicInt(&f_IsStopping, 0);
        f_Thread = SDL_CreateThread(RunReader, "raphnetraw", NULL);
        if (f_Thread == NULL) {
            SDL_Log("raphnetraw: can't start its thread: %s", SDL_GetError());
            return false;
        }
    }

    return true;
}

void StopRaphnetAdapters(void) {
    if (f_Thread != NULL) {
        SDL_SetAtomicInt(&f_IsStopping, 1);
        SDL_WaitThread(f_Thread, NULL);
        f_Thread = NULL;
    }

    for (int i = 0; i < ADAPTER_MAX; i++) {
        CloseAdapter(i);
    }

    if (f_Lock != NULL) {
        SDL_LockMutex(f_Lock);
        for (int i = 0; i < CLAIM_MAX; i++) {
            FinishCommand(&f_Claims[i], 0);
        }

        SDL_zeroa(f_Claims);
        SDL_UnlockMutex(f_Lock);
    }

    f_FailedLooks = 0;
    f_NextLook = 0;
    if (f_IsHidStarted) {
        (void)SDL_hid_exit();
        f_IsHidStarted = false;
    }
}

int ClaimRaphnetChannel(Uint16 product, const char *serial) {
    int handle = -1;

    if (!StartReader()) {
        return -1;
    }

    SDL_LockMutex(f_Lock);
    for (int i = 0; i < CLAIM_MAX; i++) {
        if (!f_Claims[i].isUsed) {
            Claim *claim = &f_Claims[i];

            SDL_zerop(claim);
            claim->isUsed = true;
            claim->product = product;
            claim->adapter = -1;
            SDL_strlcpy(claim->serial, (serial != NULL) ? serial : "", sizeof(claim->serial));
            handle = i;
            break;
        }
    }

    SDL_UnlockMutex(f_Lock);
    // The reader looks for its port at once
    SDL_SetAtomicInt(&f_IsLookDue, 1);
    return handle;
}

bool StartRaphnetCommand(
    int handle,
    const Uint8 *command,
    int commandLength,
    Uint8 *answer,
    int answerSize,
    int *answerLength,
    void (*done)(void *context),
    void *doneContext
) {
    bool isStarted = false;

    if (f_Lock == NULL ||
        handle < 0 ||
        handle >= CLAIM_MAX ||
        commandLength < 1 ||
        commandLength > RAPHNET_COMMAND_MAX) {
        return false;
    }

    SDL_LockMutex(f_Lock);
    {
        Claim *claim = &f_Claims[handle];

        if (claim->isUsed && claim->adapter >= 0 && !claim->hasCommand) {
            SDL_memcpy(claim->command, command, (size_t)commandLength);
            claim->commandLength = commandLength;
            claim->answer = answer;
            claim->answerSize = answerSize;
            claim->answerLength = answerLength;
            claim->done = done;
            claim->doneContext = doneContext;
            claim->hasCommand = true;
            isStarted = true;
        }
    }

    SDL_UnlockMutex(f_Lock);
    return isStarted;
}

void ReleaseRaphnetChannel(int handle) {
    if (f_Lock != NULL && handle >= 0 && handle < CLAIM_MAX) {
        SDL_LockMutex(f_Lock);
        FinishCommand(&f_Claims[handle], 0);
        SDL_zero(f_Claims[handle]);
        f_Claims[handle].adapter = -1;
        SDL_UnlockMutex(f_Lock);
    }
}

// Whether the claim's controller has answered steadily, and lately; f_Lock
// held
static bool IsClaimSteady(const Claim *claim, Uint64 now) {
    return claim->isUsed &&
        claim->adapter >= 0 &&
        claim->hasStatus &&
        claim->steadySince != 0 &&
        now - claim->steadySince >= f_Backend.steadyNs &&
        now - claim->time < FRESH_NS;
}

bool ReadRaphnetChannel(int handle, OSContPad *pad) {
    bool isSteady = false;

    if (f_Lock == NULL || handle < 0 || handle >= CLAIM_MAX) {
        return false;
    }

    SDL_LockMutex(f_Lock);
    isSteady = IsClaimSteady(&f_Claims[handle], SDL_GetTicksNS());
    if (isSteady) {
        *pad = f_Claims[handle].pad;
    }

    SDL_UnlockMutex(f_Lock);
    return isSteady;
}

RaphnetState GetRaphnetState(int handle) {
    RaphnetState state = RAPHNET_WAITING;

    if (f_Lock == NULL || handle < 0 || handle >= CLAIM_MAX) {
        return RAPHNET_WAITING;
    }

    SDL_LockMutex(f_Lock);
    if (f_Claims[handle].isUsed && f_Claims[handle].adapter >= 0) {
        state =
            IsClaimSteady(&f_Claims[handle], SDL_GetTicksNS()) ? RAPHNET_READING : RAPHNET_SILENT;
    }

    SDL_UnlockMutex(f_Lock);
    return state;
}
