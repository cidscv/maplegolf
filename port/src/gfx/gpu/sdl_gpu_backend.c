/*
 * The renderer's backend on SDL_GPU.
 *
 * Each flush of the interpreter's frame becomes one command buffer: a copy
 * pass that uploads the frame's vertices, materials and new textures, then
 * a render pass per run of draws into one color target. The vertex and
 * material buffers are bound once per pass and the atlas once per pass, so
 * a draw costs a pipeline bind only when its fixed-function state changes,
 * a scissor and the draw call itself.
 *
 * Everything here runs on the game's graphics thread, apart from
 * presenting, which runs on the window's thread with its own command
 * buffer. The two threads record their command buffers one at a time.
 *
 * Multisampled, each color target is drawn into a texture with several
 * samples a pixel, which every render pass resolves into a second texture
 * of one. Reads, copies and the presenter take the resolved texture; only
 * draws use the samples.
 */

#include "sdl_gpu_backend.h"

#include <SDL3/SDL_assert.h>
#include <SDL3/SDL_gpu.h>
#include <SDL3/SDL_mutex.h>
#include <SDL3/SDL_stdinc.h>

#include "frame.h"
#include "frames_in_flight.h"
#include "gfx_backend.h"
#include "port/os_host.h"
#include "shaders/rdp.frag.h"
#include "shaders/rdp.vert.h"
#include "shaders/write_target.frag.h"
#include "shaders/write_target.vert.h"
#include "texture_cache.h"

#define COLOR_FORMAT SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
// Room for a frame's buffers grows in steps of this many bytes and more
#define BUFFER_GROWTH_MIN (256 * 1024)
// How far a decal is pulled toward the eye, in the depth buffer's units
#define DECAL_DEPTH_BIAS (-2.0f)
#define DECAL_SLOPE_BIAS (-1.0f)

struct GfxTarget {
    SDL_GPUTexture *texture; // Drawn into, with the backend's samples a pixel
    // The texture's samples resolved, which reads, copies and the presenter
    // take: the texture itself where it has one sample a pixel
    SDL_GPUTexture *resolved;
    uint32_t width; // The N64's pixels; the texture is scaled
    uint32_t height;
    // The texture's pixels beside the N64's on each side, which a wide
    // screen's 3D view reaches into, and its whole width
    uint32_t margin;
    uint32_t pixelWidth;
    uint32_t pixelHeight;
    bool isDepth;
    bool needsClear; // A new depth target, whose contents are undefined
};

// A buffer on the GPU with the bytes that it has room for
typedef struct GrowableBuffer {
    SDL_GPUBuffer *buffer;
    uint32_t size;
} GrowableBuffer;

typedef struct GrowableTransfer {
    SDL_GPUTransferBuffer *buffer;
    uint32_t size;
} GrowableTransfer;

// The fragment shaders' uniforms, the same for all of a frame's draws
typedef struct FrameConstants {
    uint32_t noiseSeed;
    // Whether alpha gives a fragment's coverage where the pipeline lets it
    uint32_t coversSamples;
} FrameConstants;

// The N64's lines that a target's height scales from: the backend draws
// its 240 lines in renderHeight of the host's
#define N64_LINES 240u
// The size of the N64's screen, whose targets take margins on a wide screen
#define SCREEN_COLUMNS 320u
#define SCREEN_ROWS N64_LINES
// The black border that the game leaves at each side of its 3D view, which
// a wide screen fills
#define SCREEN_BORDER_COLUMNS 8u

// Where the write_target shaders put the N64's pixels, as their std140
// block lays it out
typedef struct WritePlacement {
    uint32_t firstRow; // The first of the N64's rows written
    uint32_t renderHeight;
    uint32_t margin; // The target's pixels left of the N64's
    uint32_t unused;
} WritePlacement;

// The fragment shader's uniforms for a draw's sampled target, as its std140
// block lays them out: the target's pixels for each of the N64's, its
// margin, and its size's reciprocals
typedef struct TargetPlacement {
    float scale;
    float margin;
    float inverseWidth;
    float inverseHeight;
} TargetPlacement;

// The vertex shader's uniforms, for the draws of a pass: the share of the
// target's width that the N64's pixels take, which scales x about the
// center to leave its margins outside them
typedef struct PassPlacement {
    float xScale;
    float unused[3];
} PassPlacement;

static struct {
    SDL_GPUDevice *device;
    uint32_t renderHeight; // The host's pixels for the N64's N64_LINES
    // The width of the targets of the N64's screen, SCREEN_COLUMNS wide, in
    // the host's pixels: their N64 pixels' and the margins beside them
    uint32_t screenPixelWidth;
    SDL_GPUSampleCount sampleCount;
    SDL_GPUTextureFormat depthFormat;
    SDL_GPUShader *vertexShader;
    SDL_GPUShader *fragmentShader;
    // By pipeline key, without and with a depth target
    SDL_GPUGraphicsPipeline *pipelines[PIPELINE_KEY_COUNT][2];
    SDL_GPUTexture *atlas;
    SDL_GPUSampler *atlasSampler;
    // Filters the render targets that draws sample
    SDL_GPUSampler *targetSampler;
    // Bound for draws that sample no target, which the shader never reads
    SDL_GPUTexture *noTarget;
    // Writes the staging texture's pixels to a multisampled target
    SDL_GPUGraphicsPipeline *writePipeline;
    GrowableBuffer vertices;
    GrowableBuffer materials;
    GrowableTransfer upload;
    GrowableTransfer pixelUpload;
    GrowableTransfer pixelDownload;
    // A texture at the N64's resolution, between memory and scaled targets
    SDL_GPUTexture *staging;
    uint32_t stagingWidth;
    uint32_t stagingHeight;
    uint32_t noiseSeed;
    FramesInFlight framesInFlight;
    // Held from the start of a command buffer until it's submitted
    SDL_Mutex *recordingLock;
} f_Gpu;

static uint32_t GrownSize(uint32_t needed) {
    uint32_t size = BUFFER_GROWTH_MIN;

    while (size < needed) {
        size *= 2;
    }

    return size;
}

static void ReserveBuffer(GrowableBuffer *buffer, uint32_t size, SDL_GPUBufferUsageFlags usage) {
    SDL_GPUBufferCreateInfo info;

    if (buffer->size >= size) {
        return;
    }

    // A buffer that pending work still reads is released when the work is
    // done
    if (buffer->buffer != NULL) {
        SDL_ReleaseGPUBuffer(f_Gpu.device, buffer->buffer);
    }

    SDL_zero(info);
    info.usage = usage;
    info.size = GrownSize(size);
    buffer->buffer = SDL_CreateGPUBuffer(f_Gpu.device, &info);
    if (buffer->buffer == NULL) {
        PcFatalError("Can't create a GPU buffer of %u bytes: %s", info.size, SDL_GetError());
    }

    buffer->size = info.size;
}

static void ReserveTransfer(
    GrowableTransfer *transfer,
    uint32_t size,
    SDL_GPUTransferBufferUsage usage
) {
    SDL_GPUTransferBufferCreateInfo info;

    if (transfer->size >= size) {
        return;
    }

    if (transfer->buffer != NULL) {
        SDL_ReleaseGPUTransferBuffer(f_Gpu.device, transfer->buffer);
    }

    SDL_zero(info);
    info.usage = usage;
    info.size = GrownSize(size);
    transfer->buffer = SDL_CreateGPUTransferBuffer(f_Gpu.device, &info);
    if (transfer->buffer == NULL) {
        PcFatalError("Can't create a transfer buffer of %u bytes: %s", info.size, SDL_GetError());
    }

    transfer->size = info.size;
}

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
) {
    SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(device);
    SDL_GPUShaderCreateInfo info;
    SDL_GPUShader *shader;

    SDL_zero(info);
    info.stage = stage;
    info.num_samplers = samplerCount;
    info.num_storage_buffers = storageBufferCount;
    info.num_uniform_buffers = uniformBufferCount;
    if (formats & SDL_GPU_SHADERFORMAT_SPIRV) {
        info.format = SDL_GPU_SHADERFORMAT_SPIRV;
        info.code = spirv;
        info.code_size = spirvSize;
        info.entrypoint = "main";
    }
    else if (formats & SDL_GPU_SHADERFORMAT_MSL) {
        info.format = SDL_GPU_SHADERFORMAT_MSL;
        info.code = msl;
        // The size leaves out the terminating zero
        info.code_size = mslSize - 1;
        info.entrypoint = "main0";
    }
    else {
        PcFatalError("The GPU takes neither SPIR-V nor MSL shaders");
    }

    shader = SDL_CreateGPUShader(device, &info);
    if (shader == NULL) {
        PcFatalError("Can't create a shader: %s", SDL_GetError());
    }

    return shader;
}

