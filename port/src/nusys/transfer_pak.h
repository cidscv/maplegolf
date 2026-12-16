/*
 * The Transfer Pak, as libultra's osGbpak calls drive it, over the host's
 * controller commands (see transfer_pak.c). Each call returns as its
 * libultra namesake does: 0, or a PFS_ERR_ code.
 */

#ifndef PORT_NUSYS_TRANSFER_PAK_H
#define PORT_NUSYS_TRANSFER_PAK_H

#include <ultra64.h>

// osGbpakInit, osGbpakPower, osGbpakGetStatus, osGbpakReadWrite and
// osGbpakReadId, on the pfs of a controller port
s32 InitTransferPak(OSPfs *pfs, int channel);
s32 PowerTransferPak(OSPfs *pfs, s32 flag);
s32 GetTransferPakStatus(OSPfs *pfs, u8 *status);
s32 ReadWriteTransferPak(OSPfs *pfs, u16 flag, u16 address, u8 *buffer, u16 size);
s32 ReadTransferPakId(OSPfs *pfs, OSGbpakId *id, u8 *status);

// __osContRamRead and __osContRamWrite: a 32-byte block of a controller's
// pak, by its block address
s32 ReadPakBlock(int channel, u16 block, u8 *buffer);
s32 WritePakBlock(int channel, u16 block, const u8 *buffer, int isForced);

// libultra's CRCs of a block's address and of its data
u8 TransferPakAddressCrc(u16 address);
u8 TransferPakDataCrc(const u8 *data);

#endif
