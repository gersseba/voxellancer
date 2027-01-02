#version 330

flat in vec4 v_color;
flat in float v_flash;
layout(location = 0) out vec4 fragColor;
layout(location = 1) out vec4 normalz;
layout(location = 2) out vec4 emissiveness;

void main() {
    fragColor = v_color;
    normalz = vec4(0.0);
    emissiveness = vec4(v_color.rgb * 0.35 * v_flash, v_color.a);
}
