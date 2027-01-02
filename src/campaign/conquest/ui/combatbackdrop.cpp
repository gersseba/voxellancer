#include "combatbackdrop.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include <GL/glew.h>
#include <glow/Buffer.h>
#include <glow/Program.h>
#include <glow/VertexArrayObject.h>
#include <glow/VertexAttributeBinding.h>
#include <glow/logging.h>

#include "camera/camera.h"
#include "campaign/conquest/conquestenvironment.h"
#include "conquestmodels.h"
#include "display/rendering/shaderloader.h"
#include "procedural/covergenerator.h"
#include "voxel/voxel.h"
#include "voxel/voxelcluster.h"
#include "voxel/voxelrenderer.h"

namespace conquest {

namespace {
    constexpr float TwoPi = 6.2831853f;
    // The middle between the two fleets, where the clouds are centred.
    const glm::vec3 Heart(0.0f, 0.0f, -260.0f);
    // The clouds: small cubes as far as the fight may spread, then large ones to the horizon.
    constexpr float NearCell = 32.0f, NearReach = 950.0f, NearHeight = 480.0f;
    constexpr float FarCell = 120.0f, FarReach = 3200.0f, FarHeight = 1500.0f;
    // Grains fill a box of this size that moves with the eye.
    constexpr float DustBox = 520.0f;
    constexpr int DustGrains = 1400, DriftPieces = 90;
    // The distance follows the eye by this share, so that nobody gets there.
    constexpr float BodyFollow = 0.9f, DriftFollow = 0.5f;
    constexpr float DriftNear = 1300.0f, DriftFar = 3400.0f;

    using procedural::CoverRandom;

    float hash(glm::ivec3 p, std::uint32_t seed) {
        const auto value = models::hash(std::uint32_t(p.x) * 73856093u ^ std::uint32_t(p.y) * 19349663u ^ std::uint32_t(p.z) * 83492791u ^ seed);
        return float(value & 0xffffff) / float(0x1000000);
    }

    // Smooth noise in 0..1, a feature per unit.
    float noise(glm::vec3 p, std::uint32_t seed) {
        const glm::vec3 corner = glm::floor(p), f = p - corner, u = f * f * (3.0f - 2.0f * f);
        const glm::ivec3 c(corner);
        float sum = 0;
        for (int i = 0; i < 8; ++i) {
            const glm::ivec3 o(i & 1, (i >> 1) & 1, i >> 2);
            sum += hash(c + o, seed) * (o.x ? u.x : 1 - u.x) * (o.y ? u.y : 1 - u.y) * (o.z ? u.z : 1 - u.z);
        }
        return sum;
    }

    float billows(glm::vec3 p, std::uint32_t seed) {
        float sum = 0, weight = 0.55f;
        for (std::uint32_t i = 0; i < 4; ++i) {
            sum += weight * noise(p, seed + i);
            // Turned a little each time, so that the lattice does not show.
            p = glm::vec3(1.6f * p.x + 1.2f * p.z, 2.0f * p.y + 0.3f * p.x, -1.2f * p.x + 1.6f * p.z) + 7.3f;
            weight *= 0.5f;
        }
        return sum;
    }

