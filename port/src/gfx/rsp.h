/*
 * Running a graphics task: the RSP's walk of its display lists, which hands
 * the RDP's commands and primitives to the RDP's half.
 */

#ifndef PORT_GFX_RSP_H
#define PORT_GFX_RSP_H

#include <ultra64.h>

void InitRsp(void);

// Draws a wide screen: a triangle is off the screen, which the RSP skips,
// only past widening times w each side, rather than past w, so that the 3D
// view reaches the margins of a screen widening times as wide as 4:3
void SetRspScreenWidening(float widening);
float RspScreenWidening(void);

// Runs the display list to its end and sends what it drew to the GPU
void RunRspTask(const Gfx *displayList);

// The tasks between the two record the projections that a frame loads,
// which the camera's view is in, for the frames shown between it and the
// next to blend toward
void BeginRspFrame(void);
void EndRspFrame(void);

// Has the tasks that follow, replays of a frame, draw it blend of the way
// from the last frame's cameras to its own: 1 for its own, or negative to
// leave the cameras alone
void SetRspTween(float blend);

// How much of the way from the last frame a tween still lies, 1 - its
// blend, or 0 outside a tween
float RspTweenBack(void);

#endif
