#include "voxel/voxelclusterbounds.h"
#include "conquestmapview.h"

#include <algorithm>
#include <cmath>
#include <climits>
#include <cstdint>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <set>
#include <stdexcept>
#include <tuple>

#include <glm/gtc/quaternion.hpp>

#include "campaign/conquest/conquestmaplighting.h"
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
#include "voxeleffect/voxelexplosiongenerator.h"
#include "voxeleffect/voxelparticleengine.h"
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
    // Every ship is drawn with about the same bounding diameter, bigger classes only a little larger,
    // so a cruiser does not dwarf the planets while a fighter stays visible.
    constexpr float ShipDiameter = 26.0f;

    float sizeFactor(const std::string& archetype) {
        if (archetype == "Battleship") return 1.5f;
        if (archetype == "Corvette" || archetype == "Freighter") return 1.2f;
        if (archetype == "Gunship" || archetype == "Miner") return 1.1f;
        return 1.0f;
    }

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

    // How a planet is painted: banded gas giants and patchy rocky worlds, each with several colours,
    // optional polar caps and an optional ring. The first four colours make up the surface.
    struct Look {
        std::uint32_t colors[5];
        bool bands;
        bool ring;
        std::uint32_t cap;   // 0 = none
    };
    const Look Looks[] = {
        {{0x2f67b5, 0x3a78c8, 0x4e8f3d, 0x8c7b4b, 0xf2f6fa}, false, false, 0xf2f6fa},   // Earth
        {{0xd9a066, 0xf1dfb8, 0xa86a3d, 0xe8c48a, 0xc0482e}, true, false, 0},          // Jupiter
        {{0x7a6f66, 0x5f5750, 0x948a80, 0x4a423c, 0xff7a1a}, false, false, 0},         // Mercury, lava veins
        {{0xb5502e, 0xd08a4a, 0x6b3a2a, 0x3a2d2a, 0xe8d8c8}, false, false, 0xe8d8c8},   // Mars
        {{0xf0e2a0, 0xe8d58a, 0x3f9a7a, 0x2f7f5f, 0xfff3c0}, true, false, 0},          // Venus jungle
        {{0x23378f, 0x3050b8, 0x161f66, 0x7088e0, 0xf0f4ff}, true, false, 0},          // Neptune
        {{0xe3d6a0, 0xb8dfe8, 0xd9b45a, 0xf4ecc8, 0x9cc8d6}, true, true, 0},          // Saturn
        {{0x8a6a4f, 0xb89b78, 0x5e4630, 0xe8dcc0, 0xf3ece0}, false, false, 0}};        // Pluto
    constexpr int LookCount = 8;
    constexpr float NominalPerMapUnit = 71.6f;   // voxels of the map's 358 world units per map unit at VoxelScale 5

    // Voxel radius a body is built with and the scale that keeps its size on the map the same.
    int bodyRadius(const Node& node, bool fine) {
        const float nominal = std::max(node.radius, 0.04f) * NominalPerMapUnit;
        return std::clamp(int(std::lround(nominal * (fine ? 2.0f : 1.0f))), 4, fine ? 26 : 14);
    }
    float bodyScale(const Node& node, bool fine) {
        return std::max(node.radius, 0.04f) * NominalPerMapUnit / float(bodyRadius(node, fine));
    }

    Cells planet(NodeId id, const Look& look, int radius) {
        Cells cells;
        for (int x = -radius; x <= radius; ++x)
            for (int y = -radius; y <= radius; ++y)
                for (int z = -radius; z <= radius; ++z) {
                    const float distance = std::sqrt(float(x * x + y * y + z * z));
                    if (distance > radius || distance < radius - 2.0f) continue;
                    const auto noise = hash(static_cast<std::uint32_t>(x * 73856093 ^ y * 19349663 ^ z * 83492791 ^ int(id)));
                    const float shade = 0.9f + 0.2f * float(noise & 0xff) / 255.0f;
                    std::uint32_t color;
                    if (look.cap && std::abs(float(y)) > 0.82f * float(radius)) color = look.cap;
                    else if (look.bands) color = look.colors[std::abs(int(std::floor(float(y) * 0.5f))) % 4];
                    else {
                        // Continents and craters: coarse cells pick the colour, a few fine ones add sparkle.
                        const int cell = std::max(2, radius / 3);
                        const auto patch = hash(static_cast<std::uint32_t>((x + 64) / cell * 73856093 ^ (y + 64) / cell * 19349663 ^ (z + 64) / cell * 83492791 ^ int(id)));
                        color = look.colors[patch % 4];
                        if (noise % 23 == 0) color = look.colors[4];
                    }
                    cells.add({x, y, z}, scale(color, shade));
                }
        if (look.ring)
            for (int x = -radius * 2; x <= radius * 2; ++x)
                for (int z = -radius * 2; z <= radius * 2; ++z) {
                    const float distance = std::sqrt(float(x * x + z * z));
                    if (distance < 1.35f * radius || distance > 1.95f * radius) continue;
                    const int lane = int((distance - 1.35f * radius) / (0.2f * radius));
                    cells.add({x, 0, z}, scale(look.colors[(lane % 2) ? 1 : 3], 0.9f));
                }
        return cells;
    }

    // A region of space as a sparse cloud of voxels in the colours of its kind.
    Cells cloud(const Node& node) {
        static const std::uint32_t nebulas[3][3] = {{0xd8452e, 0xf08a3c, 0x8f2a2a}, {0x7a4bd1, 0xa77be8, 0x4a2d8f}, {0x2fb7a8, 0x6fe0c8, 0x1d7a82}};
        std::uint32_t palette[3];
        float density = 0.5f;
        bool soft = false;
        switch (node.biome) {
        case BiomeType::Nebula: std::copy(nebulas[node.look % 3], nebulas[node.look % 3] + 3, palette); density = 0.75f; soft = true; break;
        case BiomeType::AsteroidField: palette[0] = 0x8a8178; palette[1] = 0x6a645c; palette[2] = 0xa39a8e; density = 0.22f; break;
        case BiomeType::DebrisField: palette[0] = 0x7a7568; palette[1] = 0x4f4b44; palette[2] = 0xb0a898; density = 0.16f; break;
        case BiomeType::Trojan: palette[0] = 0x8a8178; palette[1] = 0x6a645c; palette[2] = 0xa39a8e; density = 0.3f; break;
        case BiomeType::Ring: palette[0] = 0xd8cfae; palette[1] = 0xb8b090; palette[2] = 0xf0e8cc; density = 0.5f; break;
        case BiomeType::IonStorm: palette[0] = 0x8fc8ff; palette[1] = 0xe8f4ff; palette[2] = 0x4a7cd8; density = 0.6f; soft = true; break;
        case BiomeType::Corona: palette[0] = 0xffa030; palette[1] = 0xffd060; palette[2] = 0xff6a20; density = 0.7f; soft = true; break;
        case BiomeType::Anomaly: palette[0] = 0xc080ff; palette[1] = 0x80e0ff; palette[2] = 0xffffff; density = 0.35f; soft = true; break;
        default: palette[0] = 0x202030; palette[1] = 0x504060; palette[2] = 0x100818; density = 0.6f; soft = true; break;
        }
        const int radius = std::clamp(int(node.extent * NominalPerMapUnit / 3.0f), 3, 40);
        Cells cells;
        for (int x = -radius; x <= radius; ++x)
            for (int z = -radius; z <= radius; ++z) {
                const float distance = std::sqrt(float(x * x + z * z)) / float(radius);
                if (distance > 1.0f) continue;
                const auto noise = hash(static_cast<std::uint32_t>(x * 73856093 ^ z * 19349663 ^ int(node.id) * 83492791));
                const float chance = soft ? density * std::sqrt(1.0f - distance) : density;
                if (float(noise & 0xff) / 255.0f < chance)
                    cells.add({x, int((noise >> 12) % 2), z}, scale(palette[(noise >> 16) % 3], 0.8f + 0.4f * float((noise >> 20) & 0xf) / 15.0f));
            }
        if (cells.voxels.empty()) cells.add({0, 0, 0}, palette[0]);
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

    // The typed voxel layouts of data/voxelcluster/bases; a missing file leaves the plain station.
    // A landing pad on a short arm; its lit end (local -z) points at the sun.
    Cells dock() {
        Cells cells;
        const std::uint32_t hull = 0xaab4c0, pad = 0x3d5f8f, light = 0xffd86b, stripe = 0xe8ecf2;
        for (int z = 0; z <= 4; ++z) cells.add({0, 0, z}, hull);
        for (int x = -2; x <= 2; ++x) for (int z = -5; z <= -1; ++z) cells.add({x, 0, z}, (x == 0 || z == -3) ? stripe : pad);
        for (const int x : {-2, 2}) for (const int z : {-5, -1}) cells.add({x, 1, z}, light);
        return cells;
    }

    Cells baseLayout(BaseType type) {
        static std::map<BaseType, Cells> cache;
        const auto found = cache.find(type);
        if (found != cache.end()) return found->second;
        Cells cells;
        std::ifstream file(std::string("data/voxelcluster/bases/") + baseLayoutKey(type) + ".csv");
        std::string line;
        int width = 0, height = 0, depth = 0;
        if (file && std::getline(file, line)) {
            char comma;
            std::istringstream header(line);
            header >> width >> comma >> height >> comma >> depth;
        }
        for (int layer = 0; layer < height && width > 0; ++layer) {
            for (int z = 0; z < depth; ++z) {
                if (!std::getline(file, line)) break;
                std::istringstream row(line);
                std::string token;
                for (int x = 0; std::getline(row, token, ','); ++x)
                    if (token.size() == 9 && token != "#00000000")
                        cells.add({x - width / 2, height - 1 - layer, z - depth / 2}, static_cast<std::uint32_t>(std::stoul(token.substr(3), nullptr, 16)));
            }
            std::getline(file, line);   // blank line between layers
        }
        if (cells.voxels.empty()) cells = station();
        return cache[type] = cells;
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

    // The fleet is drawn as its flagship: the strongest ship (the first one) of the fleet.
    const HullInfo& leadHull(const ConquestSession& session, FleetId id, const Fleet& fleet) {
        if (session.playerFleet() == id && !session.ships().empty()) return hullInfo(session.ships().front().hull);
        return hullInfo(fleet.ships.empty() ? std::uint8_t(0) : fleet.ships.front().hull);
    }

}

// The objects belong to the World scenario that was just loaded, which owns and clears them.
void ConquestMapView::clear() {
    m_nodes.clear();
    m_docks.clear();
    m_fleets.clear();
    m_hits.clear();
    m_flares.clear();
    m_effectFrameSet = false;
}

namespace {
    mapspace::Frame frameOf(const ConquestSession& session) { return {session.viewCenter(), session.viewZoom()}; }

    constexpr float SunBase = 0.5f;
}

void ConquestMapView::syncNode(World& world, const ConquestSession& session, const Node& node) {
    // The solar corona is drawn as flares by updateEffects instead of as a static cloud.
    const bool corona = node.kind == NodeKind::Biome && node.biome == BiomeType::Corona;
    const bool wanted = !corona && (node.kind == NodeKind::Sun || session.nodeShown(node));
    auto& slot = m_nodes[node.id];
    const bool fine = node.kind == NodeKind::Planet && session.detailed();
    const bool biome = node.kind == NodeKind::Biome;
    if (slot.object.valid() && (!wanted || slot.tag != std::uint32_t(fine))) remove(world, slot.object);
    if (!wanted) return;
    const auto frame = frameOf(session);
    if (!slot.object.valid()) {
        Cells cells;
        float emissive = 0.0f;
        switch (node.kind) {
        case NodeKind::Sun: cells = sun(11); emissive = SunBase; break;
        case NodeKind::Planet: cells = planet(node.id, Looks[node.look % LookCount], bodyRadius(node, fine)); break;
        case NodeKind::Moon: cells = planet(node.id + 1, Looks[node.id % 2 ? 2 : 7], 5); break;
        case NodeKind::Biome:
            cells = cloud(node);
            emissive = node.biome == BiomeType::Nebula ? 0.3f : node.biome == BiomeType::IonStorm || node.biome == BiomeType::Corona ? 0.6f : 0.0f;
            break;
        case NodeKind::Station: cells = baseLayout(node.base); break;
        case NodeKind::Belt: cells = belt(node.id); break;
        case NodeKind::JumpPoint: cells = jumpPoint(); emissive = 1.0f; break;
        case NodeKind::Wreck: cells = belt(node.id); break;
        }
        auto* object = makeObject(world, cells, VoxelScale, mapspace::toWorld(node.position, frame), node.name.c_str(), emissive);
        // Worlds are lit as spheres: a day side toward the sun and a dark side away from it.
        if (node.kind == NodeKind::Planet || node.kind == NodeKind::Moon) object->setRoundness(0.9f);
        spawn(world, object);
        slot.object = makeHandle(object);
        slot.tag = fine;
    }
    // Zooming scales the bodies about the screen centre; small bodies are drawn smaller than
    // their planet so they stay clear of it.
    float size = VoxelScale * frame.zoom;
    if (node.kind == NodeKind::Station) size *= node.base == BaseType::Outpost ? 0.5f : 0.34f;
    if (node.kind == NodeKind::Moon) size *= 0.6f;
    if (node.kind == NodeKind::Wreck) size *= 0.35f;
    if (node.kind == NodeKind::Planet) size *= bodyScale(node, fine);
    if (biome) size *= 3.0f;
    auto* object = slot.object.get();
    object->transform().setScale(size);
    if (node.kind == NodeKind::Planet) {
        // Planets spin; their pace differs a little from one to the next.
        const float turn = session.world().time() * (0.12f + 0.04f * float(node.id % 4));
        object->transform().setOrientation(glm::angleAxis(turn, glm::vec3(0, 1, 0)));
        syncDock(world, session, node);
    }
    // The sun pulses slowly; the extra emissiveness on top of its base glows through the bloom.
    if (node.kind == NodeKind::Sun) object->setEmissiveness(0.25f + 0.25f * std::sin(session.world().time() * 1.6f));
    auto where = mapspace::toWorld(node.position, frame);
    if (biome) where.y -= 4.0f;   // clouds lie below everything else
    move(*object, where);
}

void ConquestMapView::syncDock(World& world, const ConquestSession& session, const Node& node) {
    auto& slot = m_docks[node.id];
    if (!slot.object.valid()) {
        auto* object = makeObject(world, dock(), VoxelScale, glm::vec3(0), (node.name + " DOCK").c_str(), 0.0f);
        spawn(world, object);
        slot.object = makeHandle(object);
    }
    const auto frame = frameOf(session);
    const float distance = glm::length(node.position);
    const glm::vec2 sunward = distance > 1e-4f ? -node.position / distance : glm::vec2(0, -1);
    // The pad rests on the surface; small worlds get a smaller one.
    const float size = VoxelScale * frame.zoom * std::clamp(node.radius * NominalPerMapUnit / 14.0f, 0.2f, 0.5f);
    auto* object = slot.object.get();
    object->transform().setScale(size);
    object->transform().setOrientation(glm::angleAxis(std::atan2(-sunward.x, -sunward.y), glm::vec3(0, 1, 0)));
    move(*object, mapspace::toWorld(node.position + sunward * node.radius, frame));
}

VoxelLighting ConquestMapView::lighting(const ConquestSession& session) {
    // A lamp hangs a little above the plane, so surfaces seen from above face it.
    constexpr float LampHeight = 0.12f;
    const auto frame = frameOf(session);
    const float scale = frame.zoom * mapspace::unit();
    const auto map = mapLighting(session);
    VoxelLighting lighting;
    lighting.enabled = true;
    lighting.sunPosition = mapspace::toWorld(map.sun, frame);
    lighting.sunColor = map.sunColor;
    lighting.sunElevation = map.sunElevation;
    lighting.ambient = map.ambient;
    for (const auto& lamp : map.lamps) {
        VoxelLighting::Lamp lit;
        lit.radius = lamp.radius * scale;
        lit.position = mapspace::toWorld(lamp.position, frame) + glm::vec3(0, lit.radius * LampHeight, 0);
        lit.color = lamp.color;
        lighting.lamps.push_back(lit);
    }
    return lighting;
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
    const auto& hull = leadHull(session, id, fleet);
    const std::string key = hull.key;
    const auto hullTag = std::uint32_t(std::hash<std::string>()(key));
    if (!entry.object.valid() || entry.tag != hullTag) {
        remove(world, entry.object);
        std::unique_ptr<Ship> ship(WorldObjectBuilder(key, world).buildShip());
        const float diameter = ship->bounds().minimalGridSphere().radius() * 2.0f;
        ship->transform().setScale(diameter > 0 ? ShipDiameter * sizeFactor(hull.archetype) / diameter : 1.0f);
        ship->setCollisionFilter(new CollisionFilter(ship.get(), 0));
        Ship* raw = ship.release();
        spawn(world, raw);
        entry.object = makeHandle<WorldObject>(raw);
        entry.tag = hullTag;
    }
    entry.object.get()->transform().setOrientation(
        glm::angleAxis(std::atan2(-fleet.heading.x, -fleet.heading.y), glm::vec3(0, 1, 0)));
    move(*entry.object.get(), mapspace::toWorld(fleet.position, frameOf(session)));
    // A fleet at the edge of detection fades in rather than appearing.
    entry.object.get()->setFade(session.fleetReveal(id));
}

float ConquestMapView::random(float low, float high) {
    return std::uniform_real_distribution<float>(low, high)(m_random);
}

namespace {
    int rgb(glm::vec3 color) {
        const auto c = glm::clamp(color, glm::vec3(0), glm::vec3(1));
        return (int(c.r * 255) << 16) | (int(c.g * 255) << 8) | int(c.b * 255);
    }

    // A few voxels flung from a point; `drift` is added to every particle's speed.
    void puff(World& world, glm::vec3 position, glm::vec3 drift, int color, float emissiveness, int count, float scale,
        float force, float lifetime) {
        VoxelExplosionGenerator generator(nullptr, &world);
        generator.setPosition(position);
        generator.setRadius(0.0f);
        generator.setCount(count);
        generator.setColor(color);
        generator.setEmissiveness(emissiveness);
        generator.setScale(scale, 0.4f);
        generator.setForce(force, 0.3f);
        generator.setLifetime(lifetime, 0.3f);
        generator.setImpactVector(drift);
        generator.spawn();
    }
}

void ConquestMapView::updateEffects(World& world, const ConquestSession& session) {
    const float now = world.particleEngine().time();
    const float delta = std::clamp(now - m_effectTime, 0.0f, 0.1f);
    m_effectTime = now;
    const auto frame = frameOf(session);
    if (m_effectFrameSet) {
        const auto change = mapspace::change({m_effectCenter, m_effectZoom}, frame);
        world.particleEngine().transformParticles(change.scale, change.translation);
        for (auto& hit : m_hits)
            hit.position = hit.position * change.scale + change.translation;
    }
    m_effectCenter = frame.center;
    m_effectZoom = frame.zoom;
    m_effectFrameSet = true;
    if (delta <= 0.0f) return;

    // The sun: sparks leave its surface, and now and then a flare arches over it and falls back.
    {
        constexpr float PI = 3.14159265f;
        using S = MapEffectSettings;
        const auto flare = [&](std::size_t field) { return m_effects->value(S::SunFlares, field); };
        const auto spark = [&](std::size_t field) { return m_effects->value(S::SunSparks, field); };
        const Node* sun = nullptr;
        for (const auto& entry : session.world().nodes())
            if (entry.second.kind == NodeKind::Sun) sun = &entry.second;
        if (sun) {
            const auto center = mapspace::toWorld(sun->position, frame);
            const float radius = 11.0f * VoxelScale * frame.zoom;
            // Flares reach out as far as the corona does.
            float reach = radius * 2.2f;
            for (const auto& entry : session.world().nodes())
                if (entry.second.kind == NodeKind::Biome && entry.second.biome == BiomeType::Corona)
                    reach = std::max(reach, entry.second.extent * mapspace::unit() * frame.zoom);
            const auto onCircle = [&](float angle, float distance) {
                return center + glm::vec3(std::cos(angle), 0.0f, std::sin(angle)) * distance;
            };

            const float sparkRate = spark(S::SparkRate);
            if (sparkRate > 0) {
                // A long frame spawns a few at most, so a stall does not release a burst.
                m_sunTimer = std::min(m_sunTimer + delta, 4.0f / sparkRate);
                for (; m_sunTimer >= 1.0f / sparkRate; m_sunTimer -= 1.0f / sparkRate) {
                    const float angle = random(0.0f, 2.0f * PI);
                    const glm::vec3 out(std::cos(angle), 0.0f, std::sin(angle));
                    puff(world, onCircle(angle, radius * 1.02f), out * spark(S::SparkSpeed) * random(0.67f, 1.33f) * frame.zoom,
                        random(0, 1) > 0.5f ? 0xffb347 : 0xffe066, 1.0f, 1, spark(S::SparkSize) * frame.zoom, 0.1f,
                        spark(S::SparkLife));
                }
            }

            m_flareTimer -= delta;
            if (m_flareTimer <= 0 && m_flares.size() < static_cast<std::size_t>(flare(S::FlareCount))) {
                const float shortest = flare(S::FlareIntervalMin);
                m_flareTimer = random(shortest, std::max(shortest, flare(S::FlareIntervalMax)));
                const float span = glm::radians(flare(S::FlareSpan)) * random(0.6f, 1.4f) * (random(0, 1) > 0.5f ? 1.0f : -1.0f);
                const float height = std::min(1.0f, flare(S::FlareReach) / 100.0f * random(0.55f, 1.45f));
                m_flares.push_back({random(0.0f, 2.0f * PI), span, height, 0.0f,
                    flare(S::FlareDuration) * random(0.8f, 1.25f), 0});
            }
            const int samples = static_cast<int>(flare(S::FlareDetail));
            for (auto it = m_flares.begin(); it != m_flares.end();) {
                it->age += delta;
                const int upTo = std::min(samples, int(it->age / it->duration * float(samples)));
                for (; it->emitted < upTo; ++it->emitted) {
                    const float t = (float(it->emitted) + 0.5f) / float(samples);
                    const float angle = it->angle + it->span * t;
                    const float lift = std::sin(PI * t);
                    const glm::vec3 out(std::cos(angle), 0.0f, std::sin(angle));
                    // Hot white-yellow at the feet, deeper orange where the loop peaks.
                    const int color = lift > 0.75f ? 0xff8a2a : lift > 0.35f ? 0xffb347 : 0xfff1a8;
                    puff(world, onCircle(angle, radius * 1.03f + (reach - radius * 1.03f) * it->height * lift),
                        out * random(2.0f, 8.0f) * frame.zoom, color, 1.0f, 1, flare(S::FlareSize) * frame.zoom, 0.05f,
                        flare(S::FlareTrail) / 100.0f * it->duration);
                }
                it = it->age >= it->duration ? m_flares.erase(it) : it + 1;
            }
        }
    }

    // Exhaust behind every fleet under way.
    m_trailTimer += delta;
    if (m_trailTimer > 0.05f) {
        m_trailTimer = 0;
        for (const auto& entry : m_fleets) {
            const auto* fleet = session.world().fleet(entry.first);
            if (!fleet || !fleet->moving || session.fleetReveal(entry.first) < 1.0f) continue;
            const glm::vec3 direction = glm::normalize(glm::vec3(fleet->heading.x, 0.0f, fleet->heading.y) + glm::vec3(1e-4f));
            puff(world, mapspace::toWorld(fleet->position, frame) - direction * (ShipDiameter * 0.5f), -direction * 18.0f,
                0x66aaff, 0.9f, 1, 2.0f, 0.2f, 0.7f);
        }
    }

    // Fleets locked in a fight trade tracers; each shot ends in a burst of voxels on the target.
    m_shotTimer += delta;
    if (m_shotTimer > 0.11f) {
        m_shotTimer = 0;
        std::vector<std::pair<const Fleet*, const Fleet*>> duels;
        for (const auto& combat : session.world().pendingCombats()) {
            const auto* first = session.world().fleet(combat.first);
            const auto* second = session.world().fleet(combat.second);
            if (first && second && session.fleetVisible(combat.first) && session.fleetVisible(combat.second))
                duels.emplace_back(first, second);
        }
        // Fights of the world: every fleet in one shoots at one of another faction's.
        for (const auto& entry : session.world().fleets()) {
            const auto& fleet = entry.second;
            if (fleet.state != FleetState::InCombat || !fleet.engagement) continue;
            const Fleet* enemy = nullptr;
            for (const auto& other : session.world().fleets())
                if (other.second.engagement == fleet.engagement && other.first != entry.first &&
                    majorFaction(other.second.faction) != majorFaction(fleet.faction) && (!enemy || (m_shots + other.first) % 3 == 0))
                    enemy = &other.second;
            if (enemy && !fleet.player && session.fleetVisible(entry.first) && session.fleetVisible(enemy->id))
                duels.emplace_back(&fleet, enemy);
        }
        for (const auto& duel : duels) {
            const auto* first = duel.first;
            const auto* second = duel.second;
            const bool swap = (m_shots++ & 1) != 0;
            const auto* shooter = swap ? second : first;
            const auto* target = swap ? first : second;
            const glm::vec3 offset(random(-12.0f, 12.0f), 0.0f, random(-12.0f, 12.0f));
            const auto from = mapspace::toWorld(shooter->position, frame) + offset;
            auto to = mapspace::toWorld(target->position, frame) + glm::vec3(random(-12.0f, 12.0f), 0.0f, random(-12.0f, 12.0f));
            glm::vec3 line = to - from;
            // Fleets that sit on one spot still shoot across a visible distance.
            if (glm::length(line) < 45.0f) {
                const float angle = random(0.0f, 6.2831853f);
                line = glm::vec3(std::cos(angle), 0.0f, std::sin(angle)) * 45.0f;
                to = from + line;
            }
            constexpr float Flight = 0.3f;
            const auto color = shooter->player ? 0x4dd8ff : rgb(factionColor(shooter->faction));
            puff(world, from, line / Flight, color, 1.0f, 1, 2.2f, 0.0f, Flight);
            m_hits.push_back({now + Flight, to});
        }
    }
    for (auto it = m_hits.begin(); it != m_hits.end();) {
        if (it->time > now) { ++it; continue; }
        puff(world, it->position, glm::vec3(0), 0xffb040, 1.0f, 7, 2.0f, 3.0f, 0.5f);
        puff(world, it->position, glm::vec3(0), 0xffffff, 1.0f, 2, 1.5f, 4.0f, 0.3f);
        it = m_hits.erase(it);
    }
    if (m_hits.size() > 200) m_hits.clear();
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
    for (auto it = m_docks.begin(); it != m_docks.end();) {
        if (!restarted && session.world().node(it->first) && session.nodeShown(*session.world().node(it->first))) { ++it; continue; }
        remove(world, it->second.object);
        it = m_docks.erase(it);
    }
    if (restarted) {
        for (auto& entry : m_fleets) remove(world, entry.second.object);
        m_fleets.clear();
    }
    for (const auto& entry : session.world().nodes()) syncNode(world, session, entry.second);
    std::set<FleetId> alive;
    for (const auto& entry : session.world().fleets()) {
        if (entry.second.docked || !session.fleetVisible(entry.first)) continue;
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
    updateEffects(world, session);
}

}
