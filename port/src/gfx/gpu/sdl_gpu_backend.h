/*
 * The renderer's backend on SDL_GPU: the Backend* functions of
 * gfx_backend.h, and what the presenter needs to show a target.
 */

#ifndef PORT_GFX_SDL_GPU_BACKEND_H
#define PORT_GFX_SDL_GPU_BACKEND_H

#include <SDL3/SDL_gpu.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "frame.h"

// Creates a device that runs the backend's and the presenter's shaders,
// with SDL's checks of its use when isDebug. Gives NULL, with SDL_GetError
// saying why, where there's none.
SDL_GPUDevice *CreateGpuDevice(bool isDebug);

// Readies the backend to draw with the device, into targets that draw the
// N64's 240 lines in renderHeight of the host's, at least 240, and its
// columns at the same scale, with up to sampleCount samples a pixel: the
// most that the device has for both the color and the depth format. The
// device must outlive the backend.
void InitGpuBackend(
    SDL_GPUDevice *device,
    uint32_t renderHeight,
    SDL_GPUSampleCount sampleCount
);

// Waits for the GPU and releases everything that the backend created
void ShutdownGpuBackend(void);

// Creates a shader from code in both of the forms that the build makes,
// SPIR-V and, on Apple's platforms, MSL, giving the form that the device
// takes. Stops the program
// when it can't, as the shaders are the program's own.
SDL_GPUShader *CreateGpuShader(
    SDL_GPUDevice *device,
    SDL_GPUShaderStage stage,
    const unsigned char *spirv,
    size_t spirvSize,
    const unsigned char *msl,
    size_t mslSize,
    uint32_t samplerCount,
    uint32_t storageBufferCount,
    uint32_t uniformBufferCount
);

// Starts a command buffer on the backend's device, once no other thread is
// recording one: each thread waits for the last one started to be
// submitted. SDL_GPU lets threads record at once, but on the Pixel 7 Pro's
// Mali-G710 the presenter's and the renderer's, recorded together, lost
// the device. Gives NULL, with SDL_GetError saying why, where SDL can't
// start one, and then no thread is held up.
SDL_GPUCommandBuffer *BeginGpuCommands(void);

// Submits a command buffer from BeginGpuCommands, giving whether SDL took
// it, and lets the next thread start one
bool SubmitGpuCommands(SDL_GPUCommandBuffer *commands);

// As SubmitGpuCommands, giving a fence for the commands' end, or NULL
// where SDL didn't take them
SDL_GPUFence *SubmitGpuCommandsWithFence(SDL_GPUCommandBuffer *commands);

// The host's pixels that the backend draws the N64's 240 lines in
uint32_t GpuBackendRenderHeight(void);

// The target's pixels from 0 to the N64's pixel edge n64Pixels: a
// target's size, in the host's pixels, for one of the N64's size
uint32_t GpuBackendTargetPixels(uint32_t n64Pixels);

// The samples a pixel that the backend chose to draw with
SDL_GPUSampleCount GpuBackendSampleCount(void);

// Draws the targets of the N64's 320 by 240 screen as wide as the aspect,
// aspectWidth to aspectHeight, when that's wider than 4:3, with margins on
// each side that its 3D view reaches into. Applies to targets created
// after it; 4:3 until then.
void SetGpuBackendScreenAspect(uint32_t aspectWidth, uint32_t aspectHeight);

// Draws at another height, with another number of samples a pixel, once
// no render target remains (see RebuildRdpTargets); the screen's aspect
// is then 4:3 until set again
void ResizeGpuBackend(uint32_t renderHeight, SDL_GPUSampleCount sampleCount);

// The width of the N64's screen's targets in the host's pixels, margins
// and all
uint32_t GpuBackendScreenPixelWidth(void);

// The target's whole width in the host's pixels, margins and all
uint32_t GpuTargetPixelWidth(const GfxTarget *target);

// Reads the color target, height of the N64's rows, as the backend drew it:
// GpuTargetPixelWidth by GpuBackendTargetPixels(height) pixels, margins and
// all, waiting for the GPU, as RGBA8 with red in the lowest byte
void GpuReadRenderedTarget(GfxTarget *target, uint32_t height, uint32_t *rgba);

// The texture that holds a color target, scaled
SDL_GPUTexture *GpuTargetTexture(const GfxTarget *target);

#endif
