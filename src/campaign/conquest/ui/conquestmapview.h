#pragma once

#include <map>
#include <vector>

#include <glm/glm.hpp>

#include "campaign/conquest/conquestworld.h"
#include "utils/handle/handle.h"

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

private:
    struct Entry {
        Handle<WorldObject> object;
        std::uint32_t tag = 0;
    };

    std::map<NodeId, Entry> m_nodes;
    std::map<FleetId, Entry> m_fleets;
    unsigned m_generation = 0;

    void placeCamera(World& world);
    void syncNode(World& world, const ConquestSession& session, const Node& node);
    void syncFleet(World& world, const ConquestSession& session, FleetId id, const Fleet& fleet);
    void clear();
};

}
