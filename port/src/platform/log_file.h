/*
 * The log file: a copy of every line that the program logs, in the user's
 * data folder, for players to send with a report. On Windows the program
 * has no console window, so the file is where its log can be read.
 */

#ifndef LOG_FILE_H
#define LOG_FILE_H

#include <stdbool.h>

// On Windows, sends the log to the output that the program was started
// with, where that is a file or a pipe and not a console, which SDL writes
// to itself: a program for Windows' desktop has no console of its own, and
// SDL's log would go nowhere. Elsewhere it does nothing.
void UseRedirectedLogOutput(void);

// Starts copying the log to mariogolf64.log in the user's data folder,
// after keeping the last run's as mariogolf64.previous.log. False if the
// file can't be opened, as when another copy of the program holds it; the
// log still goes where it went.
bool StartLogFile(void);

// Stops copying the log, and closes the file
void StopLogFile(void);

#endif
