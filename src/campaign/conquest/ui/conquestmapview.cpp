#include "voxel/voxelclusterbounds.h"
#include "conquestmapview.h"

#include <algorithm>
#include <cmath>
#include <climits>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>

#include <glm/gtc/quaternion.hpp>

#include "campaign/conquest/conquestmaplighting.h"
#include "campaign/conquest/conquestsession.h"
#include "collision/collisiondetector.h"
#include "collision/collisionfilter.h"
#include "conquestmapfleets.h"
#include "conquestmapspace.h"
#include "conquestmodels.h"
#include <GLFW/glfw3.h>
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

using namespace models;

namespace {
    constexpr float VoxelScale = 5.0f;
    // Rocks and wreckage are made of cells this big, much finer than the ones of the bodies, so that a whole
    // rock is about as big as a ship.
    constexpr float RockScale = 2.1f, WreckageScale = 1.5f, DustScale = 1.3f;

    constexpr float NominalPerMapUnit = 71.6f;   // voxels of the map's 358 world units per map unit at VoxelScale 5

    // Voxel radius a body is built with and the scale that keeps its size on the map the same.
    int bodyRadius(const Node& node, bool fine) {
        const float nominal = std::max(node.radius, 0.04f) * NominalPerMapUnit;
        return std::clamp(int(std::lround(nominal * (fine ? 2.0f : 1.0f))), 4, fine ? 26 : 14);
    }
    float bodyScale(const Node& node, bool fine) {
        return std::max(node.radius, 0.04f) * NominalPerMapUnit / float(bodyRadius(node, fine));
    }

    // The ice and dust of a planet's ring: fine grains in thin bands that bend around the planet.
    Cells dust(const Node& node) {
        static const std::uint32_t palette[3] = {0xd8cfae, 0xb8b090, 0xf0e8cc};
        const float radius = node.extent * NominalPerMapUnit * VoxelScale / DustScale;
        const float planet = std::max(node.orbit.radiusX, node.extent) * NominalPerMapUnit * VoxelScale / DustScale;
        Cells cells;
        for (std::uint32_t i = 0; cells.voxels.size() < 420 && i < 6000; ++i) {
            const auto noise = hash(i * 2654435761U + node.id);
            const float x = (float(noise & 0xfff) / 2047.5f - 1.0f) * radius, z = (float((noise >> 12) & 0xfff) / 2047.5f - 1.0f) * radius;
            const float distance = glm::length(glm::vec2(x, z)) / radius;
            const float band = std::sin((glm::length(glm::vec2(x, z + planet)) - planet) * 0.2f);
            // Denser in the bands and the middle, with stray grains between them.
            const float stray = float(hash(noise) & 0xff) / 255.0f;
            if (distance > 1.0f || 0.5f + 0.5f * band < stray + 0.5f * distance * distance) continue;
            cells.add({int(std::lround(x)), int(noise >> 31), int(std::lround(z))}, scale(palette[noise % 3], 0.6f + 0.4f * float((noise >> 24) & 0xf) / 15.0f));
        }
        if (cells.voxels.empty()) cells.add({0, 0, 0}, palette[0]);
        return cells;
    }

    // Regions that are drawn as separate pieces which float and tumble on their own.
    bool isField(const Node& node) {
        return node.kind == NodeKind::Belt || (node.kind == NodeKind::Biome && (node.biome == BiomeType::AsteroidField ||
            node.biome == BiomeType::DebrisField || node.biome == BiomeType::Trojan));
    }

    // A landing pad on a short arm; its lit end (local -z) points at the sun.
    Cells dock() {
        Cells cells;
        const std::uint32_t hull = 0xaab4c0, pad = 0x3d5f8f, light = 0xffd86b, stripe = 0xe8ecf2;
        for (int z = 0; z <= 4; ++z) cells.add({0, 0, z}, hull);
        for (int x = -2; x <= 2; ++x) for (int z = -5; z <= -1; ++z) cells.add({x, 0, z}, (x == 0 || z == -3) ? stripe : pad);
        for (const int x : {-2, 2}) for (const int z : {-5, -1}) cells.add({x, 1, z}, light);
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

}

// The objects belong to the World scenario that was just loaded, which owns and clears them.
void ConquestMapView::clear() {
    m_nodes.clear();
    m_docks.clear();
    m_fleets.clear();
    m_hits.clear();
    m_flares.clear();
    m_fields.clear();
    m_storms.clear();
    m_effectFrameSet = false;
}

namespace {
    mapspace::Frame frameOf(const ConquestSession& session) { return {session.viewCenter(), session.viewZoom()}; }