static SDL_GPUBlendFactor DestinationBlendFactor(uint32_t destination) {
    switch (destination) {
        case DESTINATION_ZERO:
            return SDL_GPU_BLENDFACTOR_ZERO;
        case DESTINATION_ONE:
            return SDL_GPU_BLENDFACTOR_ONE;
        case DESTINATION_SOURCE_ALPHA:
            return SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        case DESTINATION_DESTINATION_ALPHA:
            return SDL_GPU_BLENDFACTOR_DST_ALPHA;
        case DESTINATION_ONE_MINUS_SOURCE_ALPHA:
            return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        default:
            SDL_assert(!"An unknown destination factor");
            return SDL_GPU_BLENDFACTOR_ZERO;
    }
}

// The blend that a key's bits ask for. The shader gives its share of the
// blender's sum, so the GPU adds memory times the destination factor.
static SDL_GPUColorTargetBlendState BlendState(uint16_t key) {
    SDL_GPUColorTargetBlendState blend;
    uint32_t destination = (key & PIPELINE_DESTINATION_MASK) >> PIPELINE_DESTINATION_SHIFT;

    SDL_zero(blend);
    blend.color_write_mask =
        SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
    if (key & PIPELINE_WRITE_ALPHA) {
        blend.color_write_mask |= SDL_GPU_COLORCOMPONENT_A;
    }

    if (key & PIPELINE_DEPTH_ONLY) {
        blend.color_write_mask = 0;
    }

    blend.enable_color_write_mask = true;
    if (key & PIPELINE_BLEND) {
        blend.enable_blend = true;
        blend.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        blend.dst_color_blendfactor = DestinationBlendFactor(destination);
        blend.color_blend_op = SDL_GPU_BLENDOP_ADD;
        // Alpha isn't written where draws blend
        blend.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        blend.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        blend.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    }

    return blend;
}

static SDL_GPUGraphicsPipeline *CreatePipeline(uint16_t key, bool hasDepth) {
    SDL_GPUVertexBufferDescription vertexBuffer;
    SDL_GPUVertexAttribute attributes[4];
    SDL_GPUColorTargetDescription colorTarget;
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUGraphicsPipeline *pipeline;

    SDL_zero(vertexBuffer);
    vertexBuffer.slot = 0;
    vertexBuffer.pitch = sizeof(GfxVertex);
    vertexBuffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;

    SDL_zeroa(attributes);
    attributes[0].location = 0;
    attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
    attributes[0].offset = offsetof(GfxVertex, position);
    attributes[1].location = 1;
    attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    attributes[1].offset = offsetof(GfxVertex, texCoord);
    attributes[2].location = 2;
    attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;
    attributes[2].offset = offsetof(GfxVertex, color);
    attributes[3].location = 3;
    attributes[3].format = SDL_GPU_VERTEXELEMENTFORMAT_UINT;
    attributes[3].offset = offsetof(GfxVertex, material);

    SDL_zero(colorTarget);
    colorTarget.format = COLOR_FORMAT;
    colorTarget.blend_state = BlendState(key);

    SDL_zero(info);
    info.vertex_shader = f_Gpu.vertexShader;
    info.fragment_shader = f_Gpu.fragmentShader;
    info.vertex_input_state.vertex_buffer_descriptions = &vertexBuffer;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attributes;
    info.vertex_input_state.num_vertex_attributes = SDL_arraysize(attributes);
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    info.rasterizer_state.enable_depth_clip = true;
    info.multisample_state.sample_count = f_Gpu.sampleCount;
    info.multisample_state.enable_alpha_to_coverage = (key & PIPELINE_ALPHA_TO_COVERAGE) != 0;
    if (key & PIPELINE_DEPTH_DECAL) {
        info.rasterizer_state.enable_depth_bias = true;
        info.rasterizer_state.depth_bias_constant_factor = DECAL_DEPTH_BIAS;
        info.rasterizer_state.depth_bias_slope_factor = DECAL_SLOPE_BIAS;
    }

    // A GPU writes depth only where it tests it, so a write without a test
    // tests with a compare that always passes
    if (hasDepth && (key & (PIPELINE_DEPTH_TEST | PIPELINE_DEPTH_WRITE))) {
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = (key & PIPELINE_DEPTH_WRITE) != 0;
        info.depth_stencil_state.compare_op = (key & PIPELINE_DEPTH_TEST) ?
            SDL_GPU_COMPAREOP_LESS_OR_EQUAL :
            SDL_GPU_COMPAREOP_ALWAYS;
    }

    info.target_info.color_target_descriptions = &colorTarget;
    info.target_info.num_color_targets = 1;
    info.target_info.has_depth_stencil_target = hasDepth;
    info.target_info.depth_stencil_format = f_Gpu.depthFormat;

    pipeline = SDL_CreateGPUGraphicsPipeline(f_Gpu.device, &info);
    if (pipeline == NULL) {
        PcFatalError("Can't create the pipeline for key 0x%03X: %s", key, SDL_GetError());
    }

    return pipeline;
}

static SDL_GPUGraphicsPipeline *UsePipeline(uint16_t key, bool hasDepth) {
    SDL_GPUGraphicsPipeline **pipeline;

    SDL_assert(key < PIPELINE_KEY_COUNT);
    // One sample a pixel has no coverage to give, so those draws share the
    // pipeline without it, and the shader's threshold covers them
    if (f_Gpu.sampleCount == SDL_GPU_SAMPLECOUNT_1) {
        key &= (uint16_t)~PIPELINE_ALPHA_TO_COVERAGE;
    }

    pipeline = &f_Gpu.pipelines[key][hasDepth ? 1 : 0];
    if (*pipeline == NULL) {
        *pipeline = CreatePipeline(key, hasDepth);
    }

    return *pipeline;
}

// A pipeline that the game's draws use: its key, and whether its pass has
// a depth target
typedef struct PipelineUse {
    uint16_t key;
    bool hasDepth;
} PipelineUse;

#define ALPHA_BLEND \
    (PIPELINE_BLEND | (DESTINATION_ONE_MINUS_SOURCE_ALPHA << PIPELINE_DESTINATION_SHIFT))
#define ADDITIVE_BLEND (PIPELINE_BLEND | (DESTINATION_ONE << PIPELINE_DESTINATION_SHIFT))
#define DEPTH_BUFFERED (PIPELINE_DEPTH_TEST | PIPELINE_DEPTH_WRITE)

// Every pipeline that the recorded sessions' draws use. A driver that
// compiles a pipeline afresh, as on a game's first start, takes tens of
// milliseconds over each, which would stall the first frame to draw with
// it, so InitGpuBackend makes these first. Others are made when first used.
// With one sample a pixel, the ones that take coverage from alpha are the
// ones without it.
static const PipelineUse f_PipelinesToPrepare[] = {
    {0, false},
    {0, true},
    {PIPELINE_DEPTH_WRITE, true},
    {DEPTH_BUFFERED, true},
    {ADDITIVE_BLEND | PIPELINE_DEPTH_WRITE, true},
    {ADDITIVE_BLEND | DEPTH_BUFFERED, true},
    {ALPHA_BLEND, false},
    {ALPHA_BLEND, true},
    {ALPHA_BLEND | PIPELINE_DEPTH_TEST, true},
    {ALPHA_BLEND | DEPTH_BUFFERED, true},
    {PIPELINE_WRITE_ALPHA, false},
    {PIPELINE_DEPTH_ONLY | PIPELINE_DEPTH_WRITE, true},
    {PIPELINE_ALPHA_TO_COVERAGE, false},
    {PIPELINE_ALPHA_TO_COVERAGE, true},
    {PIPELINE_ALPHA_TO_COVERAGE | PIPELINE_DEPTH_WRITE, true},
    {PIPELINE_ALPHA_TO_COVERAGE | DEPTH_BUFFERED, true},
};

