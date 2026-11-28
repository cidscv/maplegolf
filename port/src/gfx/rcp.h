/*
 * The interpreter's two halves and what passes between them. The RSP half
 * walks the display lists, transforms and lights vertices and assembles
 * triangles; the RDP half keeps the rasterizer's state, loads textures and
 * records each primitive for the GPU.
 */

#ifndef PORT_GFX_RCP_H
#define PORT_GFX_RCP_H

#include <stdbool.h>
#include <stdint.h>

#include "frame.h"

// A vertex as the RSP leaves it for the RDP
typedef struct RspVertex {
    // Clip space, with the viewport folded in: x and y in pixels times w,
    // z in [0, 1] times w
    float screen[4];
    float clip[4]; // Clip space, without the viewport
    float texCoord[2]; // In texels
    uint8_t color[4];
    uint16_t clipFlags; // CLIP_* for the planes that the vertex is outside
} RspVertex;

// The screen's edges, and the near and far planes
#define CLIP_LEFT 0x01
#define CLIP_RIGHT 0x02
#define CLIP_TOP 0x04
#define CLIP_BOTTOM 0x08
#define CLIP_NEAR 0x10
#define CLIP_FAR 0x20
#define CLIP_SCREEN (CLIP_LEFT | CLIP_RIGHT | CLIP_TOP | CLIP_BOTTOM | CLIP_NEAR | CLIP_FAR)
// The screen's edges moved out by the clip ratio, where the RSP clips
#define CLIP_RATIO_LEFT 0x0100
#define CLIP_RATIO_RIGHT 0x0200
#define CLIP_RATIO_TOP 0x0400
#define CLIP_RATIO_BOTTOM 0x0800
// A triangle with a vertex outside one of these is clipped
#define CLIP_CLIPPED \
    (CLIP_RATIO_LEFT | CLIP_RATIO_RIGHT | CLIP_RATIO_TOP | CLIP_RATIO_BOTTOM | CLIP_NEAR | CLIP_FAR)

// The RSP's state that the RDP's primitives depend on
typedef struct RspDrawState {
    uint32_t geometryMode;
    int textureTile; // The tile that gSPTexture names
    bool isTextureOn;
} RspDrawState;

// Where an address that the display lists hold leads in the host's memory,
// through the segment table. The display lists hold host pointers, or N64
// addresses where they came from ROM.
typedef struct RcpMemory {
    uintptr_t segments[16];
} RcpMemory;

const void *ResolveRcpAddress(const RcpMemory *memory, uintptr_t address);

void InitRdp(void);
// Sends what the frame holds and releases the GPU's targets, before the
// backend shuts down
void ShutdownRdp(void);

// Lets go of every render target, their drawing kept in memory, for the
// backend to change its size or samples, and then makes them again at its
// new size. The game must be idle, and nothing draw between the two.
void SuspendRdpTargets(void);
void ResumeRdpTargets(void);
void ResetRdpForTask(void);

// Replays the next task into a frame shown between two of the game's: its
// draws into the frame buffer at framebuffer go to target, with depth, its
// other draws go nowhere, and nothing reaches the game's memory. The RDP's
// state is back as it was at EndRdpReplay.
void BeginRdpReplay(const void *framebuffer, GfxTarget *target, GfxTarget *depth);
void EndRdpReplay(void);

// Whether texture rectangles across the screen repeat their texture into a
// wide screen's margins, between the game's PC_GFX_TAG_REPEAT_* tags
void SetRdpRepeatsIntoMargins(bool repeats);

// The side of the screen that the HUD drawn next keeps to on a wide
// screen: -1 the left, 1 the right, or 0 neither, between the game's
// PC_GFX_TAG_HUD_* tags
void SetRdpHudAnchor(int side);

// Whether what the RDP draws next keeps to the N64's pixels on a wide
// screen, between the game's PC_GFX_TAG_NARROW and PC_GFX_TAG_WIDE tags
void SetRdpKeepsToImage(bool keepsToImage);

// How far left of where the game drew them the sprites that follow go, in
// the N64's pixels, unclipped by the image, between the game's
// PC_GFX_TAG_SPRITE_SHIFT tags; 0 for none
void SetRdpSpriteShift(int shift);

// How far the 2D parts that follow moved since the last frame, in one of
// the game's PC_TWEEN_MOVE_* fields, for the frames drawn between the two
// to take back; PC_TWEEN_MOVE_NONE ends them
void SetRdpTweenMove(int field, int value);
// How far, in quarter pixels, the game says the parts drawn now moved since
// the last frame, which a tween takes them back by its share
void GetRdpTweenMove(int *x, int *y);

// Runs one RDP command, other than the texture rectangles, which need the
// two words that follow them in the display list
void RunRdpCommand(uint32_t w0, uintptr_t w1, const RcpMemory *memory);

void DrawRdpTriangle(
    const RspVertex *first,
    const RspVertex *second,
    const RspVertex *third,
    const RspDrawState *state
);
void DrawRdpTextureRectangle(
    uint32_t w0,
    uint32_t w1,
    uint32_t texCoords,
    uint32_t texSteps,
    bool isFlipped
);

// Marks the material for rebuilding after the RSP changes what it depends
// on
void InvalidateRdpMaterial(void);

// Sends what the frame holds to the GPU and starts another
void FlushRdpFrame(void);

// Sends the frame and brings the memory of the color images in a range up
// to date, for the CPU or a texture load to read it
void SyncRdpMemory(const void *start, uintptr_t size);

#endif
