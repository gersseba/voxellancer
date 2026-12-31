#version 330

layout(location = 0) out vec4 fragColor;
layout(location = 1) out vec4 normalz;
layout(location = 2) out vec4 emissiveness;

flat in vec3 f_normal;
in vec3 f_color;
in float f_emissiveness;
in vec3 f_modelposition;
in vec3 f_worldposition;

uniform float fade;
uniform int mapLit;

// Screen-door transparency: the deferred buffers cannot blend, so a faded cluster is dithered.
const float bayer[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);


vec4 voxelFragmentColor(vec3 color, float emissiveness, vec3 normal, vec3 positionInVoxel);
vec4 voxelFragmentColorLit(vec3 color, float emissiveness, vec3 normal, vec3 positionInVoxel, vec3 worldPosition);
vec4 voxelFragmentEmissiveness(vec3 color, float emissiveness);
vec4 voxelFragmenNormalZ(vec3 normal);


void main() {
    if (fade < 1.0) {
        ivec2 pixel = ivec2(gl_FragCoord.xy) & 3;
        if (fade <= (bayer[pixel.y * 4 + pixel.x] + 0.5) / 16.0) discard;
    }
    fragColor = mapLit != 0
        ? voxelFragmentColorLit(f_color, f_emissiveness, f_normal, f_modelposition, f_worldposition)
        : voxelFragmentColor(f_color, f_emissiveness, f_normal, f_modelposition);
    emissiveness = voxelFragmentEmissiveness(f_color, f_emissiveness);
    normalz = voxelFragmenNormalZ(f_normal);
}

