#pragma once

#include <map>
#include <random>
#include <vector>

#include <glm/glm.hpp>

#include "campaign/conquest/conquestworld.h"
#include "conquestmapeffects.h"
#include "conquestmapstorms.h"
#include "utils/handle/handle.h"
#include "voxel/voxellighting.h"

class World;
class WorldObject;

namespace conquest {

class ConquestSession;

/**
 * The conquest map as a voxel scene: a sun with planets, bases, belts and jump points orbiting it, as voxel models on
 * the XZ plane, one ship per fleet, seen from a camera straight above. The scene lives in the
 * client's World (it is rebuilt after every scenario load); the session stays pure logic.
 * Nothing here collides: the objects are only for display.
 */
class ConquestMapView {
public:
    // Spawns the scene for the session's map and parks the player's camera above it.
    void build(World& world, const ConquestSession& session);
    // Follows fleets and ownership; call every frame while the map is shown.
    void update(World& world, const ConquestSession& session);
    // The tunable effect values; without any the defaults apply. The pointer must outlive the view.
    void setEffects(const MapEffectSettings* effects) { m_effects = effects ? effects : &m_defaultEffects; }
    // The sun, the ambient glow and the lamps of visible bases for the camera the session shows.
    static VoxelLighting lighting(const ConquestSession& session);
    // Nebulae and storms with their lightning; they are not made of voxels, MapCloudRenderer draws them.
    const MapStorms& storms() const { return m_storms; }

private:
    struct Entry {
        Handle<WorldObject> object;
        std::uint32_t tag = 0;
    };
    struct FleetEntry : Entry {
        float diameter = 1.0f;     // of the ship's voxel grid
        float span = 1.0f;         // drawn length in scene units
        glm::vec2 place{0};        // where it is drawn, see mapfleets::places
    };
    // A rock or piece of wreckage of a field; it keeps its place in the field and tumbles there.
    struct Piece {
        Handle<WorldObject> object;
        glm::vec2 offset{0};       // map units
        float size = 1.0f, angle = 0.0f, spin = 0.0f;
        glm::vec3 axis{0, 1, 0};
    };

    std::map<NodeId, Entry> m_nodes;
    std::map<NodeId, Entry> m_docks;   // the landing dock on each planet's sunward side
    std::map<FleetId, FleetEntry> m_fleets;
    std::map<NodeId, std::vector<Piece>> m_fields;
    MapStorms m_storms;
    unsigned m_generation = 0;

    // Cosmetic particles: the sun's corona, engine exhaust and the shots of fleets in a fight.
    struct Hit {
        float time;
        glm::vec3 position;
    };
    std::vector<Hit> m_hits;
    std::mt19937 m_random{1};
    // A solar flare: a loop of plasma that rises from the sun's surface at `angle` and arches over to
    // `angle + span`, `height` (0..1) of the way out to the edge of the corona, drawn as a head of small particles that travels along the arch.
    struct Flare {
        float angle, span, height, age, duration;
        int emitted;
    };
    std::vector<Flare> m_flares;
    MapEffectSettings m_defaultEffects;
    const MapEffectSettings* m_effects = &m_defaultEffects;
    float m_effectTime = 0, m_sunTimer = 0, m_flareTimer = 0, m_trailTimer = 0, m_shotTimer = 0;
    glm::vec2 m_effectCenter{0};
    float m_effectZoom = 1.0f;
    bool m_effectFrameSet = false;
    unsigned m_shots = 0;

    void updateEffects(World& world, const ConquestSession& session);
    float random(float low, float high);

    void placeCamera(World& world);
    void syncNode(World& world, const ConquestSession& session, const Node& node);
    void syncDock(World& world, const ConquestSession& session, const Node& node);
    void syncField(World& world, const ConquestSession& session, const Node& node);
    void syncFleet(World& world, const ConquestSession& session, FleetId id, const Fleet& fleet, glm::vec2 place);
    void clear();
};

}
