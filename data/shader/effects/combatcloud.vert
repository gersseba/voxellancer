#version 330

// A field of loose cubes without cube geometry: the vertex number picks one of the 36 corners.
in vec4 instancePlace;     // centre and edge length
in vec4 instanceColor;
uniform mat4 viewProjection;
uniform vec3 eye;
uniform float wrap;        // 0, or the edge of a box of cubes that repeats all around the eye
uniform vec2 nearFade;     // cubes vanish between these distances from the eye
uniform float shading;     // how much darker the sides and the underside are
uniform vec3 flashColor;
uniform vec4 flashes[4];   // position, brightness
uniform float flashReach[4];
flat out vec4 f_color;
flat out float f_flash;

void main() {
    vec3 place = instancePlace.xyz;
    if (wrap > 0.0) place = eye + mod(place - eye + wrap * 0.5, wrap) - wrap * 0.5;
    float away = distance(place, eye);
    float alpha = instanceColor.a * smoothstep(nearFade.x, nearFade.y, away);
    if (wrap > 0.0) alpha *= 1.0 - smoothstep(wrap * 0.35, wrap * 0.5, away);

    int face = gl_VertexID / 6;
    const vec2 corners[6] = vec2[6](vec2(-0.5, -0.5), vec2(0.5, -0.5), vec2(-0.5, 0.5), vec2(-0.5, 0.5), vec2(0.5, -0.5), vec2(0.5, 0.5));
    vec2 corner = corners[gl_VertexID % 6];
    float side = face % 2 == 0 ? 0.5 : -0.5;
    vec3 at = face < 2 ? vec3(corner.x, side, corner.y) : face < 4 ? vec3(side, corner.x, corner.y) : vec3(corner.x, corner.y, side);
    vec3 normal = face < 2 ? vec3(0.0, 2.0 * side, 0.0) : face < 4 ? vec3(2.0 * side, 0.0, 0.0) : vec3(0.0, 0.0, 2.0 * side);
    // Only the faces turned to the eye, so that one cube does not cover itself twice.
    vec3 world = place + at * instancePlace.w;
    if (alpha < 0.004 || dot(normal, eye - (place + normal * 0.5 * instancePlace.w)) <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
        f_color = vec4(0.0);
        f_flash = 0.0;
        return;
    }

    float flash = 0.0;
    for (int i = 0; i < 4; ++i) {
        float reach = distance(place, flashes[i].xyz) / max(flashReach[i], 1.0);
        flash += flashes[i].w * exp(-reach * reach * 3.0);
    }
    flash = clamp(flash, 0.0, 1.0);
    vec3 color = mix(instanceColor.rgb, flashColor, flash);
    color *= 1.0 - shading * (face == 0 ? 0.0 : face == 1 ? 1.0 : face < 4 ? 0.35 : 0.6);
    gl_Position = viewProjection * vec4(world, 1.0);
    f_color = vec4(color, min(1.0, alpha * (1.0 + 2.0 * flash)));
    f_flash = flash;
}