    void cloudLayer(std::vector<CombatBackdrop::Cube>& cubes, const CombatEnvironment& environment, float cell, float inner,
        float reach, float height, float billow) {
        const auto& cloud = environment.cloud;
        const auto seed = static_cast<std::uint32_t>(environment.seed * 2654435761u + 17u);
        struct Sample { glm::ivec3 cell; glm::vec3 place; float value; };
        std::vector<Sample> samples;
        const glm::ivec3 half(int(reach / cell), int(height / cell), int(reach / cell));
        for (int x = -half.x; x <= half.x; ++x)
            for (int y = -half.y; y <= half.y; ++y)
                for (int z = -half.z; z <= half.z; ++z) {
                    const glm::vec3 local = glm::vec3(x, y, z) * cell;
                    // Leaves out the layer of smaller cubes inside.
                    if (inner > 0 && glm::length(local * glm::vec3(1, NearReach / NearHeight, 1)) < inner) continue;
                    if (glm::length(local / glm::vec3(reach, height, reach)) > 1.0f) continue;
                    const auto p = local / (billow * cloud.scale);
                    const glm::vec3 warp(noise(p * 1.3f, seed + 31), noise(p * 1.3f, seed + 37), noise(p * 1.3f, seed + 41));
                    samples.push_back({{x, y, z}, local, billows(p + warp * 1.1f, seed)});
                }
        const auto count = static_cast<std::size_t>(float(samples.size()) * std::clamp(cloud.density, 0.0f, 1.0f));
        if (count == 0) return;
        // The thickest places, as many as the density asks for: it is the share of space that is filled.
        const auto thicker = [](const Sample& a, const Sample& b) { return a.value > b.value; };
        if (count < samples.size()) std::nth_element(samples.begin(), samples.begin() + std::ptrdiff_t(count) - 1, samples.end(), thicker);
        const float rim = samples[count - 1].value;
        float core = rim;
        for (std::size_t i = 0; i < count; ++i) core = std::max(core, samples[i].value);
        for (std::size_t i = 0; i < count; ++i) {
            const auto& sample = samples[i];
            const float depth = std::clamp((sample.value - rim) / std::max((core - rim) * 0.7f, 1e-4f), 0.0f, 1.0f);
            const float grain = hash(sample.cell, seed + 101);
            const glm::vec3 stray = glm::vec3(hash(sample.cell, seed + 103), hash(sample.cell, seed + 107), hash(sample.cell, seed + 109)) - 0.5f;
            // Dark wisps outside, the main colour inside and bright cores, each cube in its own shade.
            const float tone = std::clamp(depth + (grain - 0.5f) * 0.35f, 0.0f, 1.0f);
            auto color = tone < 0.5f ? glm::mix(cloud.colors[0], cloud.colors[1], tone * 2.0f)
                : glm::mix(cloud.colors[1], cloud.colors[2], (tone - 0.5f) * 1.4f);
            color *= 0.8f + 0.4f * grain;
            // The thinner the cloud, the smaller its cubes; it ends in wisps and not at an edge.
            const float size = cell * (0.35f + 0.75f * std::sqrt(depth)) * (0.75f + 0.5f * hash(sample.cell, seed + 113));
            const float outward = glm::length(sample.place / glm::vec3(reach, height, reach));
            const float fade = inner > 0 ? 1.0f - std::clamp((outward - 0.75f) * 4.0f, 0.0f, 1.0f) : 1.0f;
            const float alpha = cloud.opacity * (0.45f + 0.55f * depth) * fade;
            if (alpha < 0.004f) continue;
            cubes.push_back({glm::vec4(Heart + sample.place + stray * cell * 0.9f, size), glm::vec4(glm::min(color, glm::vec3(1)), alpha)});
        }
    }

