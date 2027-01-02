#version 330

flat in vec4 f_color;
flat in float f_flash;
layout(location = 0) out vec4 fragColor;
layout(location = 1) out vec4 normalz;
layout(location = 2) out vec4 emissiveness;

void main() {
    fragColor = f_color;
    normalz = vec4(0.0);
    emissiveness = vec4(f_color.rgb * 0.4 * f_flash, f_color.a);
}