static void PreparePipelines(void) {
    size_t i;

    for (i = 0; i < SDL_arraysize(f_PipelinesToPrepare); i++) {
        (void)UsePipeline(f_PipelinesToPrepare[i].key, f_PipelinesToPrepare[i].hasDepth);
    }
}

// Depth targets are never sampled: copies between them are copy passes
#define DEPTH_USAGE SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET

static SDL_GPUTextureFormat ChooseDepthFormat(void) {
    if (SDL_GPUTextureSupportsFormat(
            f_Gpu.device,
            SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
            SDL_GPU_TEXTURETYPE_2D,
            DEPTH_USAGE
        )) {
        return SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    }

    return SDL_GPU_TEXTUREFORMAT_D24_UNORM;
}

static SDL_GPUSampler *CreateSampler(SDL_GPUFilter filter) {
    SDL_GPUSamplerCreateInfo info;
    SDL_GPUSampler *sampler;

    SDL_zero(info);
    info.min_filter = filter;
    info.mag_filter = filter;
    info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler = SDL_CreateGPUSampler(f_Gpu.device, &info);
    if (sampler == NULL) {
        PcFatalError("Can't create a sampler: %s", SDL_GetError());
    }

    return sampler;
}

static SDL_GPUTexture *CreateTexture(
    SDL_GPUTextureFormat format,
    SDL_GPUTextureUsageFlags usage,
    uint32_t width,
    uint32_t height,
    uint32_t layerCount,
    SDL_GPUSampleCount sampleCount
) {
    SDL_GPUTextureCreateInfo info;
    SDL_GPUTexture *texture;

    SDL_zero(info);
    info.type = layerCount > 1 ? SDL_GPU_TEXTURETYPE_2D_ARRAY : SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = usage;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = layerCount;
    info.num_levels = 1;
    info.sample_count = sampleCount;
    texture = SDL_CreateGPUTexture(f_Gpu.device, &info);
    if (texture == NULL) {
        PcFatalError("Can't create a %ux%u texture: %s", width, height, SDL_GetError());
    }

    return texture;
}

// SDL asks a device by default for features that the renderer doesn't use,
// and that some GPUs lack, such as ARM's Mali, which has no clip distances
SDL_GPUDevice *CreateGpuDevice(bool isDebug) {
    SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_GPUDevice *device;

    if (properties == 0) {
        return NULL;
    }

    (void)SDL_SetBooleanProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, isDebug);
    (void)
        SDL_SetBooleanProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
    // Only Apple's builds carry MSL, as only Apple's GPUs take it
    (void)SDL_SetBooleanProperty(
        properties,
        SDL_PROP_GPU_DEVICE_CREATE_SHADERS_MSL_BOOLEAN,
        MG64_SHADERS_MSL
    );
    (void)SDL_SetBooleanProperty(
        properties,
        SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN,
        false
    );
    // The pipelines clip at the near and far planes rather than clamp
    (void)SDL_SetBooleanProperty(
        properties,
        SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN,
        false
    );
    (void)SDL_SetBooleanProperty(
        properties,
        SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN,
        false
    );
    (void)SDL_SetBooleanProperty(
        properties,
        SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN,
        false
    );
    device = SDL_CreateGPUDeviceWithProperties(properties);
    SDL_DestroyProperties(properties);
    return device;
}

// The most samples a pixel, up to the count asked for, that the device has
// for both the color targets and the depth targets
static SDL_GPUSampleCount ChooseSampleCount(SDL_GPUSampleCount requested) {
    SDL_GPUSampleCount count = requested;

    while (count > SDL_GPU_SAMPLECOUNT_1 &&
        !(SDL_GPUTextureSupportsSampleCount(f_Gpu.device, COLOR_FORMAT, count) &&
            SDL_GPUTextureSupportsSampleCount(f_Gpu.device, f_Gpu.depthFormat, count))) {
        count--;
    }

    return count;
}

// The pipeline that draws the staging texture's pixels into a multisampled
// target, as the presenter's blits do into one that isn't
static SDL_GPUGraphicsPipeline *CreateWritePipeline(void) {
    SDL_GPUColorTargetDescription colorTarget;
    SDL_GPUGraphicsPipelineCreateInfo info;
    SDL_GPUGraphicsPipeline *pipeline;

    SDL_zero(colorTarget);
    colorTarget.format = COLOR_FORMAT;
    SDL_zero(info);
    info.vertex_shader = CreateGpuShader(
        f_Gpu.device,
        SDL_GPU_SHADERSTAGE_VERTEX,
        write_target_vert_spirv,
        sizeof(write_target_vert_spirv),
        write_target_vert_msl,
        sizeof(write_target_vert_msl),
        0,
        0,
        0
    );
    info.fragment_shader = CreateGpuShader(
        f_Gpu.device,
        SDL_GPU_SHADERSTAGE_FRAGMENT,
        write_target_frag_spirv,
        sizeof(write_target_frag_spirv),
        write_target_frag_msl,
        sizeof(write_target_frag_msl),
        1,
        0,
        1
    );
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
    // The device has no depth clamping (see CreateGpuDevice)
    info.rasterizer_state.enable_depth_clip = true;
    info.multisample_state.sample_count = f_Gpu.sampleCount;
    info.target_info.color_target_descriptions = &colorTarget;
    info.target_info.num_color_targets = 1;
    pipeline = SDL_CreateGPUGraphicsPipeline(f_Gpu.device, &info);
    SDL_ReleaseGPUShader(f_Gpu.device, info.vertex_shader);
    SDL_ReleaseGPUShader(f_Gpu.device, info.fragment_shader);
    if (pipeline == NULL) {
        PcFatalError("Can't create the pipeline that writes targets: %s", SDL_GetError());
    }

    return pipeline;
}

// The edge in a target's pixels of the N64's pixel edge n, rounded to the
// nearest. Each of the N64's pixels covers the target's pixels from its
// left edge's to its right edge's, so that at a scale that isn't whole,
// neighbors still meet without a gap or an overlap.
static uint32_t ToTarget(uint32_t n) {
    return (uint32_t)((((uint64_t)n * f_Gpu.renderHeight) + (N64_LINES / 2)) / N64_LINES);
}

// The target's pixels that count of the N64's, from first, cover
static uint32_t TargetSpan(uint32_t first, uint32_t count) {
    return ToTarget(first + count) - ToTarget(first);
}

// The target's column at the N64's column x
static uint32_t TargetX(const GfxTarget *target, uint32_t x) {
    return target->margin + ToTarget(x);
}

// The target's column at the N64's column edge x, where an edge at either
// side of the image, or within its border, reaches the side of its
// margins: as far as a scissor that spans the screen extends on a wide one
static uint32_t TargetEdgeX(const GfxTarget *target, uint32_t x) {
    uint32_t reach = (target->margin != 0) ? SCREEN_BORDER_COLUMNS : 0;

    if (x <= reach) {
        return 0;
    }

    return (x + reach >= target->width) ? target->pixelWidth : TargetX(target, x);
}

