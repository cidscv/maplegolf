/*
 * The state log: the game's state hashes, a line for each of its frames, so
 * that two runs of the same input can be compared line by line.
 */

#ifndef PORT_STATE_LOG_H
#define PORT_STATE_LOG_H

#include <stdbool.h>

#include "port/state_hash.h"

// Starts writing the log to path, which must not exist yet, or does nothing
// for NULL. Logs why and gives false if it can't.
bool StartStateLog(const char *path);

bool IsStateLogOpen(void);

// Writes a frame's line, from the game's thread at the end of each frame
void WriteStateLog(const StateHash *hash);

// Finishes the log, once the game has stopped
void StopStateLog(void);

#endif
