/*
 * The cartridge's save memory, kept in a file between runs: nusys_host.h's
 * PcLoadSaveMemory and PcStoreSaveMemory.
 */

#ifndef PORT_PLATFORM_SAVE_MEMORY_H
#define PORT_PLATFORM_SAVE_MEMORY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Keeps the save memory in the file at path from now on; NULL turns saving
// off. The path is copied.
void SetSaveMemoryPath(const char *path);

// The usual place for the save memory: the user's data directory for the
// port. Gives a path to release with SDL_free, or NULL when there is none.
char *FindDefaultSaveMemoryPath(void);

// The save that the file at the path holds, size bytes long, to release
// with SDL_free, or NULL when there is none of that size
void *ReadSaveMemoryFile(uint32_t size, size_t *fileSize);

// From now on the game loads its save from image, size bytes long, or
// starts afresh with size 0, and not from the file; its saves still go to
// the path, if there is one. The image is copied. For online play, where
// every player's game starts from the host's save.
void UseSaveMemoryImage(const void *image, uint32_t size);

// The CRC-32 of the save that the game would load now, size bytes long;
// false when it would find none and start afresh
bool ChecksumSaveMemory(uint32_t size, uint32_t *crc);

#endif