void InitGpuBackend(
    SDL_GPUDevice *device,
    uint32_t renderHeight,
    SDL_GPUSampleCount sampleCount
) {
    SDL_assert(device != NULL && renderHeight >= N64_LINES);
    SDL_zero(f_Gpu);
    f_Gpu.device = device;
    f_Gpu.recordingLock = SDL_CreateMutex();
    if (f_Gpu.recordingLock == NULL) {
        PcFatalError("Can't create the GPU's recording lock: %s", SDL_GetError());
    }

    f_Gpu.renderHeight = renderHeight;
    f_Gpu.screenPixelWidth = ToTarget(SCREEN_COLUMNS);
    f_Gpu.depthFormat = ChooseDepthFormat();
    f_Gpu.sampleCount = ChooseSampleCount(sampleCount);
    f_Gpu.vertexShader = CreateGpuShader(
        device,
        SDL_GPU_SHADERSTAGE_VERTEX,
        rdp_vert_spirv,
        sizeof(rdp_vert_spirv),
        rdp_vert_msl,
        sizeof(rdp_vert_msl),
        0,
        0,
        1
    );
    f_Gpu.fragmentShader = CreateGpuShader(
        device,
        SDL_GPU_SHADERSTAGE_FRAGMENT,
        rdp_frag_spirv,
        sizeof(rdp_frag_spirv),
        rdp_frag_msl,
        sizeof(rdp_frag_msl),
        2,
        1,
        2
    );
    f_Gpu.atlas = CreateTexture(
        COLOR_FORMAT,
        SDL_GPU_TEXTUREUSAGE_SAMPLER,
        ATLAS_SIDE,
        ATLAS_SIDE,
        ATLAS_LAYER_COUNT,
        SDL_GPU_SAMPLECOUNT_1
    );
    // The shader fetches texels itself, so the sampler never filters
    f_Gpu.atlasSampler = CreateSampler(SDL_GPU_FILTER_NEAREST);
    f_Gpu.targetSampler = CreateSampler(SDL_GPU_FILTER_LINEAR);
    f_Gpu.noTarget = CreateTexture(
        COLOR_FORMAT,
        SDL_GPU_TEXTUREUSAGE_SAMPLER,
        1,
        1,
        1,
        SDL_GPU_SAMPLECOUNT_1
    );
    if (f_Gpu.sampleCount != SDL_GPU_SAMPLECOUNT_1) {
        f_Gpu.writePipeline = CreateWritePipeline();
    }

    PreparePipelines();
}

void ShutdownGpuBackend(void) {
    SDL_GPUFence *fence;
    int key;

    if (f_Gpu.device == NULL) {
        return;
    }

    SDL_WaitForGPUIdle(f_Gpu.device);
    while ((fence = TakeOldestFrameInFlight(&f_Gpu.framesInFlight)) != NULL) {
        SDL_ReleaseGPUFence(f_Gpu.device, fence);
    }

    for (key = 0; key < PIPELINE_KEY_COUNT; key++) {
        SDL_ReleaseGPUGraphicsPipeline(f_Gpu.device, f_Gpu.pipelines[key][0]);
        SDL_ReleaseGPUGraphicsPipeline(f_Gpu.device, f_Gpu.pipelines[key][1]);
    }

    SDL_ReleaseGPUGraphicsPipeline(f_Gpu.device, f_Gpu.writePipeline);
    SDL_ReleaseGPUShader(f_Gpu.device, f_Gpu.vertexShader);
    SDL_ReleaseGPUShader(f_Gpu.device, f_Gpu.fragmentShader);
    SDL_ReleaseGPUTexture(f_Gpu.device, f_Gpu.atlas);
    SDL_ReleaseGPUTexture(f_Gpu.device, f_Gpu.staging);
    SDL_ReleaseGPUSampler(f_Gpu.device, f_Gpu.atlasSampler);
    SDL_ReleaseGPUSampler(f_Gpu.device, f_Gpu.targetSampler);
    SDL_ReleaseGPUTexture(f_Gpu.device, f_Gpu.noTarget);
    SDL_ReleaseGPUBuffer(f_Gpu.device, f_Gpu.vertices.buffer);
    SDL_ReleaseGPUBuffer(f_Gpu.device, f_Gpu.materials.buffer);
    SDL_ReleaseGPUTransferBuffer(f_Gpu.device, f_Gpu.upload.buffer);
    SDL_ReleaseGPUTransferBuffer(f_Gpu.device, f_Gpu.pixelUpload.buffer);
    SDL_ReleaseGPUTransferBuffer(f_Gpu.device, f_Gpu.pixelDownload.buffer);
    SDL_DestroyMutex(f_Gpu.recordingLock);
    SDL_zero(f_Gpu);
}

void ResizeGpuBackend(uint32_t renderHeight, SDL_GPUSampleCount sampleCount) {
    const SDL_GPUSampleCount chosen = ChooseSampleCount(sampleCount);
    int key;

    SDL_assert(renderHeight >= N64_LINES);
    SDL_WaitForGPUIdle(f_Gpu.device);
    f_Gpu.renderHeight = renderHeight;
    f_Gpu.screenPixelWidth = ToTarget(SCREEN_COLUMNS);
    if (chosen == f_Gpu.sampleCount) {
        return;
    }

    // The pipelines draw into targets of the samples they were made for
    for (key = 0; key < PIPELINE_KEY_COUNT; key++) {
        SDL_ReleaseGPUGraphicsPipeline(f_Gpu.device, f_Gpu.pipelines[key][0]);
        SDL_ReleaseGPUGraphicsPipeline(f_Gpu.device, f_Gpu.pipelines[key][1]);
        f_Gpu.pipelines[key][0] = NULL;
        f_Gpu.pipelines[key][1] = NULL;
    }

    SDL_ReleaseGPUGraphicsPipeline(f_Gpu.device, f_Gpu.writePipeline);
    f_Gpu.writePipeline = NULL;
    f_Gpu.sampleCount = chosen;
    if (f_Gpu.sampleCount != SDL_GPU_SAMPLECOUNT_1) {
        f_Gpu.writePipeline = CreateWritePipeline();
    }

    PreparePipelines();
}

uint32_t GpuBackendRenderHeight(void) {
    return f_Gpu.renderHeight;
}

uint32_t GpuBackendTargetPixels(uint32_t n64Pixels) {
    return ToTarget(n64Pixels);
}

void SetGpuBackendScreenAspect(uint32_t aspectWidth, uint32_t aspectHeight) {
    uint32_t width = ToTarget(SCREEN_COLUMNS);

    SDL_assert(aspectWidth != 0 && aspectHeight != 0);
    if ((uint64_t)aspectWidth * SCREEN_ROWS > (uint64_t)aspectHeight * SCREEN_COLUMNS) {
        // As wide as the aspect makes the render height, with an even
        // margin on each side
        width = (uint32_t)(((uint64_t)f_Gpu.renderHeight * aspectWidth) / aspectHeight);
        width = ToTarget(SCREEN_COLUMNS) + (((width - ToTarget(SCREEN_COLUMNS)) / 2) * 2);
    }

    f_Gpu.screenPixelWidth = width;
}

void BackendClearDepthLater(GfxTarget *target) {
    SDL_assert(target != NULL && target->isDepth);
    target->needsClear = true;
}

uint32_t GpuBackendScreenPixelWidth(void) {
    return f_Gpu.screenPixelWidth;
}

uint32_t GpuTargetPixelWidth(const GfxTarget *target) {
    return target->pixelWidth;
}

SDL_GPUSampleCount GpuBackendSampleCount(void) {
    return f_Gpu.sampleCount;
}

SDL_GPUTexture *GpuTargetTexture(const GfxTarget *target) {
    return target->resolved;
}

static bool IsMultisampled(const GfxTarget *target) {
    return target->resolved != target->texture;
}

static SDL_GPUCommandBuffer *AcquireCommandBuffer(void);
static void Submit(SDL_GPUCommandBuffer *commands);
static SDL_GPUTexture *UseStaging(uint32_t width, uint32_t height);

// Clears a new color target to black. What memory uploads cover, the N64's
// pixels, they overwrite, but a wide screen's margins beside rows that the
// game never draws, such as its border's, would otherwise show whatever the
// GPU's memory held.
static void ClearNewTarget(GfxTarget *target) {
    SDL_GPUCommandBuffer *commands = AcquireCommandBuffer();
    SDL_GPUColorTargetInfo color;
    SDL_GPURenderPass *render;

    SDL_zero(color);
    color.texture = target->texture;
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.clear_color.a = 1.0f;
    if (target->texture != target->resolved) {
        color.store_op = SDL_GPU_STOREOP_RESOLVE_AND_STORE;
        color.resolve_texture = target->resolved;
    }
    else {
        color.store_op = SDL_GPU_STOREOP_STORE;
    }

    render = SDL_BeginGPURenderPass(commands, &color, 1, NULL);
    if (render == NULL) {
        PcFatalError("Can't begin a render pass: %s", SDL_GetError());
    }

    SDL_EndGPURenderPass(render);
    Submit(commands);
}