    constexpr float SunBase = 0.5f;
}

void ConquestMapView::syncField(World& world, const ConquestSession& session, const Node& node) {
    auto& rocks = m_fields[node.id];
    if (!session.nodeShown(node)) {
        for (auto& piece : rocks) remove(world, piece.object);
        rocks.clear();
        return;
    }
    const auto frame = frameOf(session);
    if (rocks.empty()) {
        std::mt19937 random(node.id * 7919u + 11u);
        const auto between = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(random); };
        const bool wrecks = node.biome == BiomeType::DebrisField;
        const int count = std::clamp(int(14.0f + 26.0f * node.extent), 16, 42);
        for (int i = 0; i < count; ++i) {
            // A few big ones and many small ones; the big ones stay further in.
            const float share = float(i) / float(count);
            const int radius = share < 0.12f ? 7 : share < 0.35f ? 5 : share < 0.65f ? 3 : 2;
            const float angle = between(0.0f, 6.2831853f);
            // A belt leaves room in its middle for the bases that circle there.
            const float inner = node.kind == NodeKind::Belt ? std::min(0.19f, node.extent * 0.6f) : 0.0f;
            const float reach = inner + (node.extent - inner) * std::sqrt(between(0.0f, 1.0f)) * (radius > 3 ? 0.75f : 1.0f);
            Piece piece;
            piece.offset = glm::vec2(std::cos(angle), std::sin(angle)) * reach;
            piece.size = (wrecks ? WreckageScale * between(0.5f, 1.0f) : RockScale) * between(0.85f, 1.15f);
            piece.axis = glm::normalize(glm::vec3(between(-1, 1), between(-1, 1), between(-1, 1)) + glm::vec3(0.01f));
            piece.angle = between(0.0f, 6.2831853f);
            piece.spin = between(0.03f, 0.16f) * (radius > 3 ? 0.6f : 1.4f) * (between(0, 1) < 0.5f ? -1.0f : 1.0f);
            const auto& cells = wrecks ? wreckage(random()) : rock(radius, random());
            auto* object = makeObject(world, cells, piece.size, mapspace::toWorld(node.position + piece.offset, frame), node.name.c_str());
            spawn(world, object);
            piece.object = makeHandle(object);
            rocks.push_back(piece);
        }
    }
    for (auto& piece : rocks) {
        auto& object = *piece.object.get();
        object.transform().setScale(piece.size * frame.zoom);
        object.transform().setOrientation(glm::angleAxis(piece.angle + piece.spin * session.world().time(), piece.axis));
        auto where = mapspace::toWorld(node.position + piece.offset, frame);
        where.y -= 4.0f;   // below the ships that pass through
        move(object, where);
    }
}

