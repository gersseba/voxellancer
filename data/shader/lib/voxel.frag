uniform float withBorder;
uniform vec3 lightdir;
// Combat: light from the side away from lightdir, and a lift for dark paint (0 = none).
uniform float fillLight;

// Lit scenes (the campaign map): a sun, an ambient colour and a few point lamps replace lightdir.
const int MaxLamps = 24;
uniform vec3 sunPosition;
uniform vec3 sunColor;
uniform float sunElevation;
uniform vec3 mapAmbient;
uniform int lampCount;
uniform vec4 lampPosition[MaxLamps];   // xyz, and the radius the lamp reaches
uniform vec3 lampColor[MaxLamps];
// Round bodies are shaded as spheres around clusterCenter instead of as cubes.
uniform vec3 clusterCenter;
uniform float roundness;

const float borderWidth = 0.10;
const float borderDarkness = 0.2;
const float ambient = 0.3;

vec4 voxelFragmentColor(vec3 color, float emissiveness, vec3 normal, vec3 positionInVoxel) {
    // modelposition is between -0.5 and 0.5
    vec3 absPositionInModel = abs(positionInVoxel);

    // get 2nd greatest component, sorting in glsl :D
    float borderDistance = min(max(absPositionInModel.x, absPositionInModel.y),
                               min(max(absPositionInModel.y, absPositionInModel.z),
                                   max(absPositionInModel.x, absPositionInModel.z))) * 2.0;

    float border = smoothstep(1.0 - borderWidth, 1.0 - borderWidth + 0.01, borderDistance) * borderDarkness;

    vec3 n_normal = normalize(normal);
    float diffuse = dot(n_normal, lightdir);
    diffuse = max(0.0, diffuse) + ambient;

    vec3 lit = color * diffuse;
    if (fillLight > 0.0) {
        float back = max(0.0, -dot(n_normal, lightdir));
        vec3 cool = vec3(0.75, 0.9, 1.15);
        float darkness = 1.0 - smoothstep(0.0, 0.5, max(color.r, max(color.g, color.b)));
        lit += fillLight * cool * (color * (0.35 + back) + vec3(0.16 * darkness * (0.4 + diffuse)));
    }

    return vec4(min(lit, vec3(1.0)) - vec3(border * float(withBorder)), 1.0);
}

vec3 mapLight(vec3 normal, vec3 position) {
    vec3 light = mapAmbient;

    // The sun lights from its horizontal direction at a fixed height, so that tops are lit too.
    vec2 toSun = sunPosition.xz - position.xz;
    float sunDistance = length(toSun);
    vec2 sunDirection = sunDistance > 1e-3 ? toSun / sunDistance : vec2(0.0);
    vec3 sunDir = vec3(sunDirection.x * cos(sunElevation), sin(sunElevation), sunDirection.y * cos(sunElevation));
    light += sunColor * max(dot(normal, sunDir), 0.0);

    for (int i = 0; i < lampCount; ++i) {
        vec3 toLamp = lampPosition[i].xyz - position;
        float distance = length(toLamp);
        float reach = clamp(1.0 - distance / lampPosition[i].w, 0.0, 1.0);
        // A little wrap so a lamp also glows on surfaces that only just face away from it.
        float facing = clamp((dot(normal, toLamp / max(distance, 1e-3)) + 0.25) / 1.25, 0.0, 1.0);
        light += lampColor[i] * facing * reach * reach;
    }
    return light;
}

vec4 voxelFragmentColorLit(vec3 color, float emissiveness, vec3 normal, vec3 positionInVoxel, vec3 worldPosition) {
    vec3 absPositionInModel = abs(positionInVoxel);
    float borderDistance = min(max(absPositionInModel.x, absPositionInModel.y),
                               min(max(absPositionInModel.y, absPositionInModel.z),
                                   max(absPositionInModel.x, absPositionInModel.z))) * 2.0;
    float border = smoothstep(1.0 - borderWidth, 1.0 - borderWidth + 0.01, borderDistance) * borderDarkness;

    vec3 shape = normalize(normal);
    vec3 radial = worldPosition - clusterCenter;
    float radialLength = length(radial);
    if (roundness > 0.0 && radialLength > 1e-3) shape = normalize(mix(shape, radial / radialLength, roundness));

    // Glowing things (the sun, jump points) shine by themselves.
    vec3 light = mix(mapLight(shape, worldPosition), vec3(1.0), clamp(emissiveness, 0.0, 1.0));
    return vec4(min(color * light, vec3(1.0)) - vec3(border * float(withBorder)), 1.0);
}

vec4 voxelFragmentEmissiveness(vec3 color, float emissiveness) {
    return vec4(color.xyz * emissiveness, 1.0);
}

vec4 voxelFragmenNormalZ(vec3 normal) {
    vec3 n_normal = normalize(normal);
    return vec4((n_normal + 1.0) / 2.0, gl_FragCoord.z);
}