GfxTarget *BackendCreateTarget(uint32_t width, uint32_t height, bool isDepth) {
    GfxTarget *target = SDL_calloc(1, sizeof(*target));

    if (target == NULL) {
        PcFatalError("Out of memory for a render target");
    }

    target->width = width;
    target->height = height;
    target->pixelWidth = ToTarget(width);
    target->pixelHeight = ToTarget(height);
    if (width == SCREEN_COLUMNS) {
        target->pixelWidth = f_Gpu.screenPixelWidth;
        target->margin = (target->pixelWidth - ToTarget(width)) / 2;
    }

    target->isDepth = isDepth;
    target->needsClear = isDepth;
    if (isDepth) {
        // Depth is drawn with color's samples, and never resolved
        target->texture = CreateTexture(
            f_Gpu.depthFormat,
            DEPTH_USAGE,
            target->pixelWidth,
            ToTarget(height),
            1,
            f_Gpu.sampleCount
        );
        target->resolved = target->texture;
        return target;
    }

    target->resolved = CreateTexture(
        COLOR_FORMAT,
        SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        target->pixelWidth,
        ToTarget(height),
        1,
        SDL_GPU_SAMPLECOUNT_1
    );
    target->texture = target->resolved;
    if (f_Gpu.sampleCount != SDL_GPU_SAMPLECOUNT_1) {
        // A multisampled texture can only be drawn into, or copied
        target->texture = CreateTexture(
            COLOR_FORMAT,
            SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
            target->pixelWidth,
            ToTarget(height),
            1,
            f_Gpu.sampleCount
        );
    }

    ClearNewTarget(target);
    return target;
}

void BackendScaleTarget(const GfxTarget *source, GfxTarget *destination) {
    // Each target's pixels for one of the N64's, and the N64's columns,
    // counted from the left of its pixels, that the two have in common
    const float sourceScale = (float)source->pixelHeight / (float)source->height;
    const float scale = (float)destination->pixelHeight / (float)destination->height;
    const float left = SDL_max(
        -(float)source->margin / sourceScale,
        -(float)destination->margin / scale
    );
    const float right = SDL_min(
        (float)(source->pixelWidth - source->margin) / sourceScale,
        (float)(destination->pixelWidth - destination->margin) / scale
    );
    const float rows = (float)SDL_min(source->height, destination->height);
    SDL_GPUCommandBuffer *commands;
    SDL_GPUBlitInfo blit;

    SDL_assert(!source->isDepth && !destination->isDepth);
    if (right <= left || rows <= 0.0f) {
        return;
    }

    commands = AcquireCommandBuffer();
    SDL_zero(blit);
    blit.source.texture = source->resolved;
    blit.source.x = (Uint32)SDL_lroundf((float)source->margin + (left * sourceScale));
    blit.source.w = (Uint32)SDL_lroundf((right - left) * sourceScale);
    blit.source.h = (Uint32)SDL_lroundf(rows * sourceScale);
    blit.destination.texture = destination->resolved;
    blit.destination.x = (Uint32)SDL_lroundf((float)destination->margin + (left * scale));
    blit.destination.w = (Uint32)SDL_lroundf((right - left) * scale);
    blit.destination.h = (Uint32)SDL_lroundf(rows * scale);
    blit.load_op = SDL_GPU_LOADOP_LOAD;
    blit.filter = SDL_GPU_FILTER_LINEAR;
    SDL_BlitGPUTexture(commands, &blit);
    if (destination->texture != destination->resolved) {
        // A multisampled texture can't be blitted into, so the picture goes
        // through the staging texture, and every sample of each pixel takes
        // its color, as the write pipeline draws at one pixel for one
        SDL_GPUTexture *staging = UseStaging(destination->pixelWidth, destination->pixelHeight);
        SDL_GPUTextureSamplerBinding binding = {staging, f_Gpu.atlasSampler};
        SDL_GPUColorTargetInfo color;
        SDL_GPUViewport viewport;
        SDL_GPURenderPass *render;
        WritePlacement placement;

        SDL_zero(blit);
        blit.source.texture = destination->resolved;
        blit.source.w = destination->pixelWidth;
        blit.source.h = destination->pixelHeight;
        blit.destination.texture = staging;
        blit.destination.w = destination->pixelWidth;
        blit.destination.h = destination->pixelHeight;
        blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
        blit.filter = SDL_GPU_FILTER_NEAREST;
        SDL_BlitGPUTexture(commands, &blit);
        SDL_zero(placement);
        placement.renderHeight = N64_LINES;
        SDL_PushGPUFragmentUniformData(commands, 0, &placement, sizeof(placement));
        SDL_zero(color);
        color.texture = destination->texture;
        color.load_op = SDL_GPU_LOADOP_DONT_CARE;
        color.store_op = SDL_GPU_STOREOP_RESOLVE_AND_STORE;
        color.resolve_texture = destination->resolved;
        render = SDL_BeginGPURenderPass(commands, &color, 1, NULL);
        if (render == NULL) {
            PcFatalError("Can't begin a render pass: %s", SDL_GetError());
        }

        SDL_zero(viewport);
        viewport.w = (float)destination->pixelWidth;
        viewport.h = (float)destination->pixelHeight;
        viewport.max_depth = 1.0f;
        SDL_BindGPUGraphicsPipeline(render, f_Gpu.writePipeline);
        SDL_SetGPUViewport(render, &viewport);
        SDL_BindGPUFragmentSamplers(render, 0, &binding, 1);
        SDL_DrawGPUPrimitives(render, 3, 1, 0, 0);
        SDL_EndGPURenderPass(render);
    }

    Submit(commands);
}

void BackendDestroyTarget(GfxTarget *target) {
    if (target == NULL) {
        return;
    }

    // SDL_GPU keeps the textures until the work that uses them is done
    if (IsMultisampled(target)) {
        SDL_ReleaseGPUTexture(f_Gpu.device, target->resolved);
    }

    SDL_ReleaseGPUTexture(f_Gpu.device, target->texture);
    SDL_free(target);
}

SDL_GPUCommandBuffer *BeginGpuCommands(void) {
    SDL_GPUCommandBuffer *commands;

    SDL_assert(f_Gpu.recordingLock != NULL);
    SDL_LockMutex(f_Gpu.recordingLock);
    commands = SDL_AcquireGPUCommandBuffer(f_Gpu.device);
    if (commands == NULL) {
        SDL_UnlockMutex(f_Gpu.recordingLock);
    }

    return commands;
}

bool SubmitGpuCommands(SDL_GPUCommandBuffer *commands) {
    bool isSubmitted = SDL_SubmitGPUCommandBuffer(commands);

    SDL_UnlockMutex(f_Gpu.recordingLock);
    return isSubmitted;
}

SDL_GPUFence *SubmitGpuCommandsWithFence(SDL_GPUCommandBuffer *commands) {
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);

    SDL_UnlockMutex(f_Gpu.recordingLock);
    return fence;
}

static SDL_GPUCommandBuffer *AcquireCommandBuffer(void) {
    SDL_GPUCommandBuffer *commands = BeginGpuCommands();

    if (commands == NULL) {
        PcFatalError("Can't acquire a GPU command buffer: %s", SDL_GetError());
    }

    return commands;
}

static void Submit(SDL_GPUCommandBuffer *commands) {
    if (!SubmitGpuCommands(commands)) {
        PcFatalError("Can't submit GPU commands: %s", SDL_GetError());
    }
}

// Submits a frame, then waits for the oldest frame in flight once there
// are more than FRAMES_IN_FLIGHT, so that the CPU never runs far ahead of
// the GPU. Its fence also covers the copies submitted before it.
static void SubmitFrame(SDL_GPUCommandBuffer *commands) {
    SDL_GPUFence *fence = SubmitGpuCommandsWithFence(commands);
    SDL_GPUFence *oldest;

    if (fence == NULL) {
        PcFatalError("Can't submit GPU commands: %s", SDL_GetError());
    }

    oldest = AddFrameInFlight(&f_Gpu.framesInFlight, fence);
    if (oldest != NULL) {
        SDL_WaitForGPUFences(f_Gpu.device, true, &oldest, 1);
        SDL_ReleaseGPUFence(f_Gpu.device, oldest);
    }
}

