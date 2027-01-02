#version 330

in vec4 f_color;
in vec3 f_position;
layout(location = 0) out vec4 fragColor;
layout(location = 1) out vec4 normalz;
layout(location = 2) out vec4 emissiveness;

void main() {
    vec3 c = cross(dFdx(f_position),dFdy(f_position));
    vec3 n = dot(c,c) > 0.0 ? normalize(c) : vec3(0,0,1);
    float shade = 0.7 + 0.3 * abs(dot(n,normalize(vec3(1,2,3))));
    fragColor = vec4(f_color.rgb * shade,f_color.a);
    normalz = vec4(0);
    // Solid boxes (shots, flashes) glow, faint ones (idle shield cells) hardly do.
    emissiveness = vec4(f_color.rgb * mix(0.3,0.55,f_color.a * f_color.a),f_color.a);
}
