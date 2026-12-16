/*
 * The Transfer Pak (the 64GB Pak), as libultra's osGbpak calls drive it,
 * over the N64's controller pak commands, which the host sends to a
 * controller that it can reach that way: one read directly through a
 * raphnet adapter (see nusys_host.h).
 *
 * The pak's own commands read and write a 32-byte block of its address
 * space at a time, each address with a five-bit CRC and each block with an
 * eight-bit one, and a status command tells whether a pak is in. The
 * Transfer Pak maps its power at 0x8000, the cartridge's bank at 0xA000,
 * its status at 0xB000 and a 16 KB window on the Game Boy cartridge at
 * 0xC000. What follows keeps to libultra's own osGbpak routines, of 1998
 * (lib/ultralib/src/io/gbpak*.c, contram*.c, crc.c and pfsgetstatus.c),
 * with the controller's command and answer in place of the SI's PIF RAM,
 * and a wait on a message in place of each DMA's, so that the game's other
 * threads run meanwhile, as on the N64.
 */

#include "transfer_pak.h"

#include "port/nusys_host.h"

#define BLOCK_SIZE 32
#define CMD_REQUEST_STATUS 0x00
#define CMD_READ_PAK 0x02
#define CMD_WRITE_PAK 0x03
#define STATUS_ANSWER_SIZE 3
#define READ_ANSWER_SIZE (BLOCK_SIZE + 1)
#define WRITE_ANSWER_SIZE 1
// The pak's status bits, in the status command's last byte
#define CARD_ON 0x01
#define CARD_PULL 0x02
#define ADDRESS_CRC_ERROR 0x04
// The Transfer Pak's registers, by block
#define BLOCK_GB_POWER (0x8000 / BLOCK_SIZE)
#define BLOCK_GB_BANK (0xA000 / BLOCK_SIZE)
#define BLOCK_GB_STATUS (0xB000 / BLOCK_SIZE)
#define GB_POWER_ON 0x84
#define GB_POWER_OFF 0xFE
// Below this block, a write is the Controller Pak's label, which libultra
// skips unless forced
#define LABEL_AREA 7
#define POWER_ON_WAIT_US 192000
#define ACCESS_ON_WAIT_US 120000
#define READ_ID_SIZE 96

// --- The controller's commands ---

// Sends a command to the controller in a port and waits, off the CPU, for
// its answer; gives its length, or -1 if the port can't be reached
static int SendCommand(int channel, const u8 *command, int size, u8 *answer, int answerSize) {
    OSMesgQueue queue;
    OSMesg message;
    int length = 0;

    osCreateMesgQueue(&queue, &message, 1);
    if (!PcStartControllerCommand(channel, command, size, answer, answerSize, &length, &queue)) {
        return -1;
    }

    (void)osRecvMesg(&queue, NULL, OS_MESG_BLOCK);
    return length;
}

static void Wait(u32 microseconds) {
    OSMesgQueue queue;
    OSMesg message;

    osCreateMesgQueue(&queue, &message, 1);
    PcStartTimer(microseconds, &queue);
    (void)osRecvMesg(&queue, NULL, OS_MESG_BLOCK);
}

// libultra's __osContAddressCrc: a CRC-5, x^5 + x^4 + x^2 + 1, of a block's
// eleven-bit address
u8 TransferPakAddressCrc(u16 address) {
    u32 crc = 0;
    u32 bit = 1u << 10;

    do {
        crc <<= 1;
        if ((u32)address & bit) {
            crc = (crc & 0x20) ? (crc ^ 0x14) : (crc + 1);
        }
        else if (crc & 0x20) {
            crc ^= 0x15;
        }

        bit >>= 1;
    }
    while (bit != 0);

    for (bit = 5; bit != 0; bit--) {
        crc <<= 1;
        if (crc & 0x20) {
            crc ^= 0x15;
        }
    }

    return (u8)(crc & 0x1F);
}

// libultra's __osContDataCrc: a CRC-8, x^8 + x^7 + x^2 + 1, of a block
u8 TransferPakDataCrc(const u8 *data) {
    u32 crc = 0;
    u32 i;

    for (i = 0; i < BLOCK_SIZE; i++) {
        for (u32 bit = 0x80; bit != 0; bit >>= 1) {
            crc <<= 1;
            if (data[i] & bit) {
                crc = (crc & 0x100) ? (crc ^ 0x84) : (crc + 1);
            }
            else if (crc & 0x100) {
                crc ^= 0x85;
            }
        }
    }

    for (i = 0; i < 8; i++) {
        crc <<= 1;
        if (crc & 0x100) {
            crc ^= 0x85;
        }
    }

    return (u8)crc;
}

