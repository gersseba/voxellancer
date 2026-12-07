#include "conquestmapview.h"

#include <algorithm>
#include <cmath>
#include <climits>
#include <cstdint>
#include <memory>
#include <set>
#include <stdexcept>
#include <tuple>

#include <glm/gtc/quaternion.hpp>

#include "campaign/conquest/conquestsession.h"
#include "collision/collisiondetector.h"
#include "collision/collisionfilter.h"
#include "conquestmapspace.h"
#include "etc/contextprovider.h"
#include "camera/cameradolly.h"
#include "camera/camerahead.h"
#include "player.h"
#include "resource/worldobjectbuilder.h"
#include "utils/handle/handleowner.h"
#include "voxel/voxel.h"
#include "world/god.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectinfo.h"

namespace conquest {

namespace {
    using Cell = glm::ivec3;
    struct Cells {
        std::vector<std::pair<Cell, std::uint32_t>> voxels;
        std::set<std::tuple<int, int, int>> used;
        // A voxel tree never separates two voxels in the same cell, so every cell is added once.
        void add(Cell cell, std::uint32_t color) {
            if (used.emplace(cell.x, cell.y, cell.z).second) voxels.emplace_back(cell, color);
        }
    };

    constexpr float VoxelScale = 5.0f;
    constexpr float ShipScale = 4.5f;

    std::uint32_t hash(std::uint32_t value) {
        value ^= value >> 16; value *= 0x7feb352dU;
        value ^= value >> 15; value *= 0x846ca68bU;
        return value ^ (value >> 16);
    }

    std::uint32_t scale(std::uint32_t color, float factor) {
        std::uint32_t result = 0;
        for (int shift = 0; shift <= 16; shift += 8)
            result |= static_cast<std::uint32_t>(std::clamp(float((color >> shift) & 0xff) * factor, 0.0f, 255.0f)) << shift;
        return result;
    }

    // Banded sphere; the stripes run across the disc seen from above.
    Cells planet(NodeId id, int radius) {
        static const std::uint32_t palettes[3][3] = {
            {0xd9a066, 0xb07a4a, 0xe6c28b}, {0x8a5a44, 0x6a3f2f, 0xa6745a}, {0x5f8fbf, 0x4a6f9c, 0x8fb7d9}};
        const auto& colors = palettes[id % 3];
        Cells cells;
        for (int x = -radius; x <= radius; ++x)
            for (int y = -radius; y <= radius; ++y)
                for (int z = -radius; z <= radius; ++z) {
                    const float distance = std::sqrt(float(x * x + y * y + z * z));
                    if (distance > radius || distance < radius - 2.0f) continue;
                    const auto noise = hash(static_cast<std::uint32_t>(x * 73856093 ^ y * 19349663 ^ z * 83492791 ^ int(id)));
                    const float shade = 0.9f + 0.2f * float(noise & 0xff) / 255.0f;
                    cells.add({x, y, z}, scale(colors[std::abs(x / 2 + 40) % 3], shade));
                }
        return cells;
    }

    // A solid glowing ball; the noise keeps the surface from looking flat.
    Cells sun(int radius) {
        static const std::uint32_t colors[3] = {0xffe066, 0xffb347, 0xfff1a8};
        Cells cells;
        for (int x = -radius; x <= radius; ++x)
            for (int y = -radius; y <= radius; ++y)
                for (int z = -radius; z <= radius; ++z) {
                    if (std::sqrt(float(x * x + y * y + z * z)) > radius) continue;
                    const auto noise = hash(static_cast<std::uint32_t>(x * 73856093 ^ y * 19349663 ^ z * 83492791));
                    cells.add({x, y, z}, colors[noise % 3]);
                }
        return cells;
    }

    Cells station() {
        Cells cells;
        const std::uint32_t hull = 0xaab4c0, panel = 0x3d5f8f, light = 0xffd86b;
        for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y) for (int z = -1; z <= 1; ++z) cells.add({x, y, z}, hull);
        for (int i = 2; i <= 5; ++i)
            for (const int sign : {-1, 1}) {
                cells.add({sign * i, 0, 0}, hull);
                cells.add({0, 0, sign * i}, hull);
            }
        for (const int sign : {-1, 1}) {
            for (int a = -1; a <= 1; ++a) for (int b = -1; b <= 1; ++b) {
                cells.add({sign * 6 + a, 0, b}, panel);
                cells.add({a, 0, sign * 6 + b}, panel);
            }
            cells.add({sign * 4, 1, 0}, light);
            cells.add({0, 1, sign * 4}, light);
        }
        return cells;
    }

