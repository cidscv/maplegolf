#version 450

// The N64's pixels, from the staging texture, written to a scaled target:
// each of the target's pixels takes the one of the N64's that it lies in,
// as the backend's ToTarget rounds the N64's pixel edges to the target's,
// and every sample of a pixel takes its color.

layout(set = 2, binding = 0) uniform sampler2D staging;

layout(set = 3, binding = 0, std140) uniform Placement {
    // The first of the N64's rows written, the target's pixels for the
    // N64's 240 lines, and the target's pixels left of the N64's
    uvec4 placement;
};

layout(location = 0) out vec4 outColor;

// The N64's pixel that holds the target's pixel: the last whose left edge,
// as ToTarget rounds it, lies at or before it
uint N64Pixel(uint pixel, uint renderHeight) {
    return ((pixel * 240u) + 120u + renderHeight - 1u) / renderHeight - 1u;
}

void main() {
    uvec2 pixel = uvec2(gl_FragCoord.xy);
    uint renderHeight = placement.y;

    outColor = texelFetch(
        staging,
        ivec2(
            N64Pixel(pixel.x - placement.z, renderHeight),
            N64Pixel(pixel.y, renderHeight) - placement.x
        ),
        0
    );
}