    // A model around its centre with the radius it has in cells.
    std::pair<std::unique_ptr<VoxelCluster>, float> clusterOf(const models::Cells& cells, float emissiveness = 0.0f) {
        auto cluster = std::make_unique<VoxelCluster>(1.0f);
        glm::vec3 low(1e9f), high(-1e9f);
        for (const auto& voxel : cells.voxels) {
            low = glm::min(low, glm::vec3(voxel.first));
            high = glm::max(high, glm::vec3(voxel.first));
            cluster->addVoxel(new Voxel(voxel.first, voxel.second, 1.0f, 100.0f, emissiveness));
        }
        const auto center = (low + high) * 0.5f;
        float radius = 0.5f;
        for (const auto& voxel : cells.voxels) radius = std::max(radius, glm::distance(glm::vec3(voxel.first), center));
        cluster->transform().setCenter(center);
        return {std::move(cluster), radius};
    }
}

CombatBackdrop::CombatBackdrop() : m_random(std::random_device{}()) {}
CombatBackdrop::~CombatBackdrop() = default;

std::vector<CombatBackdrop::Cube> CombatBackdrop::cloudCubes(const CombatEnvironment& environment) {
    std::vector<Cube> cubes;
    if (environment.cloud.density <= 0 || environment.cloud.opacity <= 0) return cubes;
    cloudLayer(cubes, environment, FarCell, NearReach, FarReach, FarHeight, 900.0f);
    cloudLayer(cubes, environment, NearCell, 0.0f, NearReach, NearHeight, 330.0f);
    return cubes;
}

std::vector<CombatBackdrop::Cube> CombatBackdrop::dustCubes(const CombatEnvironment& environment) {
    std::vector<Cube> cubes(static_cast<std::size_t>(DustGrains * environment.debris.dust));
    CoverRandom random(environment.seed + 29);
    for (auto& cube : cubes) {
        const glm::vec3 place(random.unit(), random.unit(), random.unit());
        // Many specks and a few larger chips.
        const float size = 0.25f + 1.1f * std::pow(random.unit(), 4.0f);
        cube = {glm::vec4(place * DustBox, size), glm::vec4(environment.debris.dustColor * random.range(0.45f, 1.0f), 0.85f)};
    }
    return cubes;
}

void CombatBackdrop::setEnvironment(const std::vector<std::uint8_t>& bytes) {
    if (bytes == m_bytes) return;
    m_bytes = bytes;
    m_environment = CombatEnvironment();
    if (!bytes.empty()) {
        try {
            m_environment = decodeEnvironment(bytes);
        } catch (const std::runtime_error&) {
            glow::warning("The surroundings of the fight are unreadable and not shown.");
        }
    }
    m_strikes.clear();
    m_bolts.clear();
    m_nextStrike = 2.0f;
    buildBodies();
    buildDrift();
    m_cloud.cubes = cloudCubes(m_environment);
    m_dust.cubes = dustCubes(m_environment);
    m_cloud.dirty = m_dust.dirty = true;
    m_sortedFrom = glm::vec3(1e9f);
}

void CombatBackdrop::buildBodies() {
    using Kind = CombatEnvironment::BodyKind;
    m_bodies.clear();
    for (const auto& body : m_environment.bodies) {
        // As many voxels as it takes to look round at that size in the sky.
        const float share = body.radius / std::max(glm::length(body.position), 1.0f);
        const int voxels = std::clamp(int(std::lround(share * 90.0f)), 7, 28);
        std::pair<std::unique_ptr<VoxelCluster>, float> model;
        switch (body.kind) {
        case Kind::Sun: model = clusterOf(models::sun(std::min(voxels, 16)), 0.85f); break;
        case Kind::Planet: model = clusterOf(models::planet(body.variant, body.look, voxels)); model.second = float(voxels); break;
        case Kind::Moon: model = clusterOf(models::planet(body.variant + 1, body.look, std::min(voxels, 14))); break;
        case Kind::Station: model = clusterOf(models::baseLayout(static_cast<BaseType>(body.look))); break;
        }
        // Stations are lit by themselves a little, or their night side would be black.
        if (body.kind == Kind::Station) model.first->setEmissiveness(0.28f);
        else if (body.kind != Kind::Sun) model.first->setRoundness(0.9f);
        CoverRandom random(body.variant * 31ull + 7);
        model.first->transform().setScale(body.radius / model.second);
        model.first->transform().setOrientation(glm::angleAxis(random.range(0.15f, 0.5f), glm::normalize(glm::vec3(1.0f, 0.0f, random.range(-1.0f, 1.0f)))) *
            glm::angleAxis(random.range(0.0f, TwoPi), glm::vec3(0, 1, 0)));
        m_bodies.push_back({std::move(model.first), body.position});
    }
}

void CombatBackdrop::buildDrift() {
    m_models.clear();
    m_drift.clear();
    const auto& debris = m_environment.debris;
    const int count = int(std::lround(float(DriftPieces) * debris.density));
    if (count <= 0) return;
    const bool rocks = debris.kind == CombatEnvironment::Drift::Rocks;
    CoverRandom random(m_environment.seed + 5);
    std::vector<float> radii;
    for (std::uint32_t i = 0; i < 8; ++i) {
        models::Cells cells;
        static const procedural::CoverKind kinds[] = {procedural::CoverKind::HullPlate, procedural::CoverKind::WreckSection,
            procedural::CoverKind::Girder, procedural::CoverKind::Hulk};
        for (const auto& voxel : rocks ? procedural::generateAsteroid(random.next(), 3 + int(i % 4)) : procedural::generateDebris(random.next(), kinds[i % 4]))
            cells.add(voxel.cell, voxel.color);
        auto model = clusterOf(cells);
        m_models.push_back(std::move(model.first));
        radii.push_back(model.second);
    }
    for (int i = 0; i < count; ++i) {
        Piece piece;
        piece.model = std::size_t(random.range(0, int(m_models.size()) - 1));
        const float angle = random.range(0.0f, TwoPi), distance = std::sqrt(random.range(DriftNear * DriftNear, DriftFar * DriftFar));
        // A thin field still has some thickness, and lies a little below the fight so that it can be seen.
        const float height = random.range(-1.0f, 1.0f) * (30.0f + 1400.0f * debris.spread) - 160.0f * (1.0f - debris.spread);
        piece.position = Heart + glm::vec3(std::cos(angle) * distance, height, std::sin(angle) * distance);
        // Many small ones and a few giants.
        const float size = 18.0f + 130.0f * std::pow(random.unit(), 3.0f);
        piece.scale = size / radii[piece.model];
        piece.axis = random.direction();
        piece.angle = random.range(0.0f, TwoPi);
        piece.spin = random.range(-0.06f, 0.06f);
        m_drift.push_back(piece);
    }
}

// Two or three quick flickers that die away.
float CombatBackdrop::Strike::brightness() const {
    const float t = std::clamp(age / duration, 0.0f, 1.0f);
    return power * (1.0f - t) * (1.0f - t) * (0.55f + 0.45f * std::cos(t * TwoPi * 2.5f));
}

void CombatBackdrop::strike() {
    const auto between = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(m_random); };
    const float angle = between(0, TwoPi), distance = between(350.0f, 1500.0f);
    Strike strike{Heart + glm::vec3(std::cos(angle) * distance, between(-250.0f, 350.0f), std::sin(angle) * distance), between(220.0f, 480.0f),
        0.0f, between(0.35f, 0.7f), between(0.6f, 1.0f), {}};
    // Some stay hidden in the cloud and only light it up from inside.
    if (between(0, 1) < 0.65f) {
        const auto direction = [&] { return glm::normalize(glm::vec3(between(-1, 1), between(-0.7f, 0.7f), between(-1, 1)) + glm::vec3(1e-3f)); };
        const auto jagged = [&](const auto& self, glm::vec3 from, glm::vec3 to, float width, int branches) -> void {
            constexpr int Steps = 9;
            const auto along = to - from;
            auto previous = from;
            for (int i = 1; i <= Steps; ++i) {
                const float t = float(i) / Steps;
                const auto next = i == Steps ? to : from + along * t + direction() * glm::length(along) * between(0.0f, 0.1f);
                strike.bolt.push_back({previous, next, width * (1.0f - 0.5f * t)});
                if (branches > 0 && i > 1 && i < Steps - 1 && between(0, 1) < 0.35f) {
                    --branches;
                    self(self, next, next + (glm::normalize(along) + direction()) * glm::length(along) * between(0.15f, 0.3f), width * 0.55f, 0);
                }
                previous = next;
            }
        };
        const auto half = direction() * between(110.0f, 260.0f);
        jagged(jagged, strike.position - half, strike.position + half, between(3.0f, 5.0f), 3);
    }
    m_strikes.push_back(std::move(strike));
}