// Copies a rectangle of the N64's pixels between two targets' textures of
// the same samples a pixel, at the targets' scale. A copy that spans both
// images, as wide as each other, at the same columns in each, takes their
// margins with it.
static void CopyPixels(
    SDL_GPUCopyPass *copy,
    const GfxTarget *sourceTarget,
    SDL_GPUTexture *source,
    uint32_t sourceX,
    uint32_t sourceY,
    const GfxTarget *destinationTarget,
    SDL_GPUTexture *destination,
    uint32_t x,
    uint32_t y,
    uint32_t width,
    uint32_t height
) {
    // At a scale that isn't whole, the same pixels can span one more of
    // the target's at one place than another; the copy takes the fewer, so
    // that it stays within both textures
    uint32_t copyWidth = SDL_min(TargetSpan(sourceX, width), TargetSpan(x, width));
    uint32_t copyHeight = SDL_min(TargetSpan(sourceY, height), TargetSpan(y, height));
    SDL_GPUTextureLocation from;
    SDL_GPUTextureLocation to;

    SDL_zero(from);
    from.texture = source;
    from.x = TargetX(sourceTarget, sourceX);
    from.y = ToTarget(sourceY);
    SDL_zero(to);
    to.texture = destination;
    to.x = TargetX(destinationTarget, x);
    to.y = ToTarget(y);
    if (sourceX == x && sourceTarget->margin == destinationTarget->margin &&
        sourceTarget->pixelWidth == destinationTarget->pixelWidth &&
        TargetEdgeX(sourceTarget, x) == 0 &&
        TargetEdgeX(sourceTarget, x + width) == sourceTarget->pixelWidth) {
        // A copy of the screen's whole width, or all but its border, as the
        // game copies its saved frame, takes the margins too
        from.x = 0;
        to.x = 0;
        copyWidth = sourceTarget->pixelWidth;
    }

    SDL_CopyGPUTextureToTexture(copy, &from, &to, copyWidth, copyHeight, 1, false);
}

// Copies a color target's samples and its resolved pixels alike, so that
// the resolved texture stays the samples' resolve without a render pass
static void CopyColorPixels(
    SDL_GPUCopyPass *copy,
    const GfxTarget *source,
    uint32_t sourceX,
    uint32_t sourceY,
    const GfxTarget *destination,
    uint32_t x,
    uint32_t y,
    uint32_t width,
    uint32_t height
) {
    CopyPixels(
        copy,
        source,
        source->texture,
        sourceX,
        sourceY,
        destination,
        destination->texture,
        x,
        y,
        width,
        height
    );
    if (IsMultisampled(source)) {
        CopyPixels(
            copy,
            source,
            source->resolved,
            sourceX,
            sourceY,
            destination,
            destination->resolved,
            x,
            y,
            width,
            height
        );
    }
}

void BackendCopyTarget(GfxTarget *source, GfxTarget *destination, uint32_t width, uint32_t height) {
    SDL_GPUCommandBuffer *commands = AcquireCommandBuffer();
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);

    SDL_assert(!source->isDepth && !destination->isDepth);
    CopyColorPixels(copy, source, 0, 0, destination, 0, 0, width, height);
    SDL_EndGPUCopyPass(copy);
    Submit(commands);
}

// The frame's uploads into one transfer buffer: vertices, then materials,
// then texels
static void UploadFrame(SDL_GPUCommandBuffer *commands, const GfxFrame *frame) {
    uint32_t vertexBytes = frame->vertexCount * (uint32_t)sizeof(GfxVertex);
    uint32_t materialBytes = frame->materialCount * (uint32_t)sizeof(GfxMaterial);
    uint32_t texelBytes = frame->texelCount * (uint32_t)sizeof(uint32_t);
    uint32_t materialOffset = vertexBytes;
    uint32_t texelOffset = materialOffset + materialBytes;
    SDL_GPUCopyPass *copy;
    uint8_t *mapped;
    uint32_t i;

    ReserveTransfer(&f_Gpu.upload, texelOffset + texelBytes, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD);
    ReserveBuffer(&f_Gpu.vertices, vertexBytes, SDL_GPU_BUFFERUSAGE_VERTEX);
    ReserveBuffer(&f_Gpu.materials, materialBytes, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ);

    // Cycling gives a transfer buffer that no pending upload reads
    mapped = SDL_MapGPUTransferBuffer(f_Gpu.device, f_Gpu.upload.buffer, true);
    if (mapped == NULL) {
        PcFatalError("Can't map the upload buffer: %s", SDL_GetError());
    }

    SDL_memcpy(mapped, frame->vertices, vertexBytes);
    SDL_memcpy(mapped + materialOffset, frame->materials, materialBytes);
    SDL_memcpy(mapped + texelOffset, frame->texels, texelBytes);
    SDL_UnmapGPUTransferBuffer(f_Gpu.device, f_Gpu.upload.buffer);

    copy = SDL_BeginGPUCopyPass(commands);
    if (vertexBytes != 0) {
        SDL_GPUTransferBufferLocation source = {f_Gpu.upload.buffer, 0};
        SDL_GPUBufferRegion destination = {f_Gpu.vertices.buffer, 0, vertexBytes};

        // Cycling leaves the vertices of frames still being drawn alone
        SDL_UploadToGPUBuffer(copy, &source, &destination, true);
    }

    if (materialBytes != 0) {
        SDL_GPUTransferBufferLocation source = {f_Gpu.upload.buffer, materialOffset};
        SDL_GPUBufferRegion destination = {f_Gpu.materials.buffer, 0, materialBytes};

        SDL_UploadToGPUBuffer(copy, &source, &destination, true);
    }

    for (i = 0; i < frame->uploadCount; i++) {
        const GfxTextureUpload *upload = &frame->uploads[i];
        SDL_GPUTextureTransferInfo source;
        SDL_GPUTextureRegion destination;

        SDL_zero(source);
        source.transfer_buffer = f_Gpu.upload.buffer;
        source.offset = texelOffset + (upload->texelOffset * (uint32_t)sizeof(uint32_t));
        source.pixels_per_row = upload->width;
        source.rows_per_layer = upload->height;
        SDL_zero(destination);
        destination.texture = f_Gpu.atlas;
        destination.layer = upload->layer;
        destination.x = upload->x;
        destination.y = upload->y;
        destination.w = upload->width;
        destination.h = upload->height;
        destination.d = 1;
        // The atlas keeps the textures uploaded before, so no cycling
        SDL_UploadToGPUTexture(copy, &source, &destination, false);
    }

    SDL_EndGPUCopyPass(copy);
}

// Begins the pass's render pass. One without draws only clears its depth,
// so it leaves out its target, which it would load and store for nothing.
static SDL_GPURenderPass *BeginPass(SDL_GPUCommandBuffer *commands, const GfxPass *pass) {
    SDL_GPUColorTargetInfo color;
    SDL_GPUDepthStencilTargetInfo depth;

    SDL_zero(color);
    color.texture = pass->target->texture;
    color.load_op = SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_STORE;
    if (IsMultisampled(pass->target)) {
        // The samples are kept for the next pass to draw over
        color.store_op = SDL_GPU_STOREOP_RESOLVE_AND_STORE;
        color.resolve_texture = pass->target->resolved;
    }

    if (pass->depth == NULL) {
        return SDL_BeginGPURenderPass(commands, &color, 1, NULL);
    }

    SDL_zero(depth);
    depth.texture = pass->depth->texture;
    depth.load_op = SDL_GPU_LOADOP_LOAD;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    if (pass->clearsDepth || pass->depth->needsClear) {
        depth.load_op = SDL_GPU_LOADOP_CLEAR;
        depth.clear_depth = pass->clearsDepth ? pass->depthClearValue : 1.0f;
        pass->depth->needsClear = false;
    }

    if (pass->drawCount == 0) {
        return SDL_BeginGPURenderPass(commands, NULL, 0, &depth);
    }

    return SDL_BeginGPURenderPass(commands, &color, 1, &depth);
}

// Binds the target that a draw samples, its resolved pixels, and pushes
// where the N64's pixels lie in it
static void BindSampledTarget(
    SDL_GPUCommandBuffer *commands,
    SDL_GPURenderPass *render,
    const GfxTarget *target,
    SDL_GPUTextureSamplerBinding samplers[2]
) {
    TargetPlacement placement;

    SDL_zero(placement);
    samplers[1].texture = f_Gpu.noTarget;
    if (target != NULL) {
        samplers[1].texture = target->resolved;
        placement.scale = (float)f_Gpu.renderHeight / (float)N64_LINES;
        placement.margin = (float)target->margin;
        placement.inverseWidth = 1.0f / (float)target->pixelWidth;
        placement.inverseHeight = 1.0f / (float)ToTarget(target->height);
    }

    SDL_PushGPUFragmentUniformData(commands, 1, &placement, sizeof(placement));
    SDL_BindGPUFragmentSamplers(render, 0, samplers, 2);
}

