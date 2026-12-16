/*
 * Each player's turn, from aiming to the next player.
 */

#ifndef TURN_H
#define TURN_H

#include <ultra64.h>

#include "camera/camera.h"
#include "round/player.h"
#include "shot/ball_simulation.h"

// The ball of the player whose turn it is, as PlaceBallAtRest sets it
extern BallSimulation g_TurnBallSimulation;

void CountNotableShot(s32 playerIndex, NotableShot notableShot);
void StartFreeLook(void);
void PlaceBallAtRest(s32 playerIndex, BallSimulation *simulation);

void DrawShotPreview(CameraMatrices *matrices);
void PlaceAimCamera(void);
s32 TallyCoursePoints(void);
void UpdateTurns(void);

#ifdef TARGET_PC
// The controller port of the player taking their turn on a hole, or -1 in
// the menus, between holes and on a computer's turn
s32 FindPcGolferPort(void);

// Whether this frame let the player turn the shot's aim; the frame's end
// clears it
extern Boolean g_IsPcAiming;
#endif

#endif