void CombatBackdrop::update(float deltaSec) {
    m_time += deltaSec;
    for (auto& strike : m_strikes) strike.age += deltaSec;
    m_strikes.erase(std::remove_if(m_strikes.begin(), m_strikes.end(), [](const Strike& s) { return s.age >= s.duration; }), m_strikes.end());
    const float rate = m_environment.cloud.lightning;
    if (rate > 0 && (m_nextStrike -= deltaSec) <= 0) {
        m_nextStrike = 60.0f / rate * std::uniform_real_distribution<float>(0.3f, 1.7f)(m_random);
        if (m_strikes.size() < MaxFlashes) strike();
    }
    m_bolts.clear();
    const auto tint = glm::mix(m_environment.cloud.colors[2], glm::vec3(0.85f, 0.92f, 1.0f), 0.7f);
    for (const auto& strike : m_strikes) {
        const float glare = std::min(1.0f, strike.brightness() * 2.5f);
        if (glare <= 0) continue;
        for (const auto& segment : strike.bolt) {
            const auto line = segment.to - segment.from;
            const float length = glm::length(line);
            if (length < 1e-3f) continue;
            const auto forward = line / length;
            const auto up = std::abs(forward.y) > 0.95f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0);
            const auto side = glm::normalize(glm::cross(up, forward));
            const auto turn = glm::quat_cast(glm::mat3(side, glm::cross(forward, side), forward));
            const auto middle = (segment.from + segment.to) * 0.5f;
            m_bolts.push_back({middle, {segment.width, segment.width, length + segment.width}, turn, {tint, glare}});
            m_bolts.push_back({middle, {segment.width * 4, segment.width * 4, length + segment.width}, turn, {tint, glare * 0.12f}});
        }
    }
}