static void DrawPass(SDL_GPUCommandBuffer *commands, const GfxFrame *frame, const GfxPass *pass) {
    SDL_GPURenderPass *render;
    SDL_GPUBufferBinding vertexBinding = {f_Gpu.vertices.buffer, 0};
    SDL_GPUTextureSamplerBinding samplers[2] = {
        {f_Gpu.atlas, f_Gpu.atlasSampler},
        {f_Gpu.noTarget, f_Gpu.targetSampler},
    };
    SDL_GPUGraphicsPipeline *boundPipeline = NULL;
    GfxTarget *boundSampledTarget = NULL;
    GfxRect boundScissor;
    bool hasScissor = false;
    bool hasDepth = pass->depth != NULL;
    uint32_t i;

    render = BeginPass(commands, pass);
    if (render == NULL) {
        PcFatalError("Can't begin a render pass: %s", SDL_GetError());
    }

    if (pass->drawCount != 0) {
        PassPlacement placement;

        SDL_zero(placement);
        placement.xScale =
            (float)ToTarget(pass->target->width) / (float)pass->target->pixelWidth;
        SDL_PushGPUVertexUniformData(commands, 0, &placement, sizeof(placement));
        SDL_BindGPUVertexBuffers(render, 0, &vertexBinding, 1);
        SDL_BindGPUFragmentSamplers(render, 0, samplers, 2);
        SDL_BindGPUFragmentStorageBuffers(render, 0, &f_Gpu.materials.buffer, 1);
    }

    for (i = pass->firstDraw; i < pass->firstDraw + pass->drawCount; i++) {
        const GfxDraw *draw = &frame->draws[i];
        SDL_GPUGraphicsPipeline *pipeline = UsePipeline(draw->pipelineKey, hasDepth);

        if (pipeline != boundPipeline) {
            SDL_BindGPUGraphicsPipeline(render, pipeline);
            boundPipeline = pipeline;
        }

        if (draw->sampledTarget != boundSampledTarget) {
            BindSampledTarget(commands, render, draw->sampledTarget, samplers);
            boundSampledTarget = draw->sampledTarget;
        }

        if (!hasScissor || SDL_memcmp(&draw->scissor, &boundScissor, sizeof(boundScissor)) != 0) {
            SDL_Rect scissor;

            // A scissor at the image's sides reaches into its margins
            if (draw->scissor.keepsToImage) {
                scissor.x = (int)TargetX(pass->target, (uint32_t)draw->scissor.left);
                scissor.w = (int)TargetX(pass->target, (uint32_t)draw->scissor.right) - scissor.x;
            }
            else {
                scissor.x = (int)TargetEdgeX(pass->target, (uint32_t)draw->scissor.left);
                scissor.w =
                    (int)TargetEdgeX(pass->target, (uint32_t)draw->scissor.right) - scissor.x;
            }

            scissor.y = (int)ToTarget((uint32_t)draw->scissor.top);
            scissor.h = (int)ToTarget((uint32_t)draw->scissor.bottom) - scissor.y;
            SDL_SetGPUScissor(render, &scissor);
            boundScissor = draw->scissor;
            hasScissor = true;
        }

        SDL_DrawGPUPrimitives(render, draw->vertexCount, 1, draw->firstVertex, 0);
    }

    SDL_EndGPURenderPass(render);
}

// Clears a depth target that nothing has written yet, in a render pass of
// its own, before a copy into part of it
static void ClearNewDepth(SDL_GPUCommandBuffer *commands, const GfxPass *pass) {
    GfxPass clear = *pass;
    SDL_GPURenderPass *render;

    clear.clearsDepth = false;
    clear.drawCount = 0;
    render = BeginPass(commands, &clear);
    if (render == NULL) {
        PcFatalError("Can't begin a render pass: %s", SDL_GetError());
    }

    SDL_EndGPURenderPass(render);
}

// Copies the pass's pixels into its target, or into its depth from a depth
// target, at the targets' scale, in one copy pass. Vulkan copies part of a
// depth target or a multisampled one; Direct3D 12 promises only whole
// ones, and Metal is unconfirmed.
static void CopyPassPixels(
    SDL_GPUCommandBuffer *commands,
    const GfxFrame *frame,
    const GfxPass *pass
) {
    SDL_GPUCopyPass *copy;
    uint32_t i;

    SDL_assert(!pass->target->isDepth && !(pass->copiesDepth && pass->clearsDepth));
    if (pass->copiesDepth && pass->depth->needsClear) {
        ClearNewDepth(commands, pass);
    }

    copy = SDL_BeginGPUCopyPass(commands);
    for (i = pass->firstCopy; i < pass->firstCopy + pass->copyCount; i++) {
        const GfxCopy *pixels = &frame->copies[i];
        GfxTarget *destination = pixels->source->isDepth ? pass->depth : pass->target;

        SDL_assert(destination != NULL && destination != pixels->source);
        SDL_assert(pixels->sourceX + pixels->width <= pixels->source->width);
        SDL_assert(pixels->sourceY + pixels->height <= pixels->source->height);
        SDL_assert(pixels->x + pixels->width <= destination->width);
        SDL_assert(pixels->y + pixels->height <= destination->height);
        if (destination->isDepth) {
            CopyPixels(
                copy,
                pixels->source,
                pixels->source->texture,
                pixels->sourceX,
                pixels->sourceY,
                destination,
                destination->texture,
                pixels->x,
                pixels->y,
                pixels->width,
                pixels->height
            );
        }
        else {
            CopyColorPixels(
                copy,
                pixels->source,
                pixels->sourceX,
                pixels->sourceY,
                destination,
                pixels->x,
                pixels->y,
                pixels->width,
                pixels->height
            );
        }
    }

    SDL_EndGPUCopyPass(copy);
}

void BackendExecuteFrame(const GfxFrame *frame) {
    SDL_GPUCommandBuffer *commands;
    FrameConstants constants;
    uint32_t i;

    if (frame->passCount == 0 && frame->uploadCount == 0) {
        return;
    }

    commands = AcquireCommandBuffer();
    UploadFrame(commands, frame);
    f_Gpu.noiseSeed++;
    constants.noiseSeed = f_Gpu.noiseSeed;
    constants.coversSamples = f_Gpu.sampleCount != SDL_GPU_SAMPLECOUNT_1;
    SDL_PushGPUFragmentUniformData(commands, 0, &constants, sizeof(constants));
    {
        // Draws that sample no target never read where one lies
        TargetPlacement noPlacement;

        SDL_zero(noPlacement);
        SDL_PushGPUFragmentUniformData(commands, 1, &noPlacement, sizeof(noPlacement));
    }
    for (i = 0; i < frame->passCount; i++) {
        const GfxPass *pass = &frame->passes[i];

        // A pass's copies come before its draws
        if (pass->copyCount != 0) {
            CopyPassPixels(commands, frame, pass);
        }

        if (pass->drawCount != 0 || pass->clearsDepth) {
            DrawPass(commands, frame, pass);
        }
    }

    SubmitFrame(commands);
}

// The staging texture, at least as big as the N64's image
static SDL_GPUTexture *UseStaging(uint32_t width, uint32_t height) {
    if (f_Gpu.staging == NULL || f_Gpu.stagingWidth < width || f_Gpu.stagingHeight < height) {
        SDL_ReleaseGPUTexture(f_Gpu.device, f_Gpu.staging);
        f_Gpu.stagingWidth = SDL_max(width, f_Gpu.stagingWidth);
        f_Gpu.stagingHeight = SDL_max(height, f_Gpu.stagingHeight);
        f_Gpu.staging = CreateTexture(
            COLOR_FORMAT,
            SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
            f_Gpu.stagingWidth,
            f_Gpu.stagingHeight,
            1,
            SDL_GPU_SAMPLECOUNT_1
        );
    }

    return f_Gpu.staging;
}

