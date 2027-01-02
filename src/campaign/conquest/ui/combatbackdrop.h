#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <random>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glow/ref_ptr.h>

#include "combat/combatenvironment.h"
#include "etc/contextdependant.h"
#include "voxel/voxellighting.h"
#include "voxeleffect/combateffects.h"

class Camera;
class VoxelCluster;
namespace glow { class Buffer; class Program; class VertexArrayObject; }

namespace conquest {

/**
 * Draws the surroundings of a fight (CombatEnvironment): planets, moons, stations and the sun far away, rocks or
 * wreckage drifting outside the fight, dust, and the clouds the ships fly through with their lightning.
 * Nothing of it is part of the world, so nothing collides with it.
 */
class CombatBackdrop final : public ContextDependant {
public:
    CombatBackdrop();
    ~CombatBackdrop();

    // The environment as bytes (encodeEnvironment); empty for none. Models are only built when they change.
    void setEnvironment(const std::vector<std::uint8_t>& bytes);
    void update(float deltaSec);

    // In the order to draw: the bodies need the voxel renderer prepared with lighting(), the drifting pieces with
    // the light of the fight, and the clouds come after everything solid.
    bool hasBodies() const { return !m_bodies.empty(); }
    VoxelLighting lighting() const;
    void drawBodies(const Camera& camera) const;
    void drawDrift(const Camera& camera) const;
    void drawClouds(const Camera& camera);
    const std::vector<CombatEffectBox>& bolts() const { return m_bolts; }

    // One loose cube of a cloud or a grain of dust.
    struct Cube { glm::vec4 place, color; };
    // The cubes of an environment's clouds: small ones around the fight, large ones in the distance.
    static std::vector<Cube> cloudCubes(const CombatEnvironment& environment);
    static std::vector<Cube> dustCubes(const CombatEnvironment& environment);

private:
    struct Piece {
        std::size_t model;
        glm::vec3 position, axis;
        float scale, angle, spin;
    };
    struct Body {
        std::unique_ptr<VoxelCluster> cluster;
        glm::vec3 position;
    };
    struct Field {
        std::vector<Cube> cubes;
        glow::ref_ptr<glow::Buffer> buffer;
        glow::ref_ptr<glow::VertexArrayObject> array;
        bool dirty = true;
    };
    struct Strike {
        glm::vec3 position;
        float reach, age, duration, power;
        struct Segment { glm::vec3 from, to; float width; };
        std::vector<Segment> bolt;
        float brightness() const;
    };
    static constexpr std::size_t MaxFlashes = 4;

    std::vector<std::uint8_t> m_bytes;
    CombatEnvironment m_environment;
    std::vector<Body> m_bodies;
    std::vector<std::unique_ptr<VoxelCluster>> m_models;
    std::vector<Piece> m_drift;
    Field m_cloud, m_dust;
    glm::vec3 m_sortedFrom{0};
    glow::ref_ptr<glow::Program> m_program;
    std::vector<Strike> m_strikes;
    std::vector<CombatEffectBox> m_bolts;
    std::mt19937 m_random;
    float m_time = 0, m_nextStrike = 0;

    void buildBodies();
    void buildDrift();
    void strike();
    void upload(Field& field);
    void drawField(Field& field, const Camera& camera, float wrap, glm::vec2 nearFade, float shading);
    void beforeContextDestroy() override;
    void afterContextRebuild() override {}
};

}