VoxelLighting CombatBackdrop::lighting() const {
    VoxelLighting lighting;
    lighting.enabled = true;
    lighting.sunPosition = glm::vec3(8000.0f, 0.0f, 3000.0f);
    for (const auto& body : m_environment.bodies)
        if (body.kind == CombatEnvironment::BodyKind::Sun) lighting.sunPosition = body.position;
    lighting.sunColor = glm::vec3(1.15f, 1.07f, 0.92f);
    lighting.sunElevation = 0.3f;
    lighting.ambient = glm::vec3(0.13f, 0.14f, 0.19f);
    return lighting;
}

void CombatBackdrop::drawBodies(const Camera& camera) const {
    for (const auto& body : m_bodies) {
        body.cluster->transform().setPosition(body.position + camera.eye() * BodyFollow);
        VoxelRenderer::instance()->draw(*body.cluster, glm::vec3(0));
    }
}

void CombatBackdrop::drawDrift(const Camera& camera) const {
    for (const auto& piece : m_drift) {
        auto& model = *m_models[piece.model];
        model.transform().setScale(piece.scale);
        model.transform().setOrientation(glm::angleAxis(piece.angle + piece.spin * m_time, piece.axis));
        model.transform().setPosition(piece.position + camera.eye() * DriftFollow);
        VoxelRenderer::instance()->draw(model, glm::vec3(0));
    }
}

void CombatBackdrop::upload(Field& field) {
    if (!field.array) {
        field.array = new glow::VertexArrayObject();
        field.buffer = new glow::Buffer(GL_ARRAY_BUFFER);
        int slot = 0;
        for (const auto& attribute : {std::make_pair("instancePlace", offsetof(Cube, place)), std::make_pair("instanceColor", offsetof(Cube, color))}) {
            const auto location = m_program->getAttributeLocation(attribute.first);
            auto* binding = field.array->binding(slot++);
            binding->setAttribute(location);
            binding->setBuffer(field.buffer, 0, sizeof(Cube));
            binding->setFormat(4, GL_FLOAT, GL_FALSE, GLint(attribute.second));
            field.array->enable(location);
            field.array->bind();
            glVertexAttribDivisor(location, 1);
        }
    }
    if (field.dirty) field.buffer->setData(field.cubes.size() * sizeof(Cube), field.cubes.data(), GL_DYNAMIC_DRAW);
    field.dirty = false;
}

