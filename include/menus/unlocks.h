/*
 * The title screen's button codes, which unlock parts of the save.
 */

#ifndef UNLOCKS_H
#define UNLOCKS_H

void UnlockEverything(void);
void GrantEveryTournamentPlace(void);
#ifdef TARGET_PC
void UnlockEverythingOnPc(void);
int IsEverythingUnlockedOnPc(void);
#endif

#endif