static void BlitTexture(
    SDL_GPUCommandBuffer *commands,
    SDL_GPUTexture *source,
    uint32_t sourceLeft,
    uint32_t sourceWidth,
    uint32_t sourceHeight,
    SDL_GPUTexture *destination,
    uint32_t destinationLeft,
    uint32_t destinationTop,
    uint32_t destinationWidth,
    uint32_t destinationHeight,
    SDL_GPUFilter filter
) {
    SDL_GPUBlitInfo blit;

    SDL_zero(blit);
    blit.source.texture = source;
    blit.source.x = sourceLeft;
    blit.source.w = sourceWidth;
    blit.source.h = sourceHeight;
    blit.destination.texture = destination;
    blit.destination.x = destinationLeft;
    blit.destination.y = destinationTop;
    blit.destination.w = destinationWidth;
    blit.destination.h = destinationHeight;
    blit.load_op = SDL_GPU_LOADOP_LOAD;
    blit.filter = filter;
    SDL_BlitGPUTexture(commands, &blit);
}

// Downloads width by height pixels from the texture's top left, after the
// commands, which it submits, and waits for them
static void DownloadTexture(
    SDL_GPUCommandBuffer *commands,
    SDL_GPUTexture *source,
    uint32_t width,
    uint32_t height,
    uint32_t *rgba
) {
    uint32_t byteCount = width * height * (uint32_t)sizeof(uint32_t);
    SDL_GPUTextureRegion region;
    SDL_GPUTextureTransferInfo destination;
    SDL_GPUCopyPass *copy;
    SDL_GPUFence *fence;
    const uint8_t *mapped;

    ReserveTransfer(&f_Gpu.pixelDownload, byteCount, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
    SDL_zero(region);
    region.texture = source;
    region.w = width;
    region.h = height;
    region.d = 1;
    SDL_zero(destination);
    destination.transfer_buffer = f_Gpu.pixelDownload.buffer;
    destination.pixels_per_row = width;
    destination.rows_per_layer = height;
    copy = SDL_BeginGPUCopyPass(commands);
    SDL_DownloadFromGPUTexture(copy, &region, &destination);
    SDL_EndGPUCopyPass(copy);

    fence = SubmitGpuCommandsWithFence(commands);
    if (fence == NULL) {
        PcFatalError("Can't submit a read of a target: %s", SDL_GetError());
    }

    SDL_WaitForGPUFences(f_Gpu.device, true, &fence, 1);
    SDL_ReleaseGPUFence(f_Gpu.device, fence);
    mapped = SDL_MapGPUTransferBuffer(f_Gpu.device, f_Gpu.pixelDownload.buffer, false);
    if (mapped == NULL) {
        PcFatalError("Can't map the download buffer: %s", SDL_GetError());
    }

    SDL_memcpy(rgba, mapped, byteCount);
    SDL_UnmapGPUTransferBuffer(f_Gpu.device, f_Gpu.pixelDownload.buffer);
}

void BackendReadTarget(GfxTarget *target, uint32_t width, uint32_t height, uint32_t *rgba) {
    SDL_GPUCommandBuffer *commands = AcquireCommandBuffer();
    SDL_GPUTexture *source = target->resolved;

    SDL_assert(!target->isDepth);
    if (f_Gpu.renderHeight != N64_LINES) {
        // Down to the N64's pixels, each the average of those it covers
        source = UseStaging(width, height);
        BlitTexture(
            commands,
            target->resolved,
            target->margin,
            ToTarget(width),
            ToTarget(height),
            source,
            0,
            0,
            width,
            height,
            SDL_GPU_FILTER_LINEAR
        );
    }

    DownloadTexture(commands, source, width, height, rgba);
}

void GpuReadRenderedTarget(GfxTarget *target, uint32_t height, uint32_t *rgba) {
    SDL_assert(!target->isDepth);
    DownloadTexture(AcquireCommandBuffer(), target->resolved, target->pixelWidth, ToTarget(height), rgba);
}

// Draws the staging texture's top rows into a multisampled target, each of
// the N64's pixels a square of the target's, and resolves the target
static void DrawStagingIntoTarget(
    SDL_GPUCommandBuffer *commands,
    GfxTarget *target,
    uint32_t width,
    uint32_t firstRow,
    uint32_t rowCount
) {
    SDL_GPUColorTargetInfo color;
    SDL_GPUViewport viewport;
    SDL_GPUTextureSamplerBinding staging = {f_Gpu.staging, f_Gpu.atlasSampler};
    WritePlacement placement;
    SDL_GPURenderPass *render;

    SDL_zero(color);
    color.texture = target->texture;
    color.load_op = SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_RESOLVE_AND_STORE;
    color.resolve_texture = target->resolved;
    SDL_zero(placement);
    placement.firstRow = firstRow;
    placement.renderHeight = f_Gpu.renderHeight;
    placement.margin = target->margin;
    SDL_PushGPUFragmentUniformData(commands, 0, &placement, sizeof(placement));
    render = SDL_BeginGPURenderPass(commands, &color, 1, NULL);
    if (render == NULL) {
        PcFatalError("Can't begin a render pass: %s", SDL_GetError());
    }

    SDL_zero(viewport);
    viewport.x = (float)target->margin;
    viewport.y = (float)ToTarget(firstRow);
    viewport.w = (float)ToTarget(width);
    viewport.h = (float)TargetSpan(firstRow, rowCount);
    viewport.max_depth = 1.0f;
    SDL_BindGPUGraphicsPipeline(render, f_Gpu.writePipeline);
    SDL_SetGPUViewport(render, &viewport);
    SDL_BindGPUFragmentSamplers(render, 0, &staging, 1);
    SDL_DrawGPUPrimitives(render, 3, 1, 0, 0);
    SDL_EndGPURenderPass(render);
}

void BackendWriteTarget(
    GfxTarget *target,
    uint32_t width,
    uint32_t firstRow,
    uint32_t rowCount,
    const uint32_t *rgba
) {
    uint32_t byteCount = width * rowCount * (uint32_t)sizeof(uint32_t);
    uint32_t destinationRow = firstRow;
    SDL_GPUCommandBuffer *commands = AcquireCommandBuffer();
    SDL_GPUTexture *destinationTexture = target->texture;
    SDL_GPUTextureTransferInfo source;
    SDL_GPUTextureRegion destination;
    SDL_GPUCopyPass *copy;
    void *mapped;

    SDL_assert(!target->isDepth);
    ReserveTransfer(&f_Gpu.pixelUpload, byteCount, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD);
    mapped = SDL_MapGPUTransferBuffer(f_Gpu.device, f_Gpu.pixelUpload.buffer, true);
    if (mapped == NULL) {
        PcFatalError("Can't map the pixel upload buffer: %s", SDL_GetError());
    }

    SDL_memcpy(mapped, rgba, byteCount);
    SDL_UnmapGPUTransferBuffer(f_Gpu.device, f_Gpu.pixelUpload.buffer);

    // Only a blit or a draw scales, and only a draw reaches samples
    if (f_Gpu.renderHeight != N64_LINES || IsMultisampled(target)) {
        destinationTexture = UseStaging(width, rowCount);
        destinationRow = 0;
    }

    SDL_zero(source);
    source.transfer_buffer = f_Gpu.pixelUpload.buffer;
    source.pixels_per_row = width;
    source.rows_per_layer = rowCount;
    SDL_zero(destination);
    destination.texture = destinationTexture;
    destination.y = destinationRow;
    destination.w = width;
    destination.h = rowCount;
    destination.d = 1;
    copy = SDL_BeginGPUCopyPass(commands);
    SDL_UploadToGPUTexture(copy, &source, &destination, false);
    SDL_EndGPUCopyPass(copy);

    if (IsMultisampled(target)) {
        DrawStagingIntoTarget(commands, target, width, firstRow, rowCount);
    }
    else if (f_Gpu.renderHeight != N64_LINES) {
        // Each of the N64's pixels becomes a block of the target's
        BlitTexture(
            commands,
            destinationTexture,
            0,
            width,
            rowCount,
            target->texture,
            target->margin,
            ToTarget(firstRow),
            ToTarget(width),
            TargetSpan(firstRow, rowCount),
            SDL_GPU_FILTER_NEAREST
        );
    }

    Submit(commands);
}