void CombatBackdrop::drawField(Field& field, const Camera& camera, float wrap, glm::vec2 nearFade, float shading) {
    if (field.cubes.empty()) return;
    upload(field);
    m_program->setUniform("wrap", wrap);
    m_program->setUniform("nearFade", nearFade);
    m_program->setUniform("shading", shading);
    field.array->bind();
    glDrawArraysInstanced(GL_TRIANGLES, 0, 36, GLsizei(field.cubes.size()));
}

void CombatBackdrop::drawClouds(const Camera& camera) {
    if (m_cloud.cubes.empty() && m_dust.cubes.empty()) return;
    GLint program, array, buffer, sourceRgb, destinationRgb, sourceAlpha, destinationAlpha;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &array);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
    glGetIntegerv(GL_BLEND_SRC_RGB, &sourceRgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &destinationRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &sourceAlpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &destinationAlpha);
    GLboolean depthMask;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    const bool depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND), cull = glIsEnabled(GL_CULL_FACE);
    if (!m_program) {
        m_program = new glow::Program();
        m_program->attach(
            createShaderFromFile(GL_VERTEX_SHADER, "data/shader/effects/combatcloud.vert"),
            createShaderFromFile(GL_FRAGMENT_SHADER, "data/shader/effects/combatcloud.frag"));
    }
    // See-through cubes have to be drawn from back to front; the order hardly changes until the eye has moved a cube.
    const auto eye = camera.eye();
    if (glm::distance(eye, m_sortedFrom) > NearCell * 0.6f) {
        m_sortedFrom = eye;
        std::sort(m_cloud.cubes.begin(), m_cloud.cubes.end(), [&](const Cube& a, const Cube& b) {
            const auto x = glm::vec3(a.place) - eye, y = glm::vec3(b.place) - eye;
            return glm::dot(x, x) > glm::dot(y, y);
        });
        m_cloud.dirty = true;
    }
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    m_program->use();
    m_program->setUniform("viewProjection", camera.viewProjection());
    m_program->setUniform("eye", eye);
    m_program->setUniform("flashColor", glm::mix(m_environment.cloud.colors[2], glm::vec3(0.85f, 0.92f, 1.0f), 0.6f));
    std::array<glm::vec4, MaxFlashes> flashes{};
    std::array<float, MaxFlashes> reaches{};
    for (std::size_t i = 0; i < m_strikes.size() && i < MaxFlashes; ++i) {
        flashes[i] = glm::vec4(m_strikes[i].position, m_strikes[i].brightness());
        reaches[i] = m_strikes[i].reach;
    }
    glUniform4fv(m_program->getUniformLocation("flashes"), GLsizei(MaxFlashes), &flashes[0].x);
    glUniform1fv(m_program->getUniformLocation("flashReach"), GLsizei(MaxFlashes), reaches.data());
    // The cubes right in front of the eye would hide the whole view.
    drawField(m_cloud, camera, 0.0f, glm::vec2(30.0f, 190.0f), 0.35f);
    drawField(m_dust, camera, DustBox, glm::vec2(4.0f, 14.0f), 0.55f);
    glDepthMask(depthMask);
    if (!depth) glDisable(GL_DEPTH_TEST);
    if (!blend) glDisable(GL_BLEND);
    if (cull) glEnable(GL_CULL_FACE);
    glBlendFuncSeparate(sourceRgb, destinationRgb, sourceAlpha, destinationAlpha);
    glUseProgram(program);
    glBindVertexArray(array);
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
}

void CombatBackdrop::beforeContextDestroy() {
    m_cloud.array = m_dust.array = nullptr;
    m_cloud.buffer = m_dust.buffer = nullptr;
    m_cloud.dirty = m_dust.dirty = true;
    m_program = nullptr;
}

}
