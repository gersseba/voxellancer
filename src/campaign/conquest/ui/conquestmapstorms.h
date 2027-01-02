#pragma once

#include <array>
#include <map>
#include <random>
#include <vector>

#include <glm/glm.hpp>

#include "campaign/conquest/conquestworld.h"
#include "voxeleffect/combateffects.h"

namespace conquest {

class ConquestSession;
class MapEffectSettings;

// A nebula, storm or anomaly as MapCloudRenderer draws it: a see-through field of coloured voxels behind the map.
struct MapCloud {
    static constexpr std::size_t MaxFlashes = 4;
    glm::vec3 center{0};                       // scene units
    float radius = 1.0f;
    float extent = 1.0f;                       // radius in map units: keeps the grain the same in every cloud
    std::array<glm::vec3, 3> colors{};
    float strength = 0.4f, seed = 0.0f, time = 0.0f;
    // Lightning inside: position in radii from the centre, brightness, reach in radii.
    std::array<glm::vec4, MaxFlashes> flashes{};
};

/** The clouds of the map and the lightning that now and then flickers somewhere in one. */
class MapStorms {
public:
    // A strike lights up its surroundings; some also show a jagged bolt. Positions are map units from the centre.
    struct Segment { glm::vec2 from, to; float width; };
    struct Strike {
        NodeId node;
        glm::vec2 position;
        float reach, age, duration, power;
        std::vector<Segment> bolt;
        float brightness() const;
    };

    static bool isCloud(const Node& node);
    static bool strikes(const Node& node);
    void update(const ConquestSession& session, const MapEffectSettings& settings, float deltaSec, std::mt19937& random);
    void clear();
    const std::vector<Strike>& lightning() const { return m_strikes; }
    const std::vector<MapCloud>& clouds() const { return m_clouds; }
    const std::vector<CombatEffectBox>& bolts() const { return m_bolts; }

private:
    std::map<NodeId, float> m_wait;            // seconds to the next strike of each cloud
    std::vector<Strike> m_strikes;
    std::vector<MapCloud> m_clouds;
    std::vector<CombatEffectBox> m_bolts;
    float m_time = 0;

    static Strike strike(const Node& node, float size, std::mt19937& random);
};

}