    Cells belt(NodeId id) {
        Cells cells;
        for (int i = 0; i < 44; ++i) {
            const auto noise = hash(static_cast<std::uint32_t>(i) * 2654435761U + id);
            const float angle = float(i) / 44.0f * 6.2831853f;
            const float radius = 8.0f + float(noise % 5) * 0.6f;
            const int size = 1 + int((noise >> 8) % 2);
            const Cell center(int(std::lround(std::cos(angle) * radius)), int((noise >> 12) % 3) - 1,
                int(std::lround(std::sin(angle) * radius)));
            const std::uint32_t color = scale(0x8a8178, 0.7f + 0.5f * float((noise >> 16) & 0xff) / 255.0f);
            for (int x = 0; x < size; ++x) for (int y = 0; y < size; ++y) for (int z = 0; z < size; ++z)
                cells.add(center + Cell(x, y, z), color);
        }
        return cells;
    }

    Cells jumpPoint() {
        Cells cells;
        for (int x = -9; x <= 9; ++x)
            for (int z = -9; z <= 9; ++z) {
                const float distance = std::sqrt(float(x * x + z * z));
                if (distance < 6.5f || distance > 8.5f) continue;
                cells.add({x, 0, z}, (x + z) % 4 == 0 ? 0xe6d9ff : 0x8a63ff);
            }
        return cells;
    }

    WorldObject* makeObject(World& world, const Cells& cells, float scale, glm::vec3 position,
        const char* name, float emissiveness = 0.0f) {
        // A voxel tree only grows away from the origin, so cells must not be negative. The object
        // position is its center of mass, so shifting the cells does not move the shape.
        Cell low(INT_MAX);
        for (const auto& voxel : cells.voxels) {
            low = glm::min(low, voxel.first);
        }
        auto* object = new WorldObject();
        object->setWorld(world);
        for (const auto& voxel : cells.voxels)
            object->addVoxel(new Voxel(voxel.first - low, voxel.second, 1.0f, 100.0f, emissiveness));
        object->transform().setScale(scale);
        object->transform().setPosition(position);
        object->info().setName(name);
        object->setCollisionFilter(new CollisionFilter(object, 0));
        return object;
    }

    void spawn(World& world, WorldObject* object) {
        world.god().scheduleSpawn(object);
        world.god().spawn();
        if (!world.entityId(object)) throw std::runtime_error("Could not spawn a conquest map object.");
    }

    void remove(World& world, Handle<WorldObject>& handle) {
        if (handle.valid()) {
            world.god().scheduleRemoval(handle.get());
            world.god().remove();
        }
        handle = Handle<WorldObject>();
    }

    void move(WorldObject& object, glm::vec3 position) {
        object.transform().setPosition(position);
        object.collisionDetector().updateGeode();
    }

    const char* hullKey(const ConquestSession& session, FleetId id, const Fleet& fleet) {
        if (session.playerFleet() == id && !session.ships().empty()) return hullInfo(session.ships().front().hull).key;
        const auto* info = factionInfo(fleet.faction);
        return info ? info->hull : "contractgunner";
    }

}

// The objects belong to the World scenario that was just loaded, which owns and clears them.
void ConquestMapView::clear() {
    m_nodes.clear();
    m_fleets.clear();
}

namespace {
    mapspace::Frame frameOf(const ConquestSession& session) { return {session.viewCenter(), session.viewZoom()}; }

    // Stations, yards and moons orbit a planet and are only shown while that planet is in focus.
    bool orbitsPlanet(const ConquestWorld& world, const Node& node) {
        const auto* parent = world.node(node.orbit.parent);
        return parent && parent->kind == NodeKind::Planet;
    }

    constexpr int FineDetail = 2;   // the focused planet is rebuilt with this many times the voxels per axis
}