// __osPfsGetStatus: whether a pak is in the controller, new or not
static s32 GetPakStatus(int channel) {
    const u8 command = CMD_REQUEST_STATUS;
    u8 answer[STATUS_ANSWER_SIZE];

    if (SendCommand(channel, &command, 1, answer, sizeof(answer)) != STATUS_ANSWER_SIZE) {
        return PFS_ERR_NOPACK;
    }

    if ((answer[2] & CARD_ON) && (answer[2] & CARD_PULL)) {
        return PFS_ERR_NEW_PACK;
    }

    if (!(answer[2] & CARD_ON)) {
        return PFS_ERR_NOPACK;
    }

    return (answer[2] & ADDRESS_CRC_ERROR) ? PFS_ERR_CONTRFAIL : 0;
}

static void PutAddress(u8 *command, u16 block) {
    command[1] = (u8)(block >> 3);
    command[2] = (u8)((block << 5) | TransferPakAddressCrc(block));
}

// __osContRamRead: a block, tried again on a bad CRC while the pak stays
s32 ReadPakBlock(int channel, u16 block, u8 *buffer) {
    u8 command[3] = {CMD_READ_PAK, 0, 0};
    u8 answer[READ_ANSWER_SIZE];
    s32 ret;
    int retry = 2;

    PutAddress(command, block);
    do {
        if (SendCommand(channel, command, sizeof(command), answer, sizeof(answer)) !=
            READ_ANSWER_SIZE) {
            ret = PFS_ERR_NOPACK;
        }
        else if (TransferPakDataCrc(answer) != answer[BLOCK_SIZE]) {
            ret = GetPakStatus(channel);
            if (ret != 0) {
                break;
            }

            ret = PFS_ERR_CONTRFAIL;
        }
        else {
            bcopy(answer, buffer, BLOCK_SIZE);
            ret = 0;
        }
    }
    while (ret == PFS_ERR_CONTRFAIL && retry-- >= 0);

    return ret;
}

// __osContRamWrite: a block, whose CRC the pak sends back, tried again on a
// bad one while the pak stays
s32 WritePakBlock(int channel, u16 block, const u8 *buffer, int isForced) {
    u8 command[3 + BLOCK_SIZE] = {CMD_WRITE_PAK, 0, 0};
    u8 answer[WRITE_ANSWER_SIZE];
    const u8 crc = TransferPakDataCrc(buffer);
    s32 ret;
    int retry = 2;

    if (!isForced && block < LABEL_AREA && block != 0) {
        return 0;
    }

    PutAddress(command, block);
    bcopy(buffer, command + 3, BLOCK_SIZE);
    do {
        if (SendCommand(channel, command, sizeof(command), answer, sizeof(answer)) !=
            WRITE_ANSWER_SIZE) {
            ret = PFS_ERR_NOPACK;
        }
        else if (answer[0] != crc) {
            ret = GetPakStatus(channel);
            if (ret != 0) {
                break;
            }

            ret = PFS_ERR_CONTRFAIL;
        }
        else {
            ret = 0;
        }
    }
    while (ret == PFS_ERR_CONTRFAIL && retry-- >= 0);

    return ret;
}

// --- The Transfer Pak ---

static void FillBlock(u8 *block, u8 value) {
    for (int i = 0; i < BLOCK_SIZE; i++) {
        block[i] = value;
    }
}

s32 InitTransferPak(OSPfs *pfs, int channel) {
    u8 block[BLOCK_SIZE];
    s32 ret;

    pfs->status = 0;
    // Off, which a Transfer Pak shows, unlike other paks, which keep what
    // was written
    FillBlock(block, GB_POWER_OFF);
    ret = WritePakBlock(channel, BLOCK_GB_POWER, block, FALSE);
    if (ret == PFS_ERR_NEW_PACK) {
        ret = WritePakBlock(channel, BLOCK_GB_POWER, block, FALSE);
    }

    if (ret != 0) {
        return ret;
    }

    ret = ReadPakBlock(channel, BLOCK_GB_POWER, block);
    if (ret != 0) {
        return (ret == PFS_ERR_NEW_PACK) ? PFS_ERR_CONTRFAIL : ret;
    }

    if (block[BLOCK_SIZE - 1] == GB_POWER_OFF) {
        return PFS_ERR_DEVICE;
    }

    // On
    FillBlock(block, GB_POWER_ON);
    ret = WritePakBlock(channel, BLOCK_GB_POWER, block, FALSE);
    if (ret != 0) {
        return (ret == PFS_ERR_NEW_PACK) ? PFS_ERR_CONTRFAIL : ret;
    }

    ret = ReadPakBlock(channel, BLOCK_GB_POWER, block);
    if (ret != 0) {
        return (ret == PFS_ERR_NEW_PACK) ? PFS_ERR_CONTRFAIL : ret;
    }

    if (block[BLOCK_SIZE - 1] != GB_POWER_ON) {
        return PFS_ERR_DEVICE;
    }

    ret = GetPakStatus(channel);
    if (ret != 0) {
        return ret;
    }

    Wait(POWER_ON_WAIT_US);
    pfs->status = PFS_GBPAK_INITIALIZED;
    pfs->channel = channel;
    pfs->activebank = 0x84;
    pfs->banks = 0xFF;
    pfs->version = 0xFF;
    pfs->dir_size = 0xFF;
    return 0;
}