void ConquestMapView::syncNode(World& world, const ConquestSession& session, const Node& node) {
    if (MapStorms::isCloud(node)) return;   // drawn by MapCloudRenderer
    if (isField(node)) {
        syncField(world, session, node);
        return;
    }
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
        case NodeKind::Planet: cells = planet(node.id, node.look, bodyRadius(node, fine)); break;
        case NodeKind::Moon: cells = planet(node.id + 1, node.id % 2 ? 2 : 7, 5); break;
        case NodeKind::Biome:
            cells = dust(node);
            break;
        case NodeKind::Station: cells = baseLayout(node.base); break;
        case NodeKind::Belt: break;   // a field
        case NodeKind::JumpPoint: cells = jumpPoint(); emissive = 1.0f; break;
        case NodeKind::Wreck: cells = wreckage(node.id * 4 + 3); break;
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
    if (node.kind == NodeKind::Wreck) size *= 0.28f;
    if (node.kind == NodeKind::Planet) size *= bodyScale(node, fine);
    if (biome) size = DustScale * frame.zoom;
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
    if (biome) {
        where.y -= 4.0f;   // dust lies below everything else
        // The bands bend around the planet, which dust() puts at -Z.
        if (const auto* planet = session.world().node(node.orbit.parent)) {
            const auto away = node.position - planet->position;
            object->transform().setOrientation(glm::angleAxis(std::atan2(away.x, away.y), glm::vec3(0, 1, 0)));
        }
    }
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

void ConquestMapView::syncFleet(World& world, const ConquestSession& session, FleetId id, const Fleet& fleet, glm::vec2 place) {
    auto& entry = m_fleets[id];
    const auto& hull = mapfleets::leadHull(session, id);
    const std::string key = hull.key;
    const auto hullTag = std::uint32_t(std::hash<std::string>()(key));
    if (!entry.object.valid() || entry.tag != hullTag) {
        remove(world, entry.object);
        std::unique_ptr<Ship> ship(WorldObjectBuilder(key, world).buildShip());
        entry.diameter = std::max(1.0f, ship->bounds().minimalGridSphere().radius() * 2.0f);
        // A little light of its own, so that grey hulls stand out from the dark.
        ship->setEmissiveness(0.22f);
        ship->setCollisionFilter(new CollisionFilter(ship.get(), 0));
        Ship* raw = ship.release();
        spawn(world, raw);
        entry.object = makeHandle<WorldObject>(raw);
        entry.tag = hullTag;
    }
    const auto frame = frameOf(session);
    entry.span = mapfleets::shipSpan(frame.zoom) * mapfleets::classFactor(hull.archetype) * mapspace::unit() / mapspace::Scale;
    entry.place = place;
    entry.object.get()->transform().setScale(entry.span / entry.diameter);
    entry.object.get()->transform().setOrientation(
        glm::angleAxis(std::atan2(-fleet.heading.x, -fleet.heading.y), glm::vec3(0, 1, 0)));
    move(*entry.object.get(), mapspace::toWorld(place, frame));
    // A fleet at the edge of detection fades in rather than appearing; far out only its emblem is left.
    entry.object.get()->setFade(session.fleetReveal(id) * mapfleets::shipFade(frame.zoom));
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
    m_storms.update(session, *m_effects, delta, m_random);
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
            if (!fleet || !fleet->moving || session.fleetReveal(entry.first) < 1.0f || mapfleets::shipFade(frame.zoom) < 1.0f) continue;
            const glm::vec3 direction = glm::normalize(glm::vec3(fleet->heading.x, 0.0f, fleet->heading.y) + glm::vec3(1e-4f));
            puff(world, mapspace::toWorld(entry.second.place, frame) - direction * (entry.second.span * 0.45f), -direction * 18.0f,
                0x66aaff, 0.7f, 1, 2.0f, 0.2f, 0.6f);
        }
    }

    // Fleets locked in a fight trade a shot about once a second. The overlay marks every fight; the shots are only
    // shown of those close to the player or under the mouse.
    m_shotTimer += delta;
    if (m_shotTimer > 0.3f) {
        m_shotTimer = 0;
        constexpr float ShotChance = 0.3f, NearFight = 0.35f, HoverReach = 0.06f;
        const auto own = session.playerFleet();
        const auto* ours = own ? session.world().fleet(*own) : nullptr;
        glm::vec2 pointer(-10.0f);
        float aspect = 1.0f;
        if (GLFWwindow* window = glfwGetCurrentContext()) {
            double x = 0, y = 0;
            int width = 1, height = 1;
            glfwGetCursorPos(window, &x, &y);
            glfwGetWindowSize(window, &width, &height);
            pointer = glm::vec2(x / std::max(width, 1), y / std::max(height, 1));
            aspect = float(std::max(width, 1)) / float(std::max(height, 1));
        }
        const auto followed = [&](FleetId id) {
            const auto found = m_fleets.find(id);
            if (found == m_fleets.end()) return false;
            if (ours && glm::length(found->second.place - ours->position) < NearFight) return true;
            const auto at = mapspace::toScreen(found->second.place, aspect, frame);
            return glm::length((at - pointer) * glm::vec2(aspect, 1.0f)) < HoverReach;
        };
        std::vector<std::pair<FleetId, FleetId>> duels;
        for (const auto& combat : session.world().pendingCombats()) duels.emplace_back(combat.first, combat.second);
        // One pair of opponents for every fight of the world.
        std::map<std::uint32_t, std::vector<const Fleet*>> fights;
        for (const auto& entry : session.world().fleets())
            if (entry.second.state == FleetState::InCombat && entry.second.engagement && !entry.second.player)
                fights[entry.second.engagement].push_back(&entry.second);
        for (const auto& fight : fights) {
            const auto* shooter = fight.second[m_random() % fight.second.size()];
            for (const auto* other : fight.second)
                if (majorFaction(other->faction) != majorFaction(shooter->faction)) {
                    duels.emplace_back(shooter->id, other->id);
                    break;
                }
        }
        for (auto duel : duels) {
            if (random(0, 1) > ShotChance || (!followed(duel.first) && !followed(duel.second)) || mapfleets::shipFade(frame.zoom) < 1.0f) continue;
            if (m_shots++ & 1) std::swap(duel.first, duel.second);
            const auto from = m_fleets.find(duel.first), to = m_fleets.find(duel.second);
            if (from == m_fleets.end() || to == m_fleets.end()) continue;
            const auto* shooter = session.world().fleet(duel.first);
            const auto start = mapspace::toWorld(from->second.place, frame), end = mapspace::toWorld(to->second.place, frame);
            constexpr float Flight = 0.3f;
            const auto color = shooter->player ? 0x4dd8ff : rgb(factionColor(shooter->faction));
            puff(world, start, (end - start) / Flight, color, 0.8f, 1, 2.2f, 0.0f, Flight);
            m_hits.push_back({now + Flight, end});
        }
    }
    for (auto it = m_hits.begin(); it != m_hits.end();) {
        if (it->time > now) { ++it; continue; }
        puff(world, it->position, glm::vec3(0), 0xffb040, 0.8f, 3, 1.8f, 3.0f, 0.35f);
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
    for (auto it = m_fields.begin(); it != m_fields.end();) {
        if (!restarted && session.world().node(it->first)) { ++it; continue; }
        for (auto& piece : it->second) remove(world, piece.object);
        it = m_fields.erase(it);
    }
    if (restarted) {
        m_storms.clear();
        for (auto& entry : m_fleets) remove(world, entry.second.object);
        m_fleets.clear();
    }
    for (const auto& entry : session.world().nodes()) syncNode(world, session, entry.second);
    std::set<FleetId> alive;
    for (const auto& entry : mapfleets::places(session)) {
        alive.insert(entry.first);
        syncFleet(world, session, entry.first, *session.world().fleet(entry.first), entry.second);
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