void ConquestMapView::syncNode(World& world, const ConquestSession& session, const Node& node) {
    const auto& map = session.world();
    const bool child = orbitsPlanet(map, node);
    // The sun is left out of detail views; it would only intrude at the edge.
    const bool wanted = node.kind == NodeKind::Sun ? !session.focus() : (!child || session.focus() == node.orbit.parent);
    auto& slot = m_nodes[node.id];
    const bool fine = node.kind == NodeKind::Planet && session.focus() == node.id;
    if (slot.object.valid() && (!wanted || slot.tag != std::uint32_t(fine))) remove(world, slot.object);
    if (!wanted) return;
    const auto frame = frameOf(session);
    if (!slot.object.valid()) {
        Cells cells;
        float emissive = 0.0f;
        switch (node.kind) {
        case NodeKind::Sun: cells = sun(11); emissive = 1.0f; break;
        case NodeKind::Planet: cells = planet(node.id, (node.id % 3 == 0 ? 9 : 7) * (fine ? FineDetail : 1)); break;
        case NodeKind::Moon: cells = planet(node.id + 1, 5); break;
        case NodeKind::Station: cells = station(); break;
        case NodeKind::Belt: cells = belt(node.id); break;
        case NodeKind::JumpPoint: cells = jumpPoint(); emissive = 1.0f; break;
        }
        auto* object = makeObject(world, cells, VoxelScale, mapspace::toWorld(node.position, frame), node.name.c_str(), emissive);
        spawn(world, object);
        slot.object = makeHandle(object);
        slot.tag = fine;
    }
    // Zooming scales the bodies about the screen centre; small bodies are drawn smaller than
    // their planet so they stay clear of it.
    float size = VoxelScale * frame.zoom;
    if (node.kind == NodeKind::Station) size *= 0.4f;
    if (node.kind == NodeKind::Moon) size *= 0.6f;
    if (fine) size /= FineDetail;
    auto* object = slot.object.get();
    object->transform().setScale(size);
    move(*object, mapspace::toWorld(node.position, frame));
}

void ConquestMapView::build(World& world, const ConquestSession& session) {
    clear();
    m_generation = session.generation();
    if (Ship* carrier = world.player().ship()) carrier->setCollisionFilter(new CollisionFilter(carrier, 0));
    placeCamera(world);
    update(world, session);
}

void ConquestMapView::placeCamera(World& world) {
    Ship* carrier = world.player().ship();
    if (!carrier) return;
    // The camera follows the player's ship, so a speck of one hangs straight above the map.
    const glm::quat down = glm::angleAxis(-glm::half_pi<float>(), glm::vec3(1, 0, 0));
    carrier->transform().setScale(0.01f);
    carrier->transform().setOrientation(down);
    const glm::vec3 eye(0, mapspace::CameraHeight, 0);
    world.player().move(glm::vec3(0));
    world.player().rotate(glm::vec3(0));
    auto* dolly = world.player().cameraHead().cameraDolly();
    // The dolly hovers at an offset from the ship it follows. Left alone it drifts toward that
    // offset on every world step and the whole map jitters, so the ship is placed such that the
    // dolly's rest position is exactly the eye, and the dolly snaps to it without inertia.
    dolly->setInertia(0.0f, 0.0f);
    carrier->transform().setPosition(eye);
    dolly->update(1.0f);
    carrier->transform().setPosition(eye - (dolly->position() - eye));
    carrier->collisionDetector().updateGeode();
    dolly->update(1.0f);
}

void ConquestMapView::syncFleet(World& world, const ConquestSession& session, FleetId id, const Fleet& fleet) {
    auto& entry = m_fleets[id];
    const auto key = hullKey(session, id, fleet);
    const auto hullTag = std::uint32_t(std::hash<std::string>()(key));
    if (!entry.object.valid() || entry.tag != hullTag) {
        remove(world, entry.object);
        std::unique_ptr<Ship> ship(WorldObjectBuilder(key, world).buildShip());
        ship->transform().setScale(ShipScale);
        ship->setCollisionFilter(new CollisionFilter(ship.get(), 0));
        Ship* raw = ship.release();
        spawn(world, raw);
        entry.object = makeHandle<WorldObject>(raw);
        entry.tag = hullTag;
    }
    entry.object.get()->transform().setOrientation(
        glm::angleAxis(std::atan2(-fleet.heading.x, -fleet.heading.y), glm::vec3(0, 1, 0)));
    move(*entry.object.get(), mapspace::toWorld(fleet.position, frameOf(session)));
}

void ConquestMapView::update(World& world, const ConquestSession& session) {
    placeCamera(world);
    // A new campaign reuses ids for different things, and a revealed layout may drop some.
    const bool restarted = session.generation() != m_generation;
    m_generation = session.generation();
    for (auto it = m_nodes.begin(); it != m_nodes.end();) {
        if (!restarted && session.world().node(it->first)) { ++it; continue; }
        remove(world, it->second.object);
        it = m_nodes.erase(it);
    }
    if (restarted) {
        for (auto& entry : m_fleets) remove(world, entry.second.object);
        m_fleets.clear();
    }
    for (const auto& entry : session.world().nodes()) syncNode(world, session, entry.second);
    std::set<FleetId> alive;
    for (const auto& entry : session.world().fleets()) {
        alive.insert(entry.first);
        syncFleet(world, session, entry.first, entry.second);
    }
    for (auto it = m_fleets.begin(); it != m_fleets.end();) {
        if (alive.count(it->first)) {
            ++it;
            continue;
        }
        remove(world, it->second.object);
        it = m_fleets.erase(it);
    }
}

}