s32 PowerTransferPak(OSPfs *pfs, s32 flag) {
    u8 block[BLOCK_SIZE];
    s32 ret;

    FillBlock(block, (u8)flag);
    ret = WritePakBlock(pfs->channel, BLOCK_GB_STATUS, block, FALSE);
    if (ret == PFS_ERR_NEW_PACK) {
        ret = InitTransferPak(pfs, pfs->channel);
        if (ret == 0) {
            ret = WritePakBlock(pfs->channel, BLOCK_GB_STATUS, block, FALSE);
            if (ret == PFS_ERR_NEW_PACK) {
                ret = PFS_ERR_CONTRFAIL;
            }
        }
    }

    if (flag != OS_GBPAK_POWER_OFF) {
        Wait(ACCESS_ON_WAIT_US);
    }

    return ret;
}

s32 GetTransferPakStatus(OSPfs *pfs, u8 *status) {
    // Zeros, which a failed read leaves to be checked
    u8 block[BLOCK_SIZE] = {0};
    s32 ret;

    ret = ReadPakBlock(pfs->channel, BLOCK_GB_POWER, block);
    if (ret == PFS_ERR_NEW_PACK || block[BLOCK_SIZE - 1] != GB_POWER_ON) {
        ret = InitTransferPak(pfs, pfs->channel);
        if (ret != 0) {
            return ret;
        }
    }

    ret = ReadPakBlock(pfs->channel, BLOCK_GB_STATUS, block);
    if (ret == 0) {
        ret = GetPakStatus(pfs->channel);
        if (ret != 0) {
            return ret;
        }

        *status = block[0];
        for (int i = 1; i < BLOCK_SIZE; i++) {
            *status |= block[i];
        }

        *status &= OS_GBPAK_GBCART_PULL | OS_GBPAK_RSTB_DETECTION;
        *status |= block[BLOCK_SIZE - 1];
        if (!(*status & OS_GBPAK_GBCART_ON)) {
            ret = PFS_ERR_NO_GBCART;
        }
        else if (*status & OS_GBPAK_GBCART_PULL) {
            ret = PFS_ERR_NEW_GBCART;
        }
    }
    else if (ret == 2) {
        ret = PFS_ERR_CONTRFAIL;
    }

    return ret;
}

// __osGbpakSetBank: which 16 KB of the cartridge the window shows
static s32 SetBank(OSPfs *pfs, u8 bank) {
    u8 block[BLOCK_SIZE];
    s32 ret;

    if (bank > 2) {
        return PFS_ERR_INVALID;
    }

    FillBlock(block, bank);
    ret = WritePakBlock(pfs->channel, BLOCK_GB_BANK, block, FALSE);
    if (ret == PFS_ERR_NEW_PACK) {
        ret = InitTransferPak(pfs, pfs->channel);
        if (ret == 0) {
            ret = WritePakBlock(pfs->channel, BLOCK_GB_BANK, block, FALSE);
            if (ret == PFS_ERR_NEW_PACK) {
                ret = PFS_ERR_CONTRFAIL;
            }
        }
    }

    if (ret == 0) {
        pfs->banks = bank;
    }

    return ret;
}

s32 ReadWriteTransferPak(OSPfs *pfs, u16 flag, u16 address, u8 *buffer, u16 size) {
    u8 bank = (u8)(address >> 14);
    u16 block;
    s32 ret = 0;

    if (bank != pfs->banks) {
        ret = SetBank(pfs, bank);
        if (ret != 0) {
            return ret;
        }
    }

    if (size == 0) {
        return 0;
    }

    size = (u16)(size >> 5);
    block = (u16)((address | 0xC000) >> 5);
    for (s32 i = 0; i < (s32)size; i++, buffer += BLOCK_SIZE) {
        ret = (flag == OS_WRITE) ? WritePakBlock(pfs->channel, block, buffer, FALSE) :
                                   ReadPakBlock(pfs->channel, block, buffer);
        if (ret != 0) {
            break;
        }

        // Past the window's end, the next bank's start
        if (++block >= 0x800 && i < (s32)size - 1) {
            ret = SetBank(pfs, ++bank);
            if (ret != 0) {
                break;
            }

            block = 0x600;
        }
    }

    return (ret == PFS_ERR_NEW_PACK) ? PFS_ERR_CONTRFAIL : ret;
}

