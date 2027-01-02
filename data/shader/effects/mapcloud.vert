#version 330

// One small voxel per cell of a grid that lies over the cloud, without any vertex data: the
// instance is the cell, the vertex one of the 12 corners of its two visible faces.
uniform mat4 viewProjection;
uniform vec3 center;
uniform float radius;      // scene units
uniform float extent;      // the same in map units
uniform float strength;
uniform float opacity;     // of this layer
uniform float seed;
uniform float time;
uniform float cell;        // voxel size in map units
uniform ivec2 first;       // the grid cell of instance 0
uniform int columns;
uniform vec3 colors[3];
uniform vec4 flashes[4];   // position, brightness, reach
flat out vec4 v_color;
flat out float v_flash;

float hash(vec2 p) {
    vec3 q = fract(vec3(p.xyx) * 0.1031);
    q += dot(q, q.yzx + 33.33);
    return fract((q.x + q.y) * q.z);
}

float slope(vec2 corner, vec2 offset) {
    float angle = hash(corner) * 6.2831853;
    return dot(vec2(cos(angle), sin(angle)), offset);
}

// Gradient noise: plain value noise shows its square cells as straight edges in the clouds.
float noise(vec2 p) {
    vec2 corner = floor(p), f = fract(p);
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0), e = vec2(1.0, 0.0);
    float n = mix(mix(slope(corner, f), slope(corner + e.xy, f - e.xy), u.x),
                  mix(slope(corner + e.yx, f - e.yx), slope(corner + e.xx, f - e.xx), u.x), u.y);
    return clamp(0.5 + n * 0.95, 0.0, 1.0);
}

float fbm(vec2 p) {
    float sum = 0.0, weight = 0.5;
    for (int i = 0; i < 5; ++i) {
        sum += weight * noise(p);
        p = mat2(1.6, 1.2, -1.2, 1.6) * p + 7.3;
        weight *= 0.5;
    }
    return sum;
}

void main() {
    ivec2 index = first + ivec2(gl_InstanceID % columns, gl_InstanceID / columns);
    vec2 local = (vec2(index) + 0.5) * cell / extent;   // in radii from the centre
    float r = length(local);
    gl_Position = vec4(2.0, 2.0, 2.0, 1.0);             // outside the view: no voxel here
    v_color = vec4(0.0);
    v_flash = 0.0;
    if (r > 1.25) return;

    vec2 p = local * extent * 3.2 + seed;
    vec2 drift = vec2(time * 0.012, -time * 0.008);
    vec2 warp = vec2(fbm(p + drift), fbm(p + 5.2 - drift));
    // A ragged outline instead of a disc.
    float edge = 1.0 - smoothstep(0.55, 1.1, r + (warp.x - 0.5) * 0.9);
    edge *= 1.0 - smoothstep(1.0, 1.25, r);
    float body = fbm(p + warp * 1.8);
    float density = edge * smoothstep(0.25, 0.75, body);
    float grain = hash(vec2(index) + seed);
    // The thinner the cloud, the smaller its voxels.
    float size = smoothstep(0.0, 0.45, density + (grain - 0.5) * 0.08);
    if (size < 0.1) return;

    // Every voxel takes one of a few shades around the colour the cloud has here.
    float detail = fbm(p * 2.3 - warp);
    float shade = floor(grain * 5.0) / 4.0 - 0.5;
    vec3 color = mix(colors[0], colors[1], smoothstep(0.3, 0.7, body + shade * 0.22));
    color = mix(color, colors[2], smoothstep(0.5, 0.8, detail + shade * 0.24) * 0.6);
    color *= 1.0 + shade * 0.4;

    float flash = 0.0;
    for (int i = 0; i < 4; ++i) {
        float away = length(local - flashes[i].xy) / max(flashes[i].w, 0.001);
        flash += flashes[i].z * exp(-away * away * 3.0);
    }
    flash = clamp(flash * edge * (0.25 + 0.75 * smoothstep(0.2, 0.7, body)), 0.0, 1.0);
    color = mix(color, mix(colors[2], vec3(0.85, 0.92, 1.0), 0.6), flash);

    // A cube seen from above and a little from the front: its top, and a darker strip of its front.
    const vec2 corners[6] = vec2[6](vec2(-0.5, -0.5), vec2(0.5, -0.5), vec2(-0.5, 0.5), vec2(-0.5, 0.5), vec2(0.5, -0.5), vec2(0.5, 0.5));
    const float Front = 0.3;
    bool top = gl_VertexID < 6;
    vec2 corner = corners[gl_VertexID % 6];
    vec2 at = vec2(corner.x, top ? corner.y : 0.5 + (corner.y + 0.5) * Front);
    // Loose voxels of different sizes, not a wall: each floats somewhere around its cell.
    vec2 stray = vec2(hash(vec2(index) + 17.0 + seed), hash(vec2(index) + 43.0 + seed)) - 0.5;
    float side = mix(0.35, 0.95, size) * mix(0.7, 1.25, hash(vec2(index) + 71.0 + seed));
    at = (local + (at * side + stray * 0.9) * cell / extent) * radius;
    gl_Position = viewProjection * vec4(center + vec3(at.x, 0.0, at.y), 1.0);
    // Thin enough to let the stars through.
    v_color = vec4(color * (top ? 1.0 : 0.6), clamp(strength * (0.2 + 0.95 * density) + flash * 0.55, 0.0, 0.9) * opacity);
    v_flash = flash;
}
