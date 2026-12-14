#version 330

in vec3 position;
in vec4 color;
uniform mat4 viewProjection;
out vec4 f_color;
out vec3 f_position;

void main() {
    gl_Position = viewProjection * vec4(position,1);
    f_color = color;
    f_position = position;
}