// The header's bytes as the N64's big-endian CPU reads them, so that the
// game's comparisons of its two-byte fields, such as the company's code,
// see what they see on the N64
static u16 ReadBigEndian(const u8 *bytes) {
    return (u16)((bytes[0] << 8) | bytes[1]);
}

static void CopyCartridgeId(const u8 *header, OSGbpakId *id) {
    id->fixed1 = ReadBigEndian(header + 0x00);
    id->start_address = ReadBigEndian(header + 0x02);
    bcopy(header + 0x04, id->nintendo_chr, sizeof(id->nintendo_chr));
    bcopy(header + 0x34, id->game_title, sizeof(id->game_title));
    id->company_code = ReadBigEndian(header + 0x44);
    id->body_code = header[0x46];
    id->cart_type = header[0x47];
    id->rom_size = header[0x48];
    id->ram_size = header[0x49];
    id->country_code = header[0x4A];
    id->fixed2 = header[0x4B];
    id->version = header[0x4C];
    id->isum = header[0x4D];
    id->sum = ReadBigEndian(header + 0x4E);
}

s32 ReadTransferPakId(OSPfs *pfs, OSGbpakId *id, u8 *status) {
    static const u8 nintendo[] = {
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
    static const u8 mmcTypes[] = {
        0x00,
        0x01,
        0x01,
        0x01,
        0xFF,
        0x02,
        0x02,
        0xFF,
        0x00,
        0x00,
        0xFF,
        0xFF,
        0xFF,
        0xFF,
        0xFF,
        0x03,
        0x03,
        0x03,
        0x03,
        0x03,
    };
    u8 buffer[READ_ID_SIZE];
    u8 isum = 0;
    s32 ret;

    ret = GetTransferPakStatus(pfs, status);
    if (ret == PFS_ERR_NEW_GBCART) {
        ret = GetTransferPakStatus(pfs, status);
    }

    if (ret == PFS_ERR_NEW_GBCART) {
        return PFS_ERR_CONTRFAIL;
    }

    if (ret != 0) {
        return ret;
    }

    if (!(*status & OS_GBPAK_POWER)) {
        ret = PowerTransferPak(pfs, OS_GBPAK_POWER_ON);
        if (ret != 0) {
            return ret;
        }
    }

    ret = ReadWriteTransferPak(pfs, OS_READ, 0x100, buffer, sizeof(buffer));
    if (ret != 0) {
        return ret;
    }

    ret = GetTransferPakStatus(pfs, status);
    if (ret == PFS_ERR_NEW_GBCART) {
        ret = PFS_ERR_CONTRFAIL;
    }

    if (ret != 0) {
        return ret;
    }

    if (!(*status & OS_GBPAK_RSTB_STATUS)) {
        return PFS_ERR_CONTRFAIL;
    }

    // A logo that doesn't match may be a cartridge whose mapper's latch
    // wants clearing: once more after that
    if (bcmp(nintendo, buffer + 4, sizeof(nintendo)) != 0) {
        u8 zeros[BLOCK_SIZE];

        FillBlock(zeros, 0);
        ret = ReadWriteTransferPak(pfs, OS_WRITE, 0x6000, zeros, sizeof(zeros));
        if (ret != 0) {
            return ret;
        }

        ret = ReadWriteTransferPak(pfs, OS_READ, 0x100, buffer, sizeof(buffer));
        if (ret != 0) {
            return ret;
        }

        ret = GetTransferPakStatus(pfs, status);
        if (ret == PFS_ERR_NEW_GBCART) {
            ret = PFS_ERR_CONTRFAIL;
        }

        if (ret != 0) {
            return ret;
        }

        if (bcmp(nintendo, buffer + 4, sizeof(nintendo)) != 0) {
            return PFS_ERR_CONTRFAIL;
        }
    }

    for (int i = 0x34; i < 0x4E; i++) {
        isum = (u8)(isum + buffer[i]);
    }

    if (((isum + 0x19) & 0xFF) != 0) {
        return PFS_ERR_CONTRFAIL;
    }

    CopyCartridgeId(buffer, id);
    if (id->cart_type < sizeof(mmcTypes)) {
        pfs->version = (int)mmcTypes[id->cart_type];
    }

    pfs->dir_size = (int)id->ram_size;
    return 0;
}
