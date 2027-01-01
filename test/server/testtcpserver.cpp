#include <bandit/bandit.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <sstream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <typeinfo>
#include <vector>

#include "ai/basictasks/fighttask.h"
#include "ai/character.h"
#include "campaign/campaign.h"
#include "client/tcpclient.h"
#include "client/inputpredictor.h"
#include "equipment/engineslot.h"
#include "equipment/hardpoint.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weapons/gun.h"
#include "equipment/weapons/rocket.h"
#include "equipment/rocketbay.h"
#include "geometry/speed.h"
#include "missions/missionsystem.h"
#include "missions/mission.h"
#include "physics/physics.h"
#include "property/property.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "resource/worldobjectbuilder.h"
#include "campaign/conquest/conquestcombatscenario.h"
#include "scenarios/weaponrangescenario.h"
#include "server/tcpserver.h"
#include "simulation/simulationsession.h"
#include "voxel/specialvoxels/energygeneratorvoxel.h"
#include "utils/simulationtickrunner.h"
#include "voxel/voxel.h"
#include "voxel/voxelaimselection.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/specialvoxels/engineslotvoxel.h"
#include "voxel/specialvoxels/crewvoxel.h"
#include "equipment/weapons/bullet.h"
#include "equipment/weaponcatalog.h"
#include "equipment/weapontuning.h"
#include "resource/colorcoder.h"
#include "resource/weaponbuilder.h"
#include "resource/shieldbuilder.h"
#include "world/handler/mover.h"
#include "world/handler/splash.h"
#include "world/god.h"
#include "world/helper/damageimpact.h"
#include "world/helper/effecteventqueue.h"
#include "factions/factionmatrix.h"
#include "world/world.h"
#include "worldobject/helper/hardpointaimhelper.h"
#include "worldobject/ship.h"
#include "world/worldlogic.h"
#include "worldobject/worldobjectcomponents.h"

using namespace bandit;

namespace {
    void loadSimulationData() {
        PropertyManager::instance()->load("data/config.ini");
        PropertyManager::instance()->load("data/voxels.ini", "voxels");
        PropertyDirectory("data/worldobjects").read();
        PropertyDirectory("data/equipment/engines").read();
        PropertyDirectory("data/equipment/shields").read();
        PropertyDirectory("data/equipment/weapons").read();
        PropertyDirectory("data/equipment/projectiles").read();
    }

    struct WorldResetGuard {
        ~WorldResetGuard() {
            World::reset(false);
        }
    };

    // Loopback delivery is not immediate on every platform; retry a poll step
    // until the expected state is observed.
    template<typename Step, typename Done>
    // Steps until the condition holds. `attempts` is the minimum number of 1 ms steps; the wait also lasts
    // at least ten real seconds, so a loaded machine does not turn slow packets into failures.
    bool pollUntil(Step step, Done done, int attempts = 500) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        for (int attempt = 0; !done() && (attempt < attempts || std::chrono::steady_clock::now() < deadline); ++attempt) {
            step();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return done();
    }

    // Spawns player-controlled ships for tests that drive weapons through a session.
    std::vector<voxellancer::protocol::EntityId> createPilots(World& world, std::size_t count,
                                                              const char* definition = "bolt") {
        std::vector<Ship*> ships;
        for (std::size_t index = 0; index < count; ++index) {
            Ship* ship = WorldObjectBuilder(definition, world).buildShip();
            ship->setPlayerControlled(true);
            ship->transform().setPosition(glm::vec3(static_cast<float>(index) * 200.0f, 0, 0));
            ship->info().setName("Pilot " + std::to_string(index + 1));
            world.god().scheduleSpawn(ship);
            ships.push_back(ship);
        }
        world.god().spawn();
        std::vector<voxellancer::protocol::EntityId> actors;
        for (Ship* ship : ships) {
            const auto id = world.entityId(ship);
            if (!id) throw std::runtime_error("Could not spawn a test pilot ship.");
            actors.push_back(*id);
        }
        return actors;
    }

    // Answers every action of a player by asking for the content of one ship to be sent again.
    class RefreshingCampaign : public Campaign {
    public:
        explicit RefreshingCampaign(EntityId ship) : m_ship(ship) {}
        void update() override {}
        bool contains(EntityId) const override { return true; }
        void removePlayer(EntityId) override {}
        bool combatActive() const override { return true; }
        EntityId controlledActor(EntityId player) const override { return player; }
        EntityId viewActor(EntityId player) const override { return player; }
        bool isHostile(EntityId) const override { return false; }
        bool handleAction(EntityId, const std::uint8_t*, std::size_t, std::vector<EntityId>& refresh) override {
            refresh.push_back(m_ship);
            return true;
        }
        std::vector<std::uint8_t> statusPacket(EntityId) const override {
            return {voxellancer::protocol::ProtocolVersion, 15};
        }
    private:
        EntityId m_ship;
    };

    // Projectile hull damage is data-tuned (base gun = one 50 HP block); these tests
    // keep their arithmetic on the original scale.
    float legacyDamageScale(const std::string& key) {
        return key.rfind("pulselaser", 0) == 0 ? 0.2f : 0.4f;
    }

    WeaponProfile legacyProfile(const std::string& key) {
        auto profile = WeaponProfile::load(key);
        profile.normal *= legacyDamageScale(key);
        profile.armor *= legacyDamageScale(key);
        return profile;
    }

    void shootProfile(World& world, const std::string& key, const glm::vec3& origin,
        float deltaSec = 0.1f, const WeaponProfile* profile = nullptr) {
        auto* bullet = WorldObjectBuilder(key, world).buildBullet();
        if (profile) bullet->profile = *profile;
        else { bullet->profile.normal *= legacyDamageScale(key); bullet->profile.armor *= legacyDamageScale(key); }
        bullet->transform().setPosition(origin);
        bullet->physics().setSpeed(Speed(glm::vec3(0,0,-bullet->profile.speed),glm::vec3(0)));
        world.god().scheduleSpawn(bullet);
        world.god().spawn();
        Mover(world).moveProfiledProjectiles(deltaSec);
        world.god().remove();
    }

    WorldObject* blockTarget(World& world, int count, bool armor = false) {
        auto* target = new WorldObject();
        target->setWorld(world);
        for (int z = 0; z < count; ++z) {
            auto* voxel = new Voxel(glm::ivec3(10,10,20-z),0x778899,armor ? 3.0f : 1.0f,
                armor ? 150.0f : 50.0f);
            voxel->setArmored(armor);
            target->addVoxel(voxel);
        }
        world.god().scheduleSpawn(target);
        world.god().spawn();
        return target;
    }
}

namespace {
    float pulseScatterCos() {
        // Manual-aim checks tolerate the pulse repeater's scatter cone plus spawn offset.
        return std::cos(glm::radians(Property<float>::get("pulselaser_bullet.impact.scatter") + 0.05f));
    }
}

go_bandit([]() {
    describe("TCP simulation client and server", [&]() {
        it("preserves byte ordering, backpressure and disconnects in an in-process stream", []() {
            auto streams = LocalStream::createPair();
            std::vector<std::uint8_t> data(1024 * 1024 + 10, 42);
            std::size_t count = 0;
            AssertThat(streams.first->send(data.data(), data.size(), count),
                Equals(LocalStream::Status::Done));
            AssertThat(count, Equals(std::size_t(1024 * 1024)));
            AssertThat(streams.first->send(data.data(), 1, count),
                Equals(LocalStream::Status::NotReady));
            std::array<std::uint8_t, 4> received{};
            AssertThat(streams.second->receive(received.data(), received.size(), count),
                Equals(LocalStream::Status::Done));
            AssertThat(count, Equals(received.size()));
            AssertThat(received[0], Equals(std::uint8_t(42)));
            AssertThat(streams.first->send(data.data(), 4, count),
                Equals(LocalStream::Status::Done));
            AssertThat(count, Equals(std::size_t(4)));
            streams.second->disconnect();
            AssertThat(streams.first->send(data.data(), 1, count),
                Equals(LocalStream::Status::Disconnected));
            AssertThat(streams.first->receive(received.data(), received.size(), count),
                Equals(LocalStream::Status::Disconnected));
        });

        it("resends the content of a known ship although nothing new came into view", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World& world = *World::instance(World::Mode::Server);
            const auto actor = createPilots(world, 1).front();
            SimulationSession session(world);
            auto streams = LocalStream::createPair();
            TcpServer server(world, session, 0, 650.0f, actor, 0, std::move(streams.first));
            server.enableCampaign(std::make_unique<RefreshingCampaign>(actor));

            std::vector<std::uint8_t> bytes;
            const auto countContents = [&]() {
                for (int step = 0; step < 10; ++step) {
                    session.advance(SimulationTickRunner::TickDurationSeconds);
                    server.poll();
                    std::array<std::uint8_t, 4096> buffer{};
                    std::size_t received = 0;
                    while (streams.second->receive(buffer.data(), buffer.size(), received) ==
                            LocalStream::Status::Done && received > 0)
                        bytes.insert(bytes.end(), buffer.begin(), buffer.begin() + received);
                }
                int contents = 0;
                std::size_t offset = 0;
                while (bytes.size() - offset >= 4) {
                    const std::size_t size = bytes[offset] | bytes[offset + 1] << 8 |
                        bytes[offset + 2] << 16 | bytes[offset + 3] << 24;
                    if (bytes.size() - offset < 4 + size) break;
                    voxellancer::protocol::EntityContentSnapshot content;
                    if (voxellancer::protocol::decodeEntityContent(bytes.data() + offset + 4, size, content) ==
                            voxellancer::protocol::DecodeError::None && content.id == actor) ++contents;
                    offset += 4 + size;
                }
                bytes.erase(bytes.begin(), bytes.begin() + offset);
                return contents;
            };
            AssertThat(countContents(), Equals(1));
            AssertThat(countContents(), Equals(0));

            const std::array<std::uint8_t, 6> action{2, 0, 0, 0, voxellancer::protocol::ProtocolVersion, 14};
            std::size_t sent = 0;
            AssertThat(streams.second->send(action.data(), action.size(), sent), Equals(LocalStream::Status::Done));
            AssertThat(countContents(), Equals(1));
            AssertThat(server.clientCount(), Equals(std::size_t(1)));
        });

        it("drops effect events that nobody fetches instead of failing", []() {
            EffectEventQueue<int> queue;
            for (int i = 0; i < 5000; ++i) queue.push(i);
            const auto events = queue.drain();
            AssertThat(events.size(), Equals(std::size_t(4096)));
            AssertThat(events.front(), Equals(0));
            queue.push(7);
            AssertThat(queue.drain().size(), Equals(std::size_t(1)));
        });

        it("tunes fitted guns live and restores their starting configuration", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            WeaponRangeScenario range(world);
            range.load();
            for (std::size_t i = 0; i < WeaponRangeScenario::GunCount; ++i) {
                range.selectGun(i);
                WeaponTuning tuning(WeaponRangeScenario::gunKey(i));
                for (std::size_t field = 0; field < tuning.fields().size(); ++field) {
                    AssertThat(tuning.fields()[field].property.find("penetration"),
                        Equals(std::string::npos));
                    tuning.set(field, tuning.value(field));
                }
                tuning.set(0, 900);
                tuning.set(1, 0.25f);
                tuning.refresh(world);
                Gun* gun = nullptr;
                for (const auto& mount : range.playerShip()->components().hardpoints())
                    if (mount->weapon()) gun = dynamic_cast<Gun*>(mount->weapon().get());
                AssertThat(gun != nullptr, IsTrue());
                AssertThat(gun->bulletSpeed(), Equals(900.0f));
                AssertThat(gun->cooldownTime(), Equals(0.25f));
                tuning.set(7, 3);
                tuning.set(8, 3);
                tuning.set(9, 2);
                tuning.set(10, 0.5f);
                tuning.set(5, 80);
                // A splash gun shows its centre damage; the stored total is that times the blast normalization.
                const float total = tuning.splash() ? 80 * splash::normalization(3, 2) : 80.0f;
                AssertThat(tuning.value(5), EqualsWithDelta(80.0f, 0.01f));
                AssertThat(tuning.totalDamage(), EqualsWithDelta(total, 0.01f));
                AssertThat(tuning.value(7), Equals(3.0f));
                tuning.refresh(world);
                AssertThat(gun->profile().armor, EqualsWithDelta(total, 0.01f));
                AssertThat(gun->profile().pellets, Equals(3));
                AssertThrows(std::invalid_argument, tuning.set(7, 1.5f));
                const auto count = world.worldObjects().size();
                const auto before = world.worldObjects();
                gun->fireAtPoint(range.targetShip()->position(),false);
                world.god().spawn();
                AssertThat(world.worldObjects().size(), Equals(count + 3));
                AssertThat(world.worldObjects().size(), Equals(count + 3));
                for (auto* object : world.worldObjects()) {
                    if (object->objectType() != WorldObjectType::Bullet) continue;
                    if (before.count(object)) continue;
                    const auto* bullet = static_cast<Bullet*>(object);
                    AssertThat(bullet->profile.normal, EqualsWithDelta(total, 0.01f));
                    AssertThat(bullet->profile.speed, Equals(900.0f));
                    AssertThat(bullet->profile.radius, Equals(3.0f));
                    AssertThat(bullet->profile.propagationAngle, Equals(2.0f));
                    AssertThat(bullet->profile.propagationFraction, Equals(0.5f));
                }
                if (!tuning.splash())
                    AssertThat(WeaponProfile::load(gun->projectileName()).normal,
                        Equals(tuning.fields()[5].initial));
                AssertThrows(std::invalid_argument, tuning.set(0, 0));
                AssertThrows(std::invalid_argument, tuning.set(0, std::numeric_limits<float>::quiet_NaN()));
                tuning.reset();
                tuning.refresh(world);
                AssertThat(gun->bulletSpeed(), Equals(tuning.fields()[0].initial));
                AssertThat(gun->cooldownTime(), Equals(tuning.fields()[1].initial));
            }
        });

        it("uses a live tuning edit for the very next shot without rewriting in-flight damage", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            WeaponRangeScenario range(world);
            range.load();
            Gun* gun = nullptr;
            for (const auto& mount : range.playerShip()->components().hardpoints())
                if (mount->weapon()) gun = dynamic_cast<Gun*>(mount->weapon().get());
            AssertThat(gun != nullptr,IsTrue());
            WeaponTuning tuning("pulselaser");
            tuning.set(5,80);
            tuning.refresh(world);
            gun->fireAtPoint(range.targetShip()->position(),false);
            world.god().spawn();
            Bullet* first = nullptr;
            for (auto* object : world.worldObjects())
                if (object->objectType() == WorldObjectType::Bullet) first = static_cast<Bullet*>(object);
            AssertThat(first != nullptr,IsTrue());
            tuning.set(5,120);
            tuning.set(0,450);
            tuning.refresh(world);
            gun->update(1);
            gun->fireAtPoint(range.targetShip()->position(),false);
            world.god().spawn();
            int next = 0;
            for (auto* object : world.worldObjects()) {
                if (object->objectType() != WorldObjectType::Bullet || object == first) continue;
                const auto* bullet = static_cast<Bullet*>(object);
                AssertThat(bullet->profile.normal,Equals(120.0f));
                AssertThat(bullet->profile.speed,Equals(450.0f));
                ++next;
            }
            AssertThat(next,Equals(1));
            AssertThat(first->profile.normal,Equals(80.0f));
        });

        it("loads armor-coded hull with normal block durability and density", []() {
            loadSimulationData();
            const TypedVoxel source(glm::ivec3(1), 0x667788, Property<uint32_t>("voxels.armor.type"), 0);
            std::unique_ptr<Voxel> decoded(ColorCoder().newCodedVoxel(source));
            AssertThat(decoded->armored(), IsTrue());
            AssertThat(decoded->hp(), Equals(Property<float>("voxels.default.hp").get()));
            AssertThat(decoded->density(), Equals(Property<float>("voxels.default.density").get()));
            for (std::uint8_t id = 1; id <= WeaponCatalogSize; ++id) {
                const auto profile = catalogWeapon(id).profile;
                AssertThat(profile.armor, Equals(profile.normal));
            }
        });

        it("distributes shield capacity and charge across distinct generator voxels", []() {
            loadSimulationData();
            World world(World::Mode::Server);
            std::unique_ptr<Ship> ship(WorldObjectBuilder("atlas", world).buildShip());
            auto& components = ship->components();
            const float generators = static_cast<float>(components.shieldGenerators().size());
            AssertThat(generators > 2.0f,IsTrue());
            for (const auto* generator : components.shieldGenerators()) {
                for (const auto& mount : components.hardpoints())
                    AssertThat(generator != mount->voxel(),IsTrue());
                for (const auto& engine : components.engineSlots())
                    AssertThat(generator != engine->voxel(),IsTrue());
            }
            auto shield = components.shieldSlots().front()->shield();
            shield->setMaxHP(1000);
            shield->setHP(500);
            ship->removeVoxel(components.shieldGenerators().front());
            AssertThat(shield->maxHP(),EqualsWithDelta(1000.0f*(generators-1)/generators,0.001f));
            AssertThat(shield->hp(),EqualsWithDelta(500.0f*(generators-1)/generators,0.001f));
            ship->removeVoxel(components.shieldGenerators().front());
            AssertThat(shield->maxHP(),EqualsWithDelta(1000.0f*(generators-2)/generators,0.001f));
            AssertThat(shield->hp(),EqualsWithDelta(500.0f*(generators-2)/generators,0.001f));
            auto replacement = std::shared_ptr<Shield>(ShieldBuilder("thinshield").build());
            components.shieldSlots().front()->setShield(replacement);
            AssertThat(replacement->maxHP(),EqualsWithDelta(200.0f*(generators-2)/generators,0.001f));
            while (!components.shieldGenerators().empty())
                ship->removeVoxel(components.shieldGenerators().front());
            replacement->update(100);
            AssertThat(replacement->maxHP(),Equals(0.0f));
            AssertThat(replacement->hp(),Equals(0.0f));
            AssertThat(replacement->depleted(),IsTrue());
        });

        it("equips scenario ship definitions with dedicated shield generators", []() {
            loadSimulationData();
            World world(World::Mode::Server);
            for (const char* definition : {
                    "bolt", "scrapper", "swift", "marauder", "bulwark", "capital"}) {
                std::unique_ptr<Ship> ship(WorldObjectBuilder(definition, world).buildShip());
                AssertThat(ship->shieldType() != ShieldType::None,IsTrue());
                AssertThat(ship->components().shieldSlots().size(),Equals(std::size_t(1)));
                AssertThat(ship->components().shieldSlots().front()->shield() != nullptr,IsTrue());
                AssertThat(ship->components().shieldGenerators().size(),IsGreaterThan(std::size_t(2)));
            }
        });

        it("provides a resettable single-gun range with unlimited firing for every gun", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            WeaponRangeScenario range(world);
            range.load();
            auto* player = range.playerShip();
            auto* target = range.targetShip();
            AssertThat(player != nullptr && target != nullptr,IsTrue());
            AssertThat(target->info().definitionKey(),Equals(std::string("capital")));
            const int initialVoxels = target->voxelCount();
            AssertThat(initialVoxels > 0,IsTrue());
            AssertThat(player->components().weaponEnergyCapacity(),Equals(0.0f));
            const auto targetShield = target->components().shieldSlots().front()->shield();
            AssertThat(targetShield != nullptr,IsTrue());
            const float initialShield = targetShield->hp();
            world.worldLogic().setVoxelReplicationEnabled(true);
            for (const auto& mount : player->components().hardpoints()) {
                if (!mount->weapon()) continue;
                auto* gun = dynamic_cast<Gun*>(mount->weapon().get());
                AssertThat(gun != nullptr,IsTrue());
                gun->fireAtPoint(target->position(),false);
            }
            world.god().spawn();
            Mover(world).moveProfiledProjectiles(1);
            world.god().remove();
            AssertThat(targetShield->hp() < initialShield,IsTrue());
            AssertThat(world.worldLogic().drainVoxelDamageEvents().empty(),IsTrue());
            const std::array<std::string, 8> keys{{
                "pulselaser", "pulselasermk2", "heavyautocannon", "kineticrailgun",
                "plasmamortar", "scattercannon", "disruptor", "barrage"
            }};
            for (std::size_t index = 0; index < keys.size(); ++index) {
                range.selectGun(index);
                Gun* gun = nullptr;
                int equipped = 0;
                for (const auto& mount : player->components().hardpoints()) {
                    if (!mount->weapon()) continue;
                    ++equipped;
                    AssertThat(mount->weapon()->equipmentKey(),Equals(keys[index]));
                    gun = dynamic_cast<Gun*>(mount->weapon().get());
                }
                AssertThat(equipped,Equals(1));
                AssertThat(gun != nullptr,IsTrue());
                const auto aim = player->position()+glm::vec3(0,0,-300);
                for (int shot = 0; shot < 3; ++shot) {
                    gun->update(3);
                    gun->fireAtPoint(aim,false);
                    world.god().spawn();
                    unsigned bullets = 0;
                    for (auto* object : world.worldObjects()) {
                        if (dynamic_cast<Bullet*>(object)) {
                            ++bullets;
                            world.god().scheduleRemoval(object);
                        }
                    }
                    AssertThat(bullets,Equals(index == 5 ? 8u : 1u));
                    world.god().remove();
                }
            }
            range.selectNumber(WeaponRangeScenario::GunCount);
            AssertThat(range.selectedGun(),Equals(WeaponRangeScenario::GunCount - 1));
            AssertThrows(std::out_of_range, range.selectNumber(WeaponRangeScenario::GunCount + 1));
            AssertThat(range.showSelection(),IsTrue());
            range.update(3);
            AssertThat(range.showSelection(),IsFalse());
            target->removeVoxel(target->voxelMap().begin()->second);
            range.reset();
            AssertThat(range.selectedGun(),Equals(std::size_t(0)));
            AssertThat(range.showSelection(),IsTrue());
            AssertThat(range.targetShip()->voxelCount(),Equals(initialVoxels));
            AssertThat(world.worldObjects().size(),Equals(std::size_t(2)));
        });

        it("stops firing instead of failing when a reactor ship loses its last generator", []() {
            loadSimulationData();
            World world(World::Mode::Server);
            auto* ship = WorldObjectBuilder("bolt", world).buildShip();
            ship->transform().setPosition(glm::vec3(0));
            world.god().scheduleSpawn(ship);
            world.god().spawn();
            auto& components = ship->components();
            components.configureWeaponEnergy(100, 10, 0);
            const auto weapon = components.hardpoints().front()->weapon();
            AssertThat(weapon->canFire(), IsTrue());
            while (!components.energyGenerators().empty())
                ship->removeVoxel(components.energyGenerators().front());
            AssertThat(weapon->canFire(), IsFalse());
            components.fireAtPoint(glm::vec3(0, 0, -200), false);
            world.god().spawn();
            AssertThat(world.worldObjects().size(), Equals(std::size_t(1)));
        });

        it("shares weapon energy across mounts and fairly rotates firing priority", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            world.worldLogic().setWeaponEventReplicationEnabled(true);
            const auto actor = createPilots(world,1).front();
            auto& components = world.worldObject(actor)->components();
            std::vector<std::shared_ptr<Hardpoint>> mounts(
                components.hardpoints().begin(),components.hardpoints().end());
            AssertThat(mounts.size() >= 2,IsTrue());
            for (const auto& mount : mounts) mount->setWeapon(nullptr);
            mounts[0]->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder("pulselaser").build()));
            mounts[1]->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder("pulselaser").build()));
            components.configureWeaponEnergy(10,10,0);
            components.fireAtPoint(glm::vec3(0,0,-1000),false);
            world.god().spawn();
            AssertThat(components.weaponEnergy(),Equals(0.0f));
            AssertThat(mounts[0]->weapon()->canFire(),IsFalse());
            components.fireAtPoint(glm::vec3(0,0,-1000),false);
            components.update(1);
            components.fireAtPoint(glm::vec3(0,0,-1000),false);
            world.god().spawn();
            AssertThat(components.weaponEnergy(),Equals(0.0f));
            AssertThat(world.worldObjects().size(),Equals(std::size_t(3)));
            const auto events = world.worldLogic().drainWeaponFiredEvents();
            AssertThat(events.size(),Equals(std::size_t(2)));
            AssertThat(events[0].cell != events[1].cell,IsTrue());
        });

        it("sustains the three-gun starter set and breaks an identical ship's shield in five seconds", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            const auto pilots = createPilots(world, 2, "bolt");
            auto* shooter = world.worldObject(pilots[0]);
            auto* target = world.worldObject(pilots[1]);
            const glm::quat forward(1, 0, 0, 0);
            shooter->updateTransformAndGeode(glm::vec3(0), forward);
            target->updateTransformAndGeode(glm::vec3(0, 0, -200), forward);
            target->info().setInvulnerable(false);
            auto& components = shooter->components();
            // The reserve of a roster ship comes from its loadout in the campaign; here it is set by hand.
            components.configureWeaponEnergy(300, 120, 0);
            AssertThat(components.hardpoints().size() >= std::size_t(2), IsTrue());
            std::vector<glm::ivec3> fitted;
            for (const auto& mount : components.hardpoints()) {
                AssertThat(mount->mountable("pulselaser"), IsTrue());
                if (mount->weapon()) {
                    AssertThat(mount->weapon()->equipmentKey(), Equals(std::string("pulselaser")));
                    fitted.push_back(mount->voxel()->cell());
                }
            }
            AssertThat(fitted.size(), Equals(std::size_t(3)));
            AssertThat(fitted[0] != fitted[1], IsTrue());
            const auto shield = target->components().shieldSlots().front()->shield();
            world.worldLogic().setWeaponEventReplicationEnabled(true);
            SimulationSession session(world);
            InputCommand command{1};
            command.tick = session.tickIndex();
            command.buttons = FirePrimary;
            command.firePoint = glm::vec3(0, 0, -200);
            AssertThat(session.submitInputCommand(pilots[0], command), Equals(InputCommandResult::Queued));
            const float tick = static_cast<float>(SimulationTickRunner::TickDurationSeconds);
            const float shieldMax = shield->maxHP();
            float shieldDownAt = -1, lowestEnergy = components.weaponEnergy();
            std::size_t shots = 0;
            // 290 ticks covers volleys at 0, 0.5, ... 9.5 s: twenty per gun.
            for (int i = 0; i < 290; ++i) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
                shots += world.worldLogic().drainWeaponFiredEvents().size();
                lowestEnergy = std::min(lowestEnergy, components.weaponEnergy());
                if (shieldDownAt < 0 && shield->hp() <= 0.01f) shieldDownAt = (i+1)*tick;
            }
            AssertThat(shieldMax, Equals(200.0f));
            AssertThat(shieldDownAt > 0.0f && shieldDownAt < 5.0f, IsTrue());
            AssertThat(shots, Equals(std::size_t(60)));
            AssertThat(lowestEnergy > 0.0f, IsTrue());
        });

        it("recovers broken shield builds after damage delays and accounts for partial ticks", []() {
            loadSimulationData();
            for (std::uint8_t id = 1; id <= ShieldCatalogSize; ++id) {
                const auto key = catalogShieldKey(id);
                struct { std::string key; float capacity, regeneration, rechargeDelay; } profile{key,
                    Property<float>(key + ".general.hp").get(), Property<float>(key + ".general.regeneration").get(),
                    Property<float>(key + ".general.rechargeDelay", 0)};
                std::unique_ptr<Shield> shield(ShieldBuilder(profile.key).build());
                AssertThat(shield->compensate(profile.capacity+100),EqualsWithDelta(100.0f,0.01f));
                const float brokenDelay = std::max(5.0f, profile.rechargeDelay);
                shield->update(brokenDelay*0.5f);
                AssertThat(shield->hp(),Equals(0.0f));
                shield->update(brokenDelay*0.5f+0.25f);
                AssertThat(shield->hp(),EqualsWithDelta(profile.regeneration*0.25f,0.001f));
                shield->compensate(1);
                const auto hp = shield->hp();
                shield->compensate(0);
                shield->update(profile.rechargeDelay);
                AssertThat(shield->hp(),EqualsWithDelta(hp,0.001f));
                shield->update(1000);
                AssertThat(shield->hp(),Equals(profile.capacity));
                shield->compensate(100);
                shield->refill();
                AssertThat(shield->hp(),Equals(profile.capacity));
                AssertThat(shield->rechargeRemaining(),Equals(0.0f));
            }
        });

        it("waits five full simulation seconds after the last hull hit on a broken shield", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = new Ship(world);
            target->setWorld(world);
            target->setShieldType(ShieldType::Sphere);
            auto* voxel = new Voxel(glm::ivec3(10,10,20),0x778899,1,500);
            target->addVoxel(voxel);
            auto slot = std::make_shared<ShieldSlot>(&target->components(),0);
            slot->setShield(std::shared_ptr<Shield>(ShieldBuilder("thinshield").build()));
            target->components().addShieldSlot(slot);
            world.god().scheduleSpawn(target);
            world.god().spawn();
            auto shield = slot->shield();
            shield->setHP(10);
            const auto fire = [&]() {
                auto* bullet = WorldObjectBuilder("pulselaser_bullet",world).buildBullet();
                bullet->transform().setPosition(voxel->position()+glm::vec3(0,0,10));
                bullet->physics().setSpeed(Speed(glm::vec3(0,0,-bullet->profile.speed),glm::vec3(0)));
                world.god().scheduleSpawn(bullet);
                world.update(0.1f);
            };
            fire();
            AssertThat(shield->hp(),Equals(0.0f));
            AssertThat(shield->rechargeRemaining(),EqualsWithDelta(5.0f,0.0001f));
            for (int i = 0; i < 40; ++i) world.update(0.1f);
            fire();
            AssertThat(voxel->hp() < 500.0f,IsTrue());
            AssertThat(shield->rechargeRemaining(),EqualsWithDelta(5.0f,0.0001f));
            for (int i = 0; i < 49; ++i) world.update(0.1f);
            AssertThat(shield->hp(),Equals(0.0f));
            world.update(0.1f);
            AssertThat(shield->hp(),EqualsWithDelta(0.0f,0.0001f));
            world.update(0.1f);
            AssertThat(shield->hp() > 0,IsTrue());
        });

        it("resolves hull budgets through surface or narrow-cone propagation", []() {
            loadSimulationData();
            for (const auto& test : std::vector<std::tuple<std::string,int,float>>{
                    {"pulselaser_bullet",0,40.0f},{"pulselasermk2_bullet",0,35.0f},
                    {"heavyautocannon_bullet",0,20.0f},{"kineticrailgun_bullet",1,25.0f}}) {
                World::reset(false);
                WorldResetGuard resetGuard;
                auto& world = *World::instance(World::Mode::Server);
                world.worldLogic().setWeaponEventReplicationEnabled(true);
                auto* target = blockTarget(world,8);
                const auto origin = target->voxel(glm::ivec3(10,10,20))->position()+glm::vec3(0,0,10);
                shootProfile(world,std::get<0>(test),origin);
                const int destroyed = std::get<1>(test);
                AssertThat(target->voxelCount(),Equals(8-destroyed));
                AssertThat(target->voxel(glm::ivec3(10,10,20-destroyed))->hp(),
                    EqualsWithDelta(std::get<2>(test),0.001f));
                AssertThat(target->voxel(glm::ivec3(10,10,19-destroyed))->hp(),Equals(50.0f));
                const auto impacts = world.worldLogic().drainProjectileImpactEvents();
                AssertThat(impacts.size(),Equals(std::size_t(1)));
                for (const auto& impact : impacts) {
                    AssertThat(impact.projectileKey,Equals(std::get<0>(test)));
                    AssertThat(impact.normal.z,Equals(1.0f));
                    AssertThat(impact.position.z < origin.z,IsTrue());
                }
            }
        });

        it("splashes full damage near the impact and falls off to zero beyond the radius", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = new WorldObject();
            target->setWorld(world);
            for (int x = 6; x <= 16; ++x) target->addVoxel(new Voxel(glm::ivec3(x,10,20),0x778899,1,5000));
            world.god().scheduleSpawn(target);
            world.god().spawn();
            auto profile = legacyProfile("pulselaser_bullet");
            profile.radius = 3;
            profile.isBlast = true;
            profile.normal = profile.armor = 400 * splash::normalization(3,360);
            profile.propagationAngle = 360;
            const auto origin = target->voxel(glm::ivec3(10,10,20))->position()+glm::vec3(0,0,10);
            shootProfile(world,"pulselaser_bullet",origin,0.1f,&profile);
            float previous = 5000;
            for (int x = 10; x <= 16; ++x) {
                const float hp = target->voxel(glm::ivec3(x,10,20))->hp();
                AssertThat(hp >= previous || x == 10,IsTrue());
                previous = hp;
            }
            AssertThat(target->voxel(glm::ivec3(10,10,20))->hp(),EqualsWithDelta(4600.0f,1.0f));
            AssertThat(target->voxel(glm::ivec3(11,10,20))->hp() < 5000.0f,IsTrue());
            AssertThat(target->voxel(glm::ivec3(15,10,20))->hp(),Equals(5000.0f));
        });

        it("digs a crater through a block with a strong shot but spares voxels shielded by survivors", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = blockTarget(world,8);
            auto profile = legacyProfile("pulselaser_bullet");
            profile.radius = 1;
            profile.isBlast = true;
            profile.normal = profile.armor = 120 * splash::normalization(1,360);
            profile.propagationAngle = 360;
            const auto origin = target->voxel(glm::ivec3(10,10,20))->position()+glm::vec3(0,0,10);
            shootProfile(world,"pulselaser_bullet",origin,0.1f,&profile);
            AssertThat(target->voxel(glm::ivec3(10,10,20)) == nullptr,IsTrue());
            AssertThat(target->voxel(glm::ivec3(10,10,13))->hp(),Equals(50.0f));
        });

        it("bounds narrow propagation by radius and consumes the projectile at impact", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = blockTarget(world,4);
            for (int z : {20,19,18}) {
                target->removeVoxel(target->voxel(glm::ivec3(10,10,z)));
                target->addVoxel(new Voxel(glm::ivec3(10,10,z),0x778899,1,5));
            }
            const auto origin = target->voxel(glm::ivec3(10,10,20))->position()+glm::vec3(0,0,10);
            shootProfile(world,"heavyautocannon_bullet",origin);
            AssertThat(target->voxelCount(),Equals(2));
            AssertThat(target->voxel(glm::ivec3(10,10,18))->hp(),Equals(5.0f));
            AssertThat(target->voxel(glm::ivec3(10,10,17))->hp(),Equals(50.0f));
            for (auto* object : world.worldObjects())
                AssertThat(object->objectType() == WorldObjectType::Bullet,IsFalse());
        });

        it("propagates narrow cones along off-center hits on scaled rotated hulls", []() {
            loadSimulationData();
            for (float scale : {1.0f,2.0f}) for (float angle : {0.0f,1.0f}) {
                World::reset(false);
                WorldResetGuard resetGuard;
                auto& world = *World::instance(World::Mode::Server);
                auto* target = blockTarget(world,3);
                target->addVoxel(new Voxel(glm::ivec3(11,10,19),0x778899,1,50));
                const auto rotation = glm::angleAxis(0.6f,glm::vec3(0,0,1));
                target->transform().setScale(scale);
                target->updateTransformAndGeode({30,40,-20},rotation);
                const auto origin = target->voxel(glm::ivec3(10,10,20))->position() +
                    rotation*glm::vec3(0.4f*scale,0.1f*scale,10*scale);
                auto profile = legacyProfile("kineticrailgun_bullet");
                profile.propagationAngle = angle;
                shootProfile(world,"kineticrailgun_bullet",origin,0.1f,&profile);
                AssertThat(target->voxel(glm::ivec3(10,10,20)) == nullptr,IsTrue());
                AssertThat(target->voxel(glm::ivec3(10,10,19))->hp(),
                    EqualsWithDelta(25.0f,0.001f));
                AssertThat(target->voxel(glm::ivec3(10,10,18))->hp(),Equals(50.0f));
                AssertThat(target->voxel(glm::ivec3(11,10,19))->hp(),Equals(50.0f));
            }
        });

        it("includes the initial surface voxel in the shared propagation recipient limit", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = blockTarget(world,1);
            target->removeVoxel(target->voxel(glm::ivec3(10,10,20)));
            target->addVoxel(new Voxel(glm::ivec3(10,10,20),0x778899,1,1));
            for (int x = 8; x <= 12; ++x) for (int y = 9; y <= 11; ++y) {
                if ((x == 10 && y == 10) || target->voxelCount() >= 13) continue;
                target->addVoxel(new Voxel(glm::ivec3(x,y,20),0x778899,1,1));
            }
            auto profile = legacyProfile("pulselaser_bullet");
            profile.normal = profile.armor = 500;
            profile.radius = 10;
            const auto origin = target->voxel(glm::ivec3(10,10,20))->position()+glm::vec3(0,0,10);
            shootProfile(world,"pulselaser_bullet",origin,0.1f,&profile);
            AssertThat(target->voxelCount(),Equals(1));
            AssertThat(target->voxelMap().begin()->second->hp(),Equals(1.0f));
        });

        it("spends rail energy across armor and normal blocks without duplication", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = blockTarget(world,4);
            target->removeVoxel(target->voxel(glm::ivec3(10,10,20)));
            auto* armor = new Voxel(glm::ivec3(10,10,20),0x778899,3,60);
            armor->setArmored(true);
            target->addVoxel(armor);
            const auto origin = armor->position()+glm::vec3(0,0,10);
            shootProfile(world,"kineticrailgun_bullet",origin);
            // 60 of 75 armor damage leaves a fifth of the budget: 15 normal damage.
            AssertThat(target->voxelCount(),Equals(3));
            AssertThat(target->voxel(glm::ivec3(10,10,19))->hp(),EqualsWithDelta(35.0f,0.001f));
            AssertThat(target->voxel(glm::ivec3(10,10,18))->hp(),Equals(50.0f));
        });

        it("keeps plasma damage on exposed surfaces rather than hidden layers", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = blockTarget(world,3);
            const auto origin = target->voxel(glm::ivec3(10,10,20))->position()+glm::vec3(0,0,10);
            shootProfile(world,"plasmamortar_bullet",origin);
            AssertThat(target->voxelCount(),Equals(3));
            AssertThat(target->voxel(glm::ivec3(10,10,20))->hp(),EqualsWithDelta(10.0f,0.001f));
            AssertThat(target->voxel(glm::ivec3(10,10,19))->hp(),Equals(50.0f));
        });

        it("starts non-blast propagation only on destruction and respects range and fraction", []() {
            loadSimulationData();
            for (float hp : {50.0f, 5.0f}) {
                World::reset(false);
                WorldResetGuard resetGuard;
                auto& world = *World::instance(World::Mode::Server);
                auto* target = blockTarget(world,3);
                target->removeVoxel(target->voxel(glm::ivec3(10,10,20)));
                target->addVoxel(new Voxel(glm::ivec3(10,10,20),0x778899,1,hp));
                const auto origin = target->voxel(glm::ivec3(10,10,20))->position()+glm::vec3(0,0,10);
                auto profile = legacyProfile("pulselaser_bullet");
                profile.radius = 2;
                profile.propagationAngle = 0;
                profile.propagationFraction = 0.5f;
                shootProfile(world,"pulselaser_bullet",origin,0.1f,&profile);
                AssertThat(target->voxel(glm::ivec3(10,10,19))->hp(),
                    EqualsWithDelta(hp == 5.0f ? 47.5f : 50.0f,0.001f));
                AssertThat(target->voxel(glm::ivec3(10,10,18))->hp(),Equals(50.0f));
            }
        });

        it("enforces projectile travel distance before a distant hull", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = blockTarget(world,1);
            const auto origin = target->voxel(glm::ivec3(10,10,20))->position()+glm::vec3(0,0,650);
            auto* bullet = WorldObjectBuilder("pulselaser_bullet",world).buildBullet();
            bullet->setLifetime(10);
            bullet->transform().setPosition(origin);
            bullet->physics().setSpeed(Speed(glm::vec3(0,0,-bullet->profile.speed),glm::vec3(0)));
            world.god().scheduleSpawn(bullet);
            world.god().spawn();
            Mover(world).moveProfiledProjectiles(2.0f);
            world.god().remove();
            AssertThat(target->voxelCount(),Equals(1));
            AssertThat(target->voxel(glm::ivec3(10,10,20))->hp(),Equals(50.0f));
            AssertThat(world.worldObjects().size(),Equals(std::size_t(1)));
        });

        it("absorbs energy once and passes only shield overflow to hull", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = new Ship(world);
            target->setWorld(world);
            target->setShieldType(ShieldType::Sphere);
            auto* voxel = new Voxel(glm::ivec3(10,10,20),0x778899,1,50);
            target->addVoxel(voxel);
            auto slot = std::make_shared<ShieldSlot>(&target->components(),0);
            slot->setMountable("thinshield",true);
            slot->setShield(std::shared_ptr<Shield>(ShieldBuilder("thinshield").build()));
            target->components().addShieldSlot(slot);
            world.god().scheduleSpawn(target);
            world.god().spawn();
            const auto origin = voxel->position()+glm::vec3(0,0,10);
            shootProfile(world,"pulselaser_bullet",origin);
            AssertThat(slot->shield()->hp(),Equals(190.0f));
            AssertThat(voxel->hp(),Equals(50.0f));
            target->info().setInvulnerable(true);
            shootProfile(world,"pulselaser_bullet",origin);
            AssertThat(slot->shield()->hp(),Equals(190.0f));
            target->info().setInvulnerable(false);
            slot->shield()->setHP(4);
            shootProfile(world,"pulselaser_bullet",origin);
            AssertThat(slot->shield()->hp(),Equals(0.0f));
            AssertThat(voxel->hp(),EqualsWithDelta(44.0f,0.001f));
        });

        it("continues shield overflow without damaging a hull the shot has not reached", []() {
            loadSimulationData();
            World world(World::Mode::Server);
            auto* target = new Ship(world);
            target->setShieldType(ShieldType::Sphere);
            auto* voxel = new Voxel(glm::ivec3(0),0x778899,1,50);
            target->addVoxel(voxel);
            auto slot = std::make_shared<ShieldSlot>(&target->components(),0);
            auto shield = std::shared_ptr<Shield>(ShieldBuilder("thinshield").build());
            shield->setHP(4);
            slot->setShield(shield);
            target->components().addShieldSlot(slot);
            world.god().scheduleSpawn(target);
            world.god().spawn();
            auto* bullet = WorldObjectBuilder("pulselaser_bullet",world).buildBullet();
            bullet->transform().setPosition({0,0,1.5f});
            bullet->physics().setSpeed(Speed({0,0,-bullet->profile.speed},{0,0,0}));
            world.god().scheduleSpawn(bullet);
            world.god().spawn();
            Mover mover(world);
            mover.moveProfiledProjectiles(0.8f/bullet->profile.speed);
            AssertThat(shield->hp(),Equals(0.0f));
            AssertThat(voxel->hp(),Equals(50.0f));
            AssertThat(bullet->spawnState() == SpawnState::Spawned,IsTrue());
            mover.moveProfiledProjectiles(1.0f/bullet->profile.speed);
            AssertThat(voxel->hp(),EqualsWithDelta(20.0f,0.001f));
        });

        it("intercepts a rocket spawned inside an active sphere", []() {
            loadSimulationData();
            World world(World::Mode::Server);
            auto* target = new Ship(world);
            target->setShieldType(ShieldType::Sphere);
            auto* voxel = new Voxel(glm::ivec3(0),0x778899,1,50);
            target->addVoxel(voxel);
            auto slot = std::make_shared<ShieldSlot>(&target->components(),0);
            auto shield = std::shared_ptr<Shield>(ShieldBuilder("thinshield").build());
            slot->setShield(shield);
            target->components().addShieldSlot(slot);
            world.god().scheduleSpawn(target);
            world.god().spawn();
            auto* rocket = WorldObjectBuilder("rocket_dart",world).buildRocket();
            rocket->transform().setPosition({0,0,0});
            world.god().scheduleSpawn(SpawnRequest(rocket,false));
            world.god().spawn();
            AssertThat(rocket->spawnState() == SpawnState::Spawned,IsTrue());
            world.worldLogic().update(0.01f);
            AssertThat(shield->hp() < shield->maxHP(),IsTrue());
            AssertThat(voxel->hp(),Equals(50.0f));
            const float hp = shield->hp();
            target->info().setInvulnerable(true);
            auto* next = WorldObjectBuilder("rocket_dart",world).buildRocket();
            next->transform().setPosition({0,0,0});
            world.god().scheduleSpawn(next);
            world.god().spawn();
            world.worldLogic().update(0.01f);
            AssertThat(shield->hp(),Equals(hp));
            AssertThat(voxel->hp(),Equals(50.0f));
        });

        it("fires eight scatter pellets with one shared volley budget", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            const auto pilot = createPilots(world,1).front();
            auto* ship = world.worldObject(pilot);
            const auto aim = ship->position()+glm::vec3(0,0,-1000);
            bool fired = false;
            for (const auto& slot : ship->components().hardpoints()) {
                slot->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder("scattercannon").build()));
                auto* gun = static_cast<Gun*>(slot->weapon().get());
                if (slot->inFieldOfAim(aim) && gun->isBulletPathClear(aim,false)) {
                    gun->fireAtPoint(aim,false);
                    fired = true;
                    break;
                }
            }
            AssertThat(fired,IsTrue());
            world.god().spawn();
            unsigned pellets = 0;
            float shield = 0, normal = 0;
            for (auto* object : world.worldObjects()) {
                if (auto* bullet = dynamic_cast<Bullet*>(object)) {
                    ++pellets;
                    shield += bullet->profile.shield;
                    normal += bullet->profile.normal;
                }
            }
            AssertThat(pellets,Equals(8u));
            AssertThat(shield,Equals(24.0f));
            AssertThat(normal,Equals(80.0f));
        });

        it("scatters shots inside a small deterministic aim cone", []() {
            const glm::vec3 forward = glm::normalize(glm::vec3(0.3f, -0.2f, -1.0f));
            const float limit = std::cos(glm::radians(0.3f));
            glm::vec3 mean(0);
            float minDot = 1;
            for (std::uint32_t seed = 0; seed < 2000; ++seed) {
                const auto direction = scatterDirection(forward, 0.3f, seed);
                AssertThat(glm::dot(direction, forward) >= limit - 1e-6f, IsTrue());
                minDot = std::min(minDot, glm::dot(direction, forward));
                mean += direction;
            }
            AssertThat(minDot < std::cos(glm::radians(0.2f)), IsTrue());
            AssertThat(glm::dot(glm::normalize(mean), forward) > 0.9999999f, IsTrue());
            AssertThat(scatterDirection(forward, 0.3f, 7) == scatterDirection(forward, 0.3f, 7),
                IsTrue());
            AssertThat(glm::dot(scatterDirection(forward, 0.0f, 7), forward) > 0.9999999f, IsTrue());
        });

        it("compensates a moving pilot's manual shots for inherited velocity", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* ship = world.worldObject(createPilots(world, 1).front());
            ship->updateTransformAndGeode(glm::vec3(0), glm::quat(1, 0, 0, 0));
            ship->physics().setSpeed(Speed(glm::vec3(25, 0, 0), glm::vec3(0)));
            const glm::vec3 target(0, 0, -200);
            ship->components().fireGunsAtCrosshair(target, false);
            world.god().spawn();
            int bullets = 0;
            for (auto* object : world.worldObjects()) {
                if (object->objectType() != WorldObjectType::Bullet) continue;
                ++bullets;
                const auto direction = glm::normalize(object->physics().speed().directional());
                AssertThat(glm::dot(direction, glm::normalize(target - object->position())) >
                    pulseScatterCos(), IsTrue());
            }
            AssertThat(bullets > 0, IsTrue());
        });

        it("aims a pilot's primary fire from TCP independently of steering", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);
            const auto pilot = createPilots(*world, 1).front();
            auto* ship = static_cast<Ship*>(world->worldObject(pilot));
            const auto orientation = glm::angleAxis(0.7f, glm::vec3(0, 1, 0));
            ship->updateTransformAndGeode(glm::vec3(120, 25, -80), orientation);
            SimulationSession session(*world);
            TcpServer server(*world, session, 0, 650.0f, pilot);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            for (int attempt = 0; attempt < 3000 && !client.actor(); ++attempt) {
                server.poll();
                AssertThat(client.poll(), IsTrue());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(client.actor().has_value(), IsTrue());
            InputCommand command{1};
            command.tick = session.tickIndex() + 10;
            command.buttons = FirePrimary;
            command.firePoint = glm::vec3(70, 25, -300);
            const auto target = ship->position() + orientation * command.firePoint;
            AssertThat(client.sendInput(command), IsTrue());
            WorldObject* bullet = nullptr;
            for (int attempt = 0; attempt < 3000 && !bullet; ++attempt) {
                AssertThat(client.poll(), IsTrue());
                server.poll();
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                for (WorldObject* object : world->worldObjects()) {
                    if (object->objectType() == WorldObjectType::Bullet) {
                        bullet = object;
                        break;
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(bullet != nullptr, IsTrue());
            const auto direction = glm::normalize(bullet->physics().speed().directional());
            AssertThat(glm::dot(direction, glm::normalize(target - bullet->position())) >
                pulseScatterCos(), IsTrue());
            AssertThat(glm::dot(direction, orientation * glm::vec3(0, 0, -1)) <
                0.99f, IsTrue());
            AssertThat(ship->orientation() == orientation, IsTrue());
        });

        it("leads a crossing target separately for each gun and ignores stale targets", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            const auto pilots = createPilots(world, 2);
            auto& shooter = *world.worldObject(pilots[0]);
            auto& target = *world.worldObject(pilots[1]);
            const glm::quat forward(1, 0, 0, 0);
            shooter.updateTransformAndGeode(glm::vec3(0), forward);
            target.updateTransformAndGeode(glm::vec3(0, 0, -300), forward);
            auto& mounts = shooter.components().hardpoints();
            AssertThat(mounts.size() >= 2, IsTrue());
            for (const auto& mount : mounts) mount->setWeapon(nullptr);
            mounts.front()->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder("pulselaser").build()));
            mounts.back()->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder("pulselasermk2").build()));

            SimulationSession session(world);
            InputCommand command{1};
            command.tick = session.tickIndex();
            command.buttons = FirePrimary | FireWithLead;
            command.target = pilots[1];
            ++command.target.generation;
            AssertThat(session.submitInputCommand(pilots[0], command), Equals(InputCommandResult::Queued));
            session.advance(SimulationTickRunner::TickDurationSeconds);
            AssertThat(world.worldObjects().size(), Equals(std::size_t(2)));

            shooter.physics().setSpeed(Speed(glm::vec3(-10, 0, 0), glm::vec3(0)));
            target.physics().setSpeed(Speed(glm::vec3(80, 0, 0), glm::vec3(0)));
            VoxelAimSelection selection(target.transform().center());
            for (const auto& entry : target.voxelMap()) selection.consider(entry.first);
            AssertThat(selection.cell().has_value(), IsTrue());
            command.firePoint = glm::vec3(*selection.cell());
            const glm::vec3 targetStart = target.transform().applyTo(glm::vec3(*selection.cell()));
            const glm::vec3 targetVelocity = target.physics().speed().directional();
            ++command.sequence;
            command.tick = session.tickIndex();
            command.target = pilots[1];
            AssertThat(session.submitInputCommand(pilots[0], command), Equals(InputCommandResult::Queued));
            session.advance(SimulationTickRunner::TickDurationSeconds);

            std::vector<glm::vec3> directions;
            for (auto* object : world.worldObjects()) {
                if (object->objectType() != WorldObjectType::Bullet) continue;
                const auto velocity = object->physics().speed().directional();
                const auto spawn = object->position() -
                    velocity * static_cast<float>(SimulationTickRunner::TickDurationSeconds);
                const auto relative = velocity - targetVelocity;
                const float time = glm::dot(targetStart - spawn, relative) / glm::dot(relative, relative);
                AssertThat(time > 0.0f, IsTrue());
                const float scatterRadius = glm::length(velocity) * time *
                    std::tan(glm::radians(Property<float>("pulselaser_bullet.impact.scatter").get()));
                AssertThat(glm::distance(spawn + velocity * time,
                    targetStart + targetVelocity * time) < 0.1f + scatterRadius, IsTrue());
                directions.push_back(glm::normalize(velocity));
            }
            AssertThat(directions.size(), Equals(std::size_t(2)));
            AssertThat(glm::distance(directions[0], directions[1]) > 0.02f, IsTrue());
        });

        it("brings guns of every speed to the chosen voxel of a crossing and turning target", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            const auto pilots = createPilots(world, 2);
            auto& shooter = *world.worldObject(pilots[0]);
            auto& target = *world.worldObject(pilots[1]);
            const glm::quat forward(1, 0, 0, 0);
            shooter.updateTransformAndGeode(glm::vec3(0), forward);
            target.updateTransformAndGeode(glm::vec3(0, 0, -250), forward);
            // The voxel farthest from the center turns the most.
            glm::ivec3 cell(0);
            float farthest = -1;
            for (const auto& entry : target.voxelMap()) {
                const float distance = glm::distance(glm::vec3(entry.first), target.transform().center());
                if (distance > farthest) { farthest = distance; cell = entry.first; }
            }
            AssertThat(farthest > 2.0f, IsTrue());
            SimulationSession session(world);
            InputCommand command{0};
            command.buttons = FirePrimary | FireWithLead;
            command.firePoint = glm::vec3(cell);
            command.target = pilots[1];
            auto& mounts = shooter.components().hardpoints();
            std::set<float> speeds;
            std::set<WorldObject*> seen;
            for (const char* gun : {"pulselaser", "heavyautocannon", "plasmamortar", "kineticrailgun"}) {
                for (const auto& mount : mounts) mount->setWeapon(nullptr);
                mounts.front()->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder(gun).build()));
                shooter.components().refillWeaponEnergy();
                shooter.updateTransformAndGeode(glm::vec3(0), forward);
                target.updateTransformAndGeode(glm::vec3(0, 0, -250), forward);
                shooter.physics().setSpeed(Speed(glm::vec3(-10, 0, 0), glm::vec3(0)));
                target.physics().setSpeed(Speed(glm::vec3(40, 5, 0), glm::vec3(0.3f, 1.0f, 0)));
                const auto turn = target.physics().speed().angular();
                const auto move = target.physics().speed().directional();
                const glm::vec3 center = target.position();
                const glm::vec3 offset = target.transform().applyTo(glm::vec3(cell)) - center;
                ++command.sequence;
                command.tick = session.tickIndex();
                AssertThat(session.submitInputCommand(pilots[0], command), Equals(InputCommandResult::Queued));
                session.advance(SimulationTickRunner::TickDurationSeconds);

                bool fired = false;
                for (auto* object : world.worldObjects()) {
                    if (object->objectType() != WorldObjectType::Bullet || !seen.insert(object).second) continue;
                    fired = true;
                    const auto velocity = object->physics().speed().directional();
                    const auto spawn = object->position() -
                        velocity * static_cast<float>(SimulationTickRunner::TickDurationSeconds);
                    const float speed = Property<float>(
                        Property<std::string>(std::string(gun) + ".general.bullet").get() + ".general.speed").get();
                    speeds.insert(speed);
                    float closest = std::numeric_limits<float>::infinity(), impact = 0;
                    for (float time = 0; time < 1.2f; time += 0.0005f) {
                        const glm::vec3 voxel = center + move * time +
                            HardpointAimHelper::rotationIn(turn, time) * offset;
                        const float distance = glm::distance(spawn + velocity * time, voxel);
                        if (distance < closest) { closest = distance; impact = time; }
                    }
                    const float scatter = glm::length(velocity) * impact * std::tan(glm::radians(Property<float>(
                        Property<std::string>(std::string(gun) + ".general.bullet").get() + ".impact.scatter", 0.0f).get()));
                    AssertThat(impact > 0.1f, IsTrue());
                    AssertThat(closest < 0.3f + scatter, IsTrue());
                }
                AssertThat(fired, IsTrue());
            }
            AssertThat(speeds.size() >= 3, IsTrue());
        });

        it("hits a hollow stationary hull with assisted fire instead of shooting through its center", []() {
            loadSimulationData();
            World world(World::Mode::Server);
            auto* shooter = WorldObjectBuilder("bolt", world).buildShip();
            auto* target = new Ship(world);
            target->addVoxel(new Voxel(glm::ivec3(0, 2, 0), 0xffffff, 1, 10000));
            target->addVoxel(new Voxel(glm::ivec3(4, 2, 0), 0xffffff, 1, 10000));
            target->transform().setPosition(glm::vec3(0, 0, -200));
            world.god().scheduleSpawn(shooter);
            world.god().scheduleSpawn(target);
            world.god().spawn();
            shooter->components().fireGunsWithLead(*target, false);
            for (int tick = 0; tick < 30; ++tick) world.update(1.0f / 30.0f);
            AssertThat(target->voxel(glm::ivec3(0, 2, 0))->hp() < 10000.0f ||
                target->voxel(glm::ivec3(4, 2, 0))->hp() < 10000.0f, IsTrue());
        });

        it("keeps all authored gun speeds within the launch speed band", []() {
            loadSimulationData();
            std::size_t guns = 0;
            for (const auto& entry : std::filesystem::directory_iterator("data/equipment/weapons")) {
                if (entry.path().extension() != ".ini") continue;
                const auto key = entry.path().stem().string();
                const auto projectile = Property<std::string>(key + ".general.bullet").get();
                const float speed = Property<float>(projectile + ".general.speed").get();
                AssertThat(speed >= 375.0f && speed <= 625.0f, IsTrue());
                ++guns;
            }
            AssertThat(guns >= WeaponCatalogSize, IsTrue());
        });

        it("assigns a local battle client to the scenario player ship", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);
            SimulationSession session(*world);
            ConquestCombatScenario scenario(*world, ConquestCombatScenario::skirmish());
            scenario.load();

            const auto isPlayerTarget = [&scenario](const auto& target) {
                return target.get() == scenario.playerShip();
            };
            std::size_t fleetShipsTargetingPlayer = 0;
            for (Ship* ship : world->ships()) {
                if (ship == scenario.playerShip()) {
                    continue;
                }
                const auto task = std::dynamic_pointer_cast<FightTask>(
                    ship->character()->task());
                if (task && std::any_of(
                        task->targets().begin(),
                        task->targets().end(),
                        isPlayerTarget)) {
                    ++fleetShipsTargetingPlayer;
                }
            }
            AssertThat(fleetShipsTargetingPlayer, Equals(static_cast<std::size_t>(6)));

            const auto playerEntity = world->entityId(scenario.playerShip());
            AssertThat(playerEntity.has_value(), IsTrue());

            TcpServer server(
                *world,
                session,
                0,
                650.0f,
                playerEntity);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            AssertThat(pollUntil([&]() {
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }, [&]() { return client.actor().has_value(); }), IsTrue());
            AssertThat(client.actor()->index, Equals(playerEntity->index));
            AssertThat(
                client.actor()->generation,
                Equals(playerEntity->generation));

            // The client has to see the enemy fleet as hostile, but not the player and the wingmen.
            const auto ships = [&]() {
                std::vector<voxellancer::protocol::EntitySnapshot> result;
                for (const auto& snapshot : client.replicaState())
                    if (snapshot.kind == voxellancer::protocol::EntitySnapshot::Kind::Ship) result.push_back(snapshot);
                return result;
            };
            AssertThat(pollUntil([&]() {
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }, [&]() { return ships().size() > 1; }), IsTrue());
            std::size_t hostiles = 0;
            for (const auto& snapshot : ships()) {
                auto* ship = static_cast<Ship*>(world->worldObject(snapshot.id));
                const bool enemy = &ship->character()->faction() == &world->factionMatrix().pirateFaction();
                AssertThat(snapshot.hostile, Equals(enemy));
                hostiles += enemy;
            }
            AssertThat(hostiles > 0, IsTrue());
        });
        it("waits for the target lobby before assigning player ships", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);
            SimulationSession session(*world);
            TcpServer server(*world, session, 0, 250.0f, std::nullopt, 2);
            TcpClient firstClient;
            TcpClient secondClient;
            AssertThat(firstClient.connectLocal(server.port()), IsTrue());
            AssertThat(secondClient.connectLocal(server.port()), IsTrue());

            AssertThat(pollUntil([&]() {
                server.poll();
                AssertThat(firstClient.poll(), IsTrue());
                AssertThat(secondClient.poll(), IsTrue());
            }, [&]() {
                return server.clientCount() == 2 &&
                    firstClient.lobbyStatus().has_value() &&
                    firstClient.lobbyStatus()->connectedPlayers == 2;
            }), IsTrue());
            AssertThat(server.clientCount(), Equals(static_cast<std::size_t>(2)));
            AssertThat(server.worldStarted(), IsFalse());
            AssertThat(session.tickIndex(), Equals(static_cast<std::uint64_t>(0)));
            AssertThat(world->worldObjects().empty(), IsTrue());
            AssertThat(firstClient.actor().has_value(), IsFalse());
            AssertThat(secondClient.actor().has_value(), IsFalse());
            AssertThat(firstClient.lobbyStatus().has_value(), IsTrue());
            AssertThat(firstClient.lobbyStatus()->connectedPlayers,
                Equals(static_cast<std::uint16_t>(2)));
            AssertThat(firstClient.lobbyStatus()->targetPlayers,
                Equals(static_cast<std::uint16_t>(2)));
            AssertThat(firstClient.lobbyStatus()->worldStarted, IsFalse());
            bool rejectedEarlyStart = false;
            try {
                server.startWorldForPlayers({});
            } catch (const std::logic_error&) {
                rejectedEarlyStart = true;
            }
            AssertThat(rejectedEarlyStart, IsTrue());
            AssertThat(world->worldObjects().empty(), IsTrue());
            AssertThat(session.tickIndex(), Equals(static_cast<std::uint64_t>(0)));

            Ship* firstShip = WorldObjectBuilder("bolt", *world).buildShip();
            firstShip->transform().setPosition(glm::vec3(0.0f, 0.0f, 0.0f));
            Ship* secondShip = WorldObjectBuilder("bolt", *world).buildShip();
            secondShip->transform().setPosition(glm::vec3(1000.0f, 0.0f, 0.0f));
            Ship* nearFirstShip = WorldObjectBuilder("bolt", *world).buildShip();
            nearFirstShip->transform().setPosition(glm::vec3(100.0f, 0.0f, 0.0f));
            Ship* nearSecondShip = WorldObjectBuilder("bolt", *world).buildShip();
            nearSecondShip->transform().setPosition(glm::vec3(900.0f, 0.0f, 0.0f));
            Ship* distantShip = WorldObjectBuilder("bolt", *world).buildShip();
            distantShip->transform().setPosition(glm::vec3(5000.0f, 0.0f, 0.0f));
            world->god().scheduleSpawn(firstShip);
            world->god().scheduleSpawn(secondShip);
            world->god().scheduleSpawn(nearFirstShip);
            world->god().scheduleSpawn(nearSecondShip);
            world->god().scheduleSpawn(distantShip);
            world->god().spawn();
            const auto firstActor = world->entityId(firstShip);
            const auto secondActor = world->entityId(secondShip);
            const auto nearFirst = world->entityId(nearFirstShip);
            const auto nearSecond = world->entityId(nearSecondShip);
            const auto distant = world->entityId(distantShip);
            AssertThat(firstActor.has_value(), IsTrue());
            AssertThat(secondActor.has_value(), IsTrue());
            AssertThat(nearFirst.has_value(), IsTrue());
            AssertThat(nearSecond.has_value(), IsTrue());
            AssertThat(distant.has_value(), IsTrue());
            server.startWorldForPlayers({*firstActor, *secondActor});
            AssertThat(pollUntil([&]() {
                server.poll();
                AssertThat(firstClient.poll(), IsTrue());
                AssertThat(secondClient.poll(), IsTrue());
            }, [&]() {
                return firstClient.actor().has_value() &&
                    secondClient.actor().has_value() &&
                    firstClient.lobbyStatus()->worldStarted &&
                    secondClient.lobbyStatus()->worldStarted;
            }), IsTrue());

            AssertThat(server.worldStarted(), IsTrue());
            AssertThat(firstClient.actor().has_value(), IsTrue());
            AssertThat(secondClient.actor().has_value(), IsTrue());
            AssertThat(*firstClient.actor(), Equals(*firstActor));
            AssertThat(*secondClient.actor(), Equals(*secondActor));
            AssertThat(firstClient.lobbyStatus()->worldStarted, IsTrue());
            AssertThat(secondClient.lobbyStatus()->worldStarted, IsTrue());
            AssertThat(session.tickIndex(), Equals(static_cast<std::uint64_t>(0)));

            for (int tick = 0; tick < 3; ++tick) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
            }
            AssertThat(firstClient.poll(), IsTrue());
            AssertThat(secondClient.poll(), IsTrue());
            const auto containsEntity = [](
                const std::vector<voxellancer::protocol::EntitySnapshot>& state,
                voxellancer::protocol::EntityId entity) {
                return std::any_of(
                    state.begin(),
                    state.end(),
                    [entity](const auto& snapshot) {
                        return snapshot.id == entity;
                    });
            };
            AssertThat(pollUntil([&]() {
                AssertThat(firstClient.poll(), IsTrue());
                AssertThat(secondClient.poll(), IsTrue());
            }, [&]() {
                return containsEntity(firstClient.replicaState(), *nearFirst) &&
                    containsEntity(secondClient.replicaState(), *nearSecond);
            }), IsTrue());
            const auto& firstState = firstClient.replicaState();
            const auto& secondState = secondClient.replicaState();
            AssertThat(containsEntity(firstState, *firstActor), IsTrue());
            AssertThat(containsEntity(firstState, *nearFirst), IsTrue());
            AssertThat(containsEntity(firstState, *secondActor), IsFalse());
            AssertThat(containsEntity(firstState, *nearSecond), IsFalse());
            AssertThat(containsEntity(firstState, *distant), IsFalse());
            AssertThat(containsEntity(secondState, *secondActor), IsTrue());
            AssertThat(containsEntity(secondState, *nearSecond), IsTrue());
            AssertThat(containsEntity(secondState, *firstActor), IsFalse());
            AssertThat(containsEntity(secondState, *nearFirst), IsFalse());
            AssertThat(containsEntity(secondState, *distant), IsFalse());
        });
        it("requires an owning world when building rockets", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);

            bool rejectedWorldlessBuild = false;
            try {
                WorldObjectBuilder("rocket_torpedo").buildRocket();
            } catch (const std::logic_error&) {
                rejectedWorldlessBuild = true;
            }
            AssertThat(rejectedWorldlessBuild, IsTrue());

            std::unique_ptr<Rocket> rocket(
                WorldObjectBuilder("rocket_torpedo", *world).buildRocket()
            );
            AssertThat(rocket->world() == world, IsTrue());
        });

        it("replicates snapshots, applies input, and removes disconnected actors", []() {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);

            Ship* ship = new Ship(*world);
            ship->transform().setScale(2.0f);
            ship->addVoxel(new Voxel(glm::ivec3(0), 0xffffff));
            world->god().scheduleSpawn(ship);
            world->god().spawn();

            SimulationSession session(*world);
            TcpServer server(*world, session, 0);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            for (int attempt = 0;
                 attempt < 3000 &&
                    (!client.actor() || client.snapshotSequence() == 0 ||
                     client.entityContents().empty());
                 ++attempt) {
                server.poll();
                AssertThat(client.poll(), IsTrue());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            AssertThat(server.clientCount(), Equals(static_cast<std::size_t>(1)));
            AssertThat(client.actor().has_value(), IsTrue());
            AssertThat(client.snapshotSequence() > 0, IsTrue());
            AssertThat(*client.actor(), Equals(*world->entityId(ship)));
            AssertThat(client.replicaState().size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(client.replicaState().front().scale, Equals(2.0f));
            AssertThat(client.entityContents().size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(client.entityContents().front().voxels.size(),
                Equals(static_cast<std::size_t>(1)));
            const auto statistics = server.clientStatistics();
            AssertThat(statistics.size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(statistics.front().bytesSent > 0, IsTrue());
            AssertThat(statistics.front().visibleEntityCount,
                Equals(static_cast<std::size_t>(1)));
            const std::uint64_t beforeResyncSequence = client.snapshotSequence();
            AssertThat(client.requestSnapshotResync(), IsTrue());
            AssertThat(pollUntil([&]() {
                AssertThat(client.poll(), IsTrue());
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }, [&]() {
                return client.snapshotSequence() > beforeResyncSequence &&
                    !client.entityContents().empty();
            }), IsTrue());
            AssertThat(client.replicaState().size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(client.entityContents().size(), Equals(static_cast<std::size_t>(1)));
            const std::uint64_t initialSnapshotSequence = client.snapshotSequence();

            const std::uint64_t commandTick = client.snapshotTick() + 4;
            const voxellancer::protocol::InputCommand command{
                1, commandTick, 8192
            };
            AssertThat(client.sendInput(command), IsTrue());

            bool inputAccepted = false;
            for (int attempt = 0; attempt < 3000 && !inputAccepted; ++attempt) {
                AssertThat(client.poll(), IsTrue());
                server.poll();
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(client.poll(), IsTrue());
                for (const auto& acknowledgement : client.drainAcknowledgements()) {
                    if (acknowledgement.sequence == command.sequence) {
                        inputAccepted = acknowledgement.result ==
                            voxellancer::protocol::InputCommandResult::Accepted;
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(inputAccepted, IsTrue());

            for (int tick = 0;
                 tick < 30 &&
                    (client.snapshotSequence() <= initialSnapshotSequence ||
                      client.snapshotTick() <= commandTick);
                 ++tick) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }
            AssertThat(client.snapshotSequence() > initialSnapshotSequence, IsTrue());
            AssertThat(client.snapshotTick() > commandTick, IsTrue());
            AssertThat(client.replicaState().size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(
                ship->components().engineState().directional().x,
                EqualsWithDelta(8192.0f / 32767.0f, 1e-6f)
            );
            AssertThat(
                client.replicaState().front().engineState.x,
                EqualsWithDelta(
                    ship->components().engineState().directional().x,
                    1.0f / 127.0f));

            client.disconnect();
            for (int attempt = 0; attempt < 3000 && server.clientCount() != 0; ++attempt) {
                server.poll();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(server.clientCount(), Equals(static_cast<std::size_t>(0)));
            session.advance(SimulationTickRunner::TickDurationSeconds);
            AssertThat(world->worldObject(*client.actor()) == nullptr, IsTrue());
        });

        it("rejects input that arrives after its simulation tick", []() {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);

            Ship* ship = new Ship(*world);
            ship->addVoxel(new Voxel(glm::ivec3(0), 0xffffff));
            world->god().scheduleSpawn(ship);
            world->god().spawn();

            SimulationSession session(*world);
            TcpServer server(*world, session, 0);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            AssertThat(pollUntil([&]() {
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }, [&]() { return client.actor().has_value(); }), IsTrue());

            const voxellancer::protocol::InputCommand lateCommand{
                1, session.tickIndex() + 1, 8192
            };
            AssertThat(client.sendInput(lateCommand), IsTrue());
            AssertThat(client.poll(), IsTrue());
            for (int tick = 0; tick < 5; ++tick) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
            }

            std::vector<voxellancer::protocol::InputCommandAcknowledgement> acknowledgements;
            AssertThat(pollUntil([&]() {
                server.poll();
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(client.poll(), IsTrue());
                for (const auto& acknowledgement : client.drainAcknowledgements()) {
                    acknowledgements.push_back(acknowledgement);
                }
            }, [&]() { return !acknowledgements.empty(); }), IsTrue());
            AssertThat(acknowledgements.size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(acknowledgements.front().sequence, Equals(lateCommand.sequence));
            AssertThat(
                acknowledgements.front().result,
                Equals(voxellancer::protocol::InputCommandResult::TooLate)
            );
            client.disconnect();
        });

        it("applies accepted future input only at its scheduled tick", []() {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);

            Ship* ship = new Ship(*world);
            ship->addVoxel(new Voxel(glm::ivec3(0), 0xffffff));
            world->god().scheduleSpawn(ship);
            world->god().spawn();

            SimulationSession session(*world);
            TcpServer server(*world, session, 0);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            for (int attempt = 0;
                 attempt < 3000 &&
                    (!client.actor() || client.snapshotSequence() == 0 ||
                     client.entityContents().empty());
                 ++attempt) {
                server.poll();
                AssertThat(client.poll(), IsTrue());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(client.actor().has_value(), IsTrue());

            voxellancer::protocol::InputCommand command;
            command.sequence = 1;
            command.tick = session.tickIndex() + 20;
            command.moveX = 8192;
            AssertThat(client.sendInput(command), IsTrue());

            bool inputAccepted = false;
            for (int attempt = 0; attempt < 3000 && !inputAccepted; ++attempt) {
                server.poll();
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(client.poll(), IsTrue());
                for (const auto& acknowledgement : client.drainAcknowledgements()) {
                    if (acknowledgement.sequence == command.sequence) {
                        inputAccepted = acknowledgement.result ==
                            voxellancer::protocol::InputCommandResult::Accepted;
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(inputAccepted, IsTrue());
            AssertThat(session.tickIndex() < command.tick, IsTrue());
            AssertThat(
                ship->components().engineState().directional().x,
                Equals(0.0f));

            while (session.tickIndex() <= command.tick) {
                const bool scheduledTick = session.tickIndex() == command.tick;
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(client.poll(), IsTrue());
                if (!scheduledTick) {
                    AssertThat(
                        ship->components().engineState().directional().x,
                        Equals(0.0f));
                }
            }
            AssertThat(
                ship->components().engineState().directional().x,
                EqualsWithDelta(8192.0f / 32767.0f, 1e-6f));
        });

        it("predicts the same collision-free movement as the server", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);

            Ship* ship =
                WorldObjectBuilder("bolt", *world).buildShip();
            ship->setAiUpdatePhase(static_cast<std::uint32_t>(
                (world->simulationTickIndex() + 4) % 6));
            world->god().scheduleSpawn(ship);
            world->god().spawn();

            SimulationSession session(*world);
            const auto entity = world->entityId(ship);
            AssertThat(entity.has_value(), IsTrue());
            std::vector<voxellancer::protocol::EntitySnapshot> initialState;
            AssertThat(session.createSnapshotState(initialState), IsTrue());
            const auto initialActor = std::find_if(
                initialState.begin(),
                initialState.end(),
                [entity](const auto& snapshot) {
                    return snapshot.id == *entity;
                });
            AssertThat(initialActor != initialState.end(), IsTrue());

            voxellancer::protocol::InputCommand command;
            command.sequence = 1;
            command.tick = session.tickIndex() + 2;
            command.moveX = 16384;
            command.moveZ = -32768;
            AssertThat(
                session.submitInputCommand(*entity, command),
                Equals(voxellancer::protocol::InputCommandResult::Queued));
            const auto predicted = InputPredictor().predict(
                *initialActor,
                session.tickIndex(),
                command.tick + 2,
                {command},
                ship->components().enginePower(),
                Property<float>(
                    "physics.globalDirectionalDampening").get(),
                Property<float>(
                    "physics.globalAngularDampening").get());
            AssertThat(predicted.has_value(), IsTrue());

            while (session.tickIndex() < command.tick + 2) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
            }
            std::vector<voxellancer::protocol::EntitySnapshot> serverState;
            AssertThat(session.createSnapshotState(serverState), IsTrue());
            const auto serverActor = std::find_if(
                serverState.begin(),
                serverState.end(),
                [entity](const auto& snapshot) {
                    return snapshot.id == *entity;
                });
            AssertThat(serverActor != serverState.end(), IsTrue());
            AssertThat(
                glm::length(serverActor->position - predicted->position),
                EqualsWithDelta(0.0f, 1e-4f));
            AssertThat(
                glm::length(
                    serverActor->directionalVelocity -
                    predicted->directionalVelocity),
                EqualsWithDelta(0.0f, 1e-4f));
            AssertThat(
                glm::length(serverActor->engineState - predicted->engineState),
                EqualsWithDelta(0.0f, 1e-6f));
            AssertThat(
                std::abs(glm::dot(
                    serverActor->orientation,
                    predicted->orientation)),
                EqualsWithDelta(1.0f, 1e-4f));
        });

        it("predicts authoritative leveling and respects manual and centered mouse steering", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            for (int mode = 0; mode < 3; ++mode) {
                World world(World::Mode::Server);
                auto* ship = WorldObjectBuilder("bolt", world).buildShip();
                world.god().scheduleSpawn(ship);
                world.god().spawn();
                const glm::quat tilted(glm::vec3(0.5f, 1.1f, 0.8f));
                ship->updateTransformAndGeode(glm::vec3(0, 60, 0), tilted);
                SimulationSession session(world);
                const auto entity = world.entityId(ship);
                AssertThat(entity.has_value(), IsTrue());
                InputCommand command;
                command.sequence = 1;
                if (mode == 1) command.buttons = SuspendAutoLevel;
                if (mode == 2) command.aimX = 16384;
                AssertThat(session.submitInputCommand(*entity, command),
                    Equals(InputCommandResult::Queued));
                session.advance(2 * SimulationTickRunner::TickDurationSeconds);
                std::vector<EntitySnapshot> initial;
                AssertThat(session.createSnapshotState(initial), IsTrue());
                AssertThat(initial.size(), Equals(std::size_t(1)));
                const auto predicted = InputPredictor().predict(initial.front(),
                    session.tickIndex(), session.tickIndex() + 4, {command},
                    ship->components().enginePower(), ship->physics().directionalDampening(),
                    ship->physics().angularDampening());
                AssertThat(predicted.has_value(), IsTrue());
                for (int tick = 0; tick < 4; ++tick)
                    session.advance(SimulationTickRunner::TickDurationSeconds);
                AssertThat(glm::length(ship->physics().speed().angular() -
                    predicted->angularVelocity), EqualsWithDelta(0.0f, 1e-5f));
                AssertThat(std::abs(glm::dot(ship->orientation(), predicted->orientation)),
                    EqualsWithDelta(1.0f, 1e-5f));
                AssertThat(ship->position().y, Equals(60.0f));
                if (mode == 1) {
                    AssertThat(std::abs(glm::dot(ship->orientation(), tilted)),
                        EqualsWithDelta(1.0f, 1e-5f));
                } else {
                    AssertThat(glm::length(ship->physics().speed().angular()),
                        IsGreaterThan(0.01f));
                }
            }
        });

        it("rebases local prediction after an authoritative ship collision", []() {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            World::reset(false);
            WorldResetGuard resetGuard;
            World world(World::Mode::Server);

            Ship* movingShip = new Ship(world);
            movingShip->addVoxel(
                new Voxel(glm::ivec3(0), 0xffffff, 1.0f, 100.0f));
            movingShip->physics().setSpeed(
                Speed(glm::vec3(30.0f, 0.0f, 0.0f), glm::vec3(0.0f)));
            movingShip->setAiUpdatePhase(
                std::numeric_limits<std::uint32_t>::max());

            Ship* obstacle = new Ship(world);
            obstacle->transform().setPosition(glm::vec3(2.0f, 0.0f, 0.0f));
            obstacle->addVoxel(
                new Voxel(glm::ivec3(0), 0xffffff, 1.0f, 100.0f));
            obstacle->setAiUpdatePhase(
                std::numeric_limits<std::uint32_t>::max());
            world.god().scheduleSpawn(movingShip);
            world.god().scheduleSpawn(obstacle);
            world.god().spawn();

            SimulationSession session(world);
            std::vector<voxellancer::protocol::EntitySnapshot> initialState;
            AssertThat(session.createSnapshotState(initialState), IsTrue());
            const auto actorId = world.entityId(movingShip);
            AssertThat(actorId.has_value(), IsTrue());
            const auto initialActor = std::find_if(
                initialState.begin(),
                initialState.end(),
                [actorId](const auto& snapshot) {
                    return snapshot.id == *actorId;
                });
            AssertThat(initialActor != initialState.end(), IsTrue());

            const float directionalDampening =
                Property<float>("physics.globalDirectionalDampening").get();
            const float angularDampening =
                Property<float>("physics.globalAngularDampening").get();
            const auto predictedWithoutCollision = InputPredictor().predict(
                *initialActor,
                session.tickIndex(),
                session.tickIndex() + 8,
                {},
                movingShip->components().enginePower(),
                directionalDampening,
                angularDampening);
            AssertThat(predictedWithoutCollision.has_value(), IsTrue());

            for (int tick = 0; tick < 8; ++tick) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
            }
            AssertThat(
                world.worldLogic().voxelCollisionPairCount() > 0,
                IsTrue());

            std::vector<voxellancer::protocol::EntitySnapshot> serverState;
            AssertThat(session.createSnapshotState(serverState), IsTrue());
            const auto serverActor = std::find_if(
                serverState.begin(),
                serverState.end(),
                [actorId](const auto& snapshot) {
                    return snapshot.id == *actorId;
                });
            AssertThat(serverActor != serverState.end(), IsTrue());
            AssertThat(
                glm::length(
                    serverActor->position -
                    predictedWithoutCollision->position) > 0.25f,
                IsTrue());

            const auto reconciled = InputPredictor().predict(
                *serverActor,
                session.tickIndex(),
                session.tickIndex(),
                {},
                movingShip->components().enginePower(),
                directionalDampening,
                angularDampening);
            AssertThat(reconciled.has_value(), IsTrue());
            AssertThat(reconciled->position, Equals(serverActor->position));
            AssertThat(
                reconciled->directionalVelocity,
                Equals(serverActor->directionalVelocity));
        });

        it("assigns isolated actors to multiple local clients", []() {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            World::reset(false);
            WorldResetGuard resetGuard;
            World world(World::Mode::Server);

            Ship* firstShip = new Ship(world);
            firstShip->addVoxel(new Voxel(glm::ivec3(0), 0xffffff));
            Ship* secondShip = new Ship(world);
            secondShip->transform().setPosition(glm::vec3(100.0f, 0.0f, 0.0f));
            secondShip->addVoxel(new Voxel(glm::ivec3(0), 0xffffff));
            world.god().scheduleSpawn(firstShip);
            world.god().scheduleSpawn(secondShip);
            world.god().spawn();

            SimulationSession session(world);
            TcpServer server(world, session, 0);
            TcpClient firstClient;
            TcpClient secondClient;
            AssertThat(firstClient.connectLocal(server.port()), IsTrue());
            AssertThat(secondClient.connectLocal(server.port()), IsTrue());

            for (int attempt = 0;
                 attempt < 3000 &&
                    (!firstClient.actor() || !secondClient.actor() ||
                     firstClient.replicaState().size() < 2 ||
                     secondClient.replicaState().size() < 2);
                 ++attempt) {
                server.poll();
                AssertThat(firstClient.poll(), IsTrue());
                AssertThat(secondClient.poll(), IsTrue());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            AssertThat(firstClient.actor().has_value(), IsTrue());
            AssertThat(secondClient.actor().has_value(), IsTrue());
            AssertThat(*firstClient.actor() != *secondClient.actor(), IsTrue());
            AssertThat(firstClient.replicaState().size(), Equals(
                static_cast<std::size_t>(2)));
            AssertThat(secondClient.replicaState().size(), Equals(
                static_cast<std::size_t>(2)));

            voxellancer::protocol::InputCommand command;
            command.sequence = 1;
            command.tick = firstClient.snapshotTick() + 4;
            command.moveX = 8192;
            AssertThat(firstClient.sendInput(command), IsTrue());
            bool inputAccepted = false;
            for (int attempt = 0; attempt < 3000 && !inputAccepted; ++attempt) {
                AssertThat(firstClient.poll(), IsTrue());
                AssertThat(secondClient.poll(), IsTrue());
                server.poll();
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(firstClient.poll(), IsTrue());
                AssertThat(secondClient.poll(), IsTrue());
                for (const auto& acknowledgement :
                    firstClient.drainAcknowledgements()) {
                    if (acknowledgement.sequence == command.sequence) {
                        inputAccepted = acknowledgement.result ==
                            voxellancer::protocol::InputCommandResult::Accepted;
                    }
                }
                AssertThat(
                    secondClient.drainAcknowledgements().empty(),
                    IsTrue());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(inputAccepted, IsTrue());

            for (int attempt = 0;
                 attempt < 1000 && firstClient.snapshotTick() <= command.tick;
                 ++attempt) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(firstClient.poll(), IsTrue());
                AssertThat(secondClient.poll(), IsTrue());
            }
            AssertThat(firstClient.snapshotTick() > command.tick, IsTrue());

            Ship* controlledShip = static_cast<Ship*>(
                world.worldObject(*firstClient.actor()));
            Ship* otherShip = static_cast<Ship*>(
                world.worldObject(*secondClient.actor()));
            AssertThat(
                controlledShip->components().engineState().directional().x,
                EqualsWithDelta(8192.0f / 32767.0f, 1e-6f));
            AssertThat(
                otherShip->components().engineState().directional().x,
                Equals(0.0f));

            firstClient.disconnect();
            for (int attempt = 0; attempt < 3000 && server.clientCount() != 1; ++attempt) {
                server.poll();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(server.clientCount(), Equals(static_cast<std::size_t>(1)));
            session.advance(SimulationTickRunner::TickDurationSeconds);
            server.poll();
            AssertThat(
                world.worldObject(*secondClient.actor()) != nullptr,
                IsTrue());
            AssertThat(secondClient.poll(), IsTrue());

            secondClient.disconnect();
            for (int attempt = 0; attempt < 3000 && server.clientCount() != 0; ++attempt) {
                server.poll();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(server.clientCount(), Equals(static_cast<std::size_t>(0)));
        });

        it("replicates initial and changed equipment state", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World world(World::Mode::Server);

            Ship* ship = WorldObjectBuilder("bolt", world).buildShip();
            ship->info().setName("Scenario display name");
            world.god().scheduleSpawn(ship);
            world.god().spawn();

            SimulationSession session(world);
            TcpServer server(world, session, 0);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            for (int attempt = 0;
                 attempt < 3000 && client.entityContents().empty();
                 ++attempt) {
                server.poll();
                AssertThat(client.poll(), IsTrue());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            AssertThat(client.entityContents().size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(
                client.entityContents().front().definitionKey,
                Equals("bolt"));
            const auto hasEquipment = [&client](
                voxellancer::protocol::EquipmentSlotKind kind,
                const std::string& key
            ) {
                const auto& contents = client.entityContents();
                if (contents.empty()) {
                    return false;
                }
                const auto& equipment = contents.front().equipment;
                return std::any_of(
                    equipment.begin(),
                    equipment.end(),
                    [kind, &key](const auto& state) {
                        return state.kind == kind && state.equipmentKey == key;
                    });
            };
            AssertThat(
                hasEquipment(voxellancer::protocol::EquipmentSlotKind::Engine, "enginemk1"),
                IsTrue()
            );
            AssertThat(
                hasEquipment(voxellancer::protocol::EquipmentSlotKind::Weapon, "pulselaser"),
                IsTrue()
            );
            AssertThat(
                hasEquipment(voxellancer::protocol::EquipmentSlotKind::Shield, "thinshield"),
                IsTrue()
            );

            const auto originalEngine =
                ship->components().engineSlots().front()->engine();
            ship->components().engineSlots().front()->setEngine(nullptr);
            for (int attempt = 0; attempt < 5; ++attempt) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(client.requestSnapshotResync(), IsTrue());
            AssertThat(pollUntil([&]() {
                AssertThat(client.poll(), IsTrue());
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }, [&]() {
                return hasEquipment(
                    voxellancer::protocol::EquipmentSlotKind::Engine, "");
            }), IsTrue());
            AssertThat(
                client.entityContents().front().definitionKey,
                Equals("bolt"));
            AssertThat(
                hasEquipment(voxellancer::protocol::EquipmentSlotKind::Engine, ""),
                IsTrue());

            ship->components().engineSlots().front()->setEngine(originalEngine);
            bool engineEquipped = false;
            for (int attempt = 0; attempt < 12 && !engineEquipped; ++attempt) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(client.poll(), IsTrue());
                engineEquipped = hasEquipment(
                    voxellancer::protocol::EquipmentSlotKind::Engine, "enginemk1");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(engineEquipped, IsTrue());

            ship->components().engineSlots().front()->setEngine(nullptr);
            bool engineUnequipped = false;
            for (int attempt = 0; attempt < 12 && !engineUnequipped; ++attempt) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(client.poll(), IsTrue());
                engineUnequipped = hasEquipment(
                    voxellancer::protocol::EquipmentSlotKind::Engine, "");
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(engineUnequipped, IsTrue());
            client.disconnect();
        });

        it("routes weapon spawns and events through the owning standalone world", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World world(World::Mode::Server);

            Ship* ship = WorldObjectBuilder("bolt", world).buildShip();
            world.god().scheduleSpawn(ship);
            world.god().spawn();
            AssertThat(world.worldObjects().size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(ship->components().hardpoints().empty(), IsFalse());

            const auto& hardpoint = ship->components().hardpoints().front();
            const auto gun = std::dynamic_pointer_cast<Gun>(hardpoint->weapon());
            AssertThat(gun != nullptr, IsTrue());

            SimulationSession session(world);
            TcpServer server(world, session, 0);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            for (int attempt = 0;
                 attempt < 3000 && client.entityContents().empty();
                 ++attempt) {
                server.poll();
                AssertThat(client.poll(), IsTrue());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(client.entityContents().size(), Equals(static_cast<std::size_t>(1)));

            voxellancer::protocol::InputCommand command;
            command.sequence = 1;
            command.tick = client.snapshotTick() + 4;
            command.buttons = voxellancer::protocol::FirePrimary;
            AssertThat(client.sendInput(command), IsTrue());

            bool inputAccepted = false;
            std::vector<voxellancer::protocol::WeaponFiredEvent> events;
            for (int attempt = 0;
                 attempt < 3000 && (!inputAccepted || events.empty());
                 ++attempt) {
                AssertThat(client.poll(), IsTrue());
                server.poll();
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(client.poll(), IsTrue());
                for (const auto& acknowledgement : client.drainAcknowledgements()) {
                    if (acknowledgement.sequence == command.sequence) {
                        inputAccepted = acknowledgement.result ==
                            voxellancer::protocol::InputCommandResult::Accepted;
                    }
                }
                const auto receivedEvents = client.drainWeaponFiredEvents();
                events.insert(
                    events.end(), receivedEvents.begin(), receivedEvents.end());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            AssertThat(inputAccepted, IsTrue());
            AssertThat(world.worldObjects().size() > 1, IsTrue());
            AssertThat(events.empty(), IsFalse());
            AssertThat(events.front().entity, Equals(*world.entityId(ship)));
            AssertThat(events.front().group, Equals(
                static_cast<std::uint16_t>(hardpoint->group())));
            AssertThat(events.front().cell, Equals(hardpoint->voxel()->cell()));
            auto* projectile = WorldObjectBuilder("plasmamortar_bullet",world).buildBullet();
            world.god().scheduleSpawn(projectile);
            world.god().spawn();
            const auto position = ship->position()+glm::vec3(3,0,-10);
            world.worldLogic().recordProjectileImpact(*projectile,position,{0,1,0},0.5f);
            std::vector<voxellancer::protocol::ProjectileImpactEvent> impacts;
            AssertThat(pollUntil([&]() {
                server.poll();
                AssertThat(client.poll(),IsTrue());
                const auto received = client.drainProjectileImpactEvents();
                impacts.insert(impacts.end(),received.begin(),received.end());
            },[&]() { return !impacts.empty(); }),IsTrue());
            AssertThat(impacts.front().projectileKey,Equals(std::string("plasmamortar_bullet")));
            AssertThat(impacts.front().position,Equals(position));
            AssertThat(impacts.front().normal,Equals(glm::vec3(0,1,0)));
            AssertThat(impacts.front().scale,Equals(0.5f));
            client.disconnect();
        });

        it("replicates nonlethal voxel damage over TCP", []() {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);

            Ship* ship = new Ship(*world);
            ship->addVoxel(new Voxel(glm::ivec3(0), 0xffffff, 1.0f, 10.0f));
            world->god().scheduleSpawn(ship);
            world->god().spawn();
            Voxel* voxel = ship->voxel(glm::ivec3(0));
            const auto entity = *world->entityId(ship);

            SimulationSession session(*world);
            TcpServer server(*world, session, 0);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            AssertThat(pollUntil([&]() {
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }, [&]() {
                return !client.entityContents().empty() &&
                    !client.entityContents().front().voxels.empty();
            }), IsTrue());
            AssertThat(client.entityContents().front().voxels.front().hp, Equals(10.0f));
            AssertThat(
                client.entityContents().front().voxels.front().maxHP,
                Equals(10.0f)
            );

            world->worldLogic().processDamageImpacts({
                DamageImpact(ship, voxel, glm::vec3(2.0f, 0.0f, 0.0f), 1.0f)
            });
            for (int tick = 0; tick < 3; ++tick) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
            }
            server.poll();
            for (int attempt = 0;
                 attempt < 3000 &&
                    client.entityContents().front().voxels.front().hp == 10.0f;
                 ++attempt) {
                AssertThat(client.poll(), IsTrue());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            const auto updatedContent = std::find_if(
                client.entityContents().begin(),
                client.entityContents().end(),
                [entity](const auto& content) {
                    return content.id == entity;
                });
            AssertThat(updatedContent != client.entityContents().end(), IsTrue());
            AssertThat(updatedContent->voxels.front().hp, Equals(8.0f));
            AssertThat(updatedContent->voxels.front().maxHP, Equals(10.0f));
            const auto damageEvents = client.drainVoxelDamageEvents();
            AssertThat(damageEvents.size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(damageEvents.front().entity, Equals(entity));
            AssertThat(damageEvents.front().cell, Equals(glm::ivec3(0)));
            AssertThat(damageEvents.front().hp, Equals(8.0f));
            client.disconnect();
        });

        it("replicates shield-absorbed damage over TCP", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);

            Ship* ship = new Ship(*world);
            ship->setShieldType(ShieldType::Hull);
            ship->addVoxel(new Voxel(glm::ivec3(0), 0xffffff, 1.0f, 10.0f));
            std::shared_ptr<ShieldSlot> shieldSlot =
                std::make_shared<ShieldSlot>(&ship->components(), 0);
            std::shared_ptr<Shield> shield =
                std::make_shared<Shield>("thinshield");
            shield->setMaxHP(10.0f);
            shield->setHP(10.0f);
            shieldSlot->setMountable("thinshield", true);
            shieldSlot->setShield(shield);
            ship->components().addShieldSlot(shieldSlot);
            world->god().scheduleSpawn(ship);
            world->god().spawn();
            Voxel* voxel = ship->voxel(glm::ivec3(0));
            const auto entity = *world->entityId(ship);

            SimulationSession session(*world);
            TcpServer server(*world, session, 0);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            AssertThat(pollUntil([&]() {
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }, [&]() {
                return client.actor().has_value() &&
                    client.snapshotSequence() > 0 &&
                    !client.entityContents().empty();
            }), IsTrue());

            world->worldLogic().processDamageImpacts({
                DamageImpact(ship, voxel, glm::vec3(2.0f, 0.0f, 0.0f), 1.0f)
            });
            for (int tick = 0; tick < 3; ++tick) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
            }
            server.poll();
            std::vector<voxellancer::protocol::ShieldHitEvent> events;
            for (int attempt = 0; attempt < 3000 && events.empty(); ++attempt) {
                AssertThat(client.poll(), IsTrue());
                const auto receivedEvents = client.drainShieldHitEvents();
                events.insert(
                    events.end(), receivedEvents.begin(), receivedEvents.end());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            AssertThat(events.size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(events.front().entity, Equals(entity));
            AssertThat(events.front().cell, Equals(glm::ivec3(0)));
            AssertThat(events.front().localImpactPosition.x, Equals(0.0f));
            AssertThat(events.front().localImpactPosition.y, Equals(0.8f));
            AssertThat(events.front().localImpactPosition.z, Equals(0.0f));
            AssertThat(events.front().impactColor, Equals(0xffffffu));
            AssertThat(events.front().absorbedDamage, Equals(2.0f));
            const auto content = std::find_if(
                client.entityContents().begin(),
                client.entityContents().end(),
                [entity](const auto& candidate) {
                    return candidate.id == entity;
                });
            AssertThat(content != client.entityContents().end(), IsTrue());
            AssertThat(content->voxels.front().hp, Equals(10.0f));
            client.disconnect();
        });

        it("replicates authoritative mission-state events over TCP", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World world(World::Mode::Server);

            Ship* ship = new Ship(world);
            ship->addVoxel(new Voxel(glm::ivec3(0), 0xffffff));
            world.god().scheduleSpawn(ship);
            world.god().spawn();

            SimulationSession session(world);
            TcpServer server(world, session, 0);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            for (int attempt = 0;
                 attempt < 3000 && !client.actor();
                 ++attempt) {
                server.poll();
                AssertThat(client.poll(), IsTrue());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(client.actor().has_value(), IsTrue());

            session.advance(SimulationTickRunner::TickDurationSeconds);
            std::shared_ptr<Mission> mission = std::make_shared<Mission>(
                world, "test/data/mission-state-replication.lua");
            world.missionSystem().addMission(mission);
            server.poll();
            std::vector<voxellancer::protocol::MissionStateEvent> events;
            for (int attempt = 0; attempt < 3000 && events.empty(); ++attempt) {
                AssertThat(client.poll(), IsTrue());
                const auto receivedEvents = client.drainMissionStateEvents();
                events.insert(
                    events.end(), receivedEvents.begin(), receivedEvents.end());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            AssertThat(events.size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(
                events.front().state,
                Equals(voxellancer::protocol::MissionEventState::Started));
            AssertThat(
                events.front().missionKey,
                Equals("test/data/mission-state-replication.lua"));

            mission->succeed();
            server.poll();
            events.clear();
            for (int attempt = 0; attempt < 3000 && events.empty(); ++attempt) {
                AssertThat(client.poll(), IsTrue());
                const auto receivedEvents = client.drainMissionStateEvents();
                events.insert(
                    events.end(), receivedEvents.begin(), receivedEvents.end());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(events.size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(
                events.front().state,
                Equals(voxellancer::protocol::MissionEventState::Succeeded));
            client.disconnect();
        });

        it("forwards authoritative voxel removals over TCP", []() {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);

            auto spawnShip = [world](float x, float voxelHp) {
                Ship* ship = new Ship(*world);
                ship->addVoxel(new Voxel(
                    glm::ivec3(0, 0, 0), 0xffffff, 1.0f, voxelHp));
                ship->transform().setPosition(glm::vec3(x, 0.0f, 0.0f));
                world->god().scheduleSpawn(ship);
                world->god().spawn();
                return ship;
            };
            spawnShip(0.0f, 100.0f);
            Ship* target = spawnShip(10.0f, 1.0f);
            target->addVoxel(new Voxel(
                glm::ivec3(1, 0, 0), 0xffffff, 1.0f, 100.0f));
            const auto targetId = *world->entityId(target);
            Voxel* voxel = target->voxel(glm::ivec3(0, 0, 0));

            SimulationSession session(*world);
            TcpServer server(*world, session, 0, 250.0f);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            AssertThat(pollUntil([&]() {
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }, [&]() {
                return std::any_of(
                    client.entityContents().begin(),
                    client.entityContents().end(),
                    [targetId](const auto& content) {
                        return content.id == targetId;
                    });
            }), IsTrue());
            AssertThat(client.actor().has_value(), IsTrue());
            const auto initialContent = std::find_if(
                client.entityContents().begin(),
                client.entityContents().end(),
                [targetId](const auto& content) {
                    return content.id == targetId;
                });
            AssertThat(initialContent != client.entityContents().end(), IsTrue());
            AssertThat(initialContent->voxels.size(), Equals(static_cast<std::size_t>(2)));

            world->worldLogic().processDamageImpacts({
                DamageImpact(target, voxel, glm::vec3(2.0f, 0.0f, 0.0f), 1.0f)
            });
            session.advance(SimulationTickRunner::TickDurationSeconds);
            std::vector<voxellancer::protocol::VoxelRemovalEvent> events;
            AssertThat(pollUntil([&]() {
                server.poll();
                AssertThat(client.poll(), IsTrue());
                for (const auto& event : client.drainVoxelRemovalEvents()) {
                    events.push_back(event);
                }
            }, [&]() { return !events.empty(); }), IsTrue());
            AssertThat(events.size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(events.front().entity, Equals(targetId));
            AssertThat(events.front().cell, Equals(glm::ivec3(0, 0, 0)));
            const auto updatedContent = std::find_if(
                client.entityContents().begin(),
                client.entityContents().end(),
                [targetId](const auto& content) {
                    return content.id == targetId;
                });
            AssertThat(updatedContent != client.entityContents().end(), IsTrue());
            AssertThat(updatedContent->voxels.size(), Equals(static_cast<std::size_t>(1)));
            client.disconnect();
        });

        it("replicates voxel damage and newly split ship content", []() {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);

            Ship* ship = new Ship(*world);
            ship->info().setName("Scenario display name");
            ship->info().setDefinitionKey("test-ship-definition");
            ship->addVoxel(new Voxel(glm::ivec3(2, 0, 0), 0xffffff));
            // Enough stays with the captain that the ship survives the split.
            for (int x = 3; x < 7; ++x) ship->addVoxel(new Voxel(glm::ivec3(x, 0, 0), 0xffffff));
            (new CrewVoxel(glm::ivec3(2, 1, 0), 0))->addToObject(ship);
            ship->addVoxel(new Voxel(glm::ivec3(2, 2, 0), 0xffffff, 1.0f, 1.0f));
            ship->addVoxel(new Voxel(glm::ivec3(2, 3, 0), 0xffffff));
            ship->addVoxel(new Voxel(glm::ivec3(1, 3, 0), 0xffffff));
            ship->addVoxel(new Voxel(glm::ivec3(0, 3, 0), 0xffffff));
            ship->addVoxel(new Voxel(glm::ivec3(3, 3, 0), 0xffffff));
            ship->addVoxel(new Voxel(glm::ivec3(4, 3, 0), 0xffffff));
            ship->addVoxel(new Voxel(glm::ivec3(5, 3, 0), 0xffffff));
            world->god().scheduleSpawn(ship);
            world->god().spawn();
            Voxel* destroyedVoxel = ship->voxel(glm::ivec3(2, 2, 0));
            const auto originalId = *world->entityId(ship);

            SimulationSession session(*world);
            TcpServer server(*world, session, 0);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            AssertThat(pollUntil([&]() {
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }, [&]() {
                return client.actor().has_value() &&
                    client.snapshotSequence() > 0 &&
                    !client.entityContents().empty();
            }), IsTrue());
            AssertThat(client.actor().has_value(), IsTrue());
            AssertThat(client.entityContents().size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(
                client.entityContents().front().definitionKey,
                Equals("test-ship-definition"));
            AssertThat(client.entityContents().front().voxels.size(),
                Equals(static_cast<std::size_t>(13)));

            world->worldLogic().processDamageImpacts({
                DamageImpact(ship, destroyedVoxel, glm::vec3(2.0f, 0.0f, 0.0f), 1.0f)
            });
            for (int tick = 0; tick < 3; ++tick) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
            }
            server.poll();
            AssertThat(pollUntil([&]() {
                AssertThat(client.poll(), IsTrue());
            }, [&]() {
                return client.snapshotTick() >= session.tickIndex() && client.entityContents().size() > 1;
            }), IsTrue());

            AssertThat(client.snapshotTick(), Equals(session.tickIndex()));
            const auto originalContent = std::find_if(
                client.entityContents().begin(),
                client.entityContents().end(),
                [originalId](const auto& content) {
                    return content.id == originalId;
                });
            AssertThat(originalContent != client.entityContents().end(), IsTrue());
            AssertThat(
                originalContent->definitionKey,
                Equals("test-ship-definition"));
            AssertThat(originalContent->voxels.size(), Equals(static_cast<std::size_t>(6)));
            const auto splitContent = std::find_if(
                client.entityContents().begin(),
                client.entityContents().end(),
                [originalId](const auto& content) {
                    return content.id != originalId && content.voxels.size() == 6;
                });
            AssertThat(splitContent != client.entityContents().end(), IsTrue());
            AssertThat(
                splitContent->definitionKey,
                Equals("test-ship-definition"));
            const auto removalEvents = client.drainVoxelRemovalEvents();
            AssertThat(removalEvents.size(), Equals(static_cast<std::size_t>(7)));
            AssertThat(std::find(
                removalEvents.begin(),
                removalEvents.end(),
                voxellancer::protocol::VoxelRemovalEvent{
                    originalId, glm::ivec3(2, 2, 0)
                }) != removalEvents.end(), IsTrue());
            client.disconnect();
        });

        it("reassigns a live actor after disconnect and reconnect", []() {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);

            const auto spawnShip = [world](float x) {
                Ship* ship = new Ship(*world);
                ship->addVoxel(new Voxel(glm::ivec3(0), 0xffffff));
                ship->transform().setPosition(glm::vec3(x, 0.0f, 0.0f));
                world->god().scheduleSpawn(ship);
                world->god().spawn();
            };
            spawnShip(0.0f);
            spawnShip(10.0f);

            SimulationSession session(*world);
            TcpServer server(*world, session, 0);
            TcpClient firstClient;
            AssertThat(firstClient.connectLocal(server.port()), IsTrue());
            for (int attempt = 0;
                 attempt < 3000 &&
                    (!firstClient.actor() || firstClient.snapshotSequence() == 0);
                 ++attempt) {
                server.poll();
                AssertThat(firstClient.poll(), IsTrue());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(firstClient.actor().has_value(), IsTrue());
            const auto firstActor = *firstClient.actor();

            firstClient.disconnect();
            // Reconnect while the old ship's removal is still pending.
            AssertThat(pollUntil([&]() { server.poll(); },
                [&]() { return server.clientCount() == 0; }), IsTrue());
            AssertThat(world->worldObject(firstActor) != nullptr, IsTrue());

            TcpClient reconnectingClient;
            AssertThat(reconnectingClient.connectLocal(server.port()), IsTrue());
            AssertThat(pollUntil([&]() {
                server.poll();
                AssertThat(reconnectingClient.poll(), IsTrue());
            }, [&]() {
                return reconnectingClient.actor().has_value() &&
                    reconnectingClient.snapshotSequence() > 0;
            }), IsTrue());
            AssertThat(*reconnectingClient.actor() != firstActor, IsTrue());
            session.advance(SimulationTickRunner::TickDurationSeconds);
            AssertThat(world->worldObject(firstActor) == nullptr, IsTrue());

            const voxellancer::protocol::InputCommand command{
                1, reconnectingClient.snapshotTick() + 4, 4096
            };
            AssertThat(reconnectingClient.sendInput(command), IsTrue());
            bool accepted = false;
            for (int attempt = 0; attempt < 3000 && !accepted; ++attempt) {
                AssertThat(reconnectingClient.poll(), IsTrue());
                server.poll();
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(reconnectingClient.poll(), IsTrue());
                for (const auto& acknowledgement :
                    reconnectingClient.drainAcknowledgements()) {
                    if (acknowledgement.sequence == command.sequence) {
                        accepted = acknowledgement.result ==
                            voxellancer::protocol::InputCommandResult::Accepted;
                    }
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(accepted, IsTrue());
            reconnectingClient.disconnect();
        });

        it("replicates entities inside the actor interest radius and removes those leaving it", []() {
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);

            auto spawnShip = [world](const glm::vec3& position) {
                Ship* ship = new Ship(*world);
                ship->addVoxel(new Voxel(glm::ivec3(0), 0xffffff));
                ship->transform().setPosition(position);
                world->god().scheduleSpawn(ship);
                world->god().spawn();
                return ship;
            };
            Ship* actorShip = spawnShip(glm::vec3(0.0f));
            actorShip->setShieldType(ShieldType::Hull);

            SimulationSession session(*world);
            TcpServer server(*world, session, 0, 250.0f);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            AssertThat(pollUntil([&]() {
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }, [&]() {
                return client.actor().has_value() &&
                    client.snapshotSequence() > 0 &&
                    !client.entityContents().empty();
            }), IsTrue());
            AssertThat(client.actor().has_value(), IsTrue());
            AssertThat(*client.actor(), Equals(*world->entityId(actorShip)));
            const auto actorContent = std::find_if(
                client.entityContents().begin(),client.entityContents().end(),
                [&](const auto& content) { return content.id == *world->entityId(actorShip); });
            AssertThat(actorContent != client.entityContents().end(),IsTrue());
            AssertThat(actorContent->shieldType == ShieldType::Hull,IsTrue());
            const auto initialContentChanges =
                client.drainEntityContentChanges();
            AssertThat(
                std::find(
                    initialContentChanges.begin(),
                    initialContentChanges.end(),
                    *world->entityId(actorShip)) != initialContentChanges.end(),
                IsTrue());

            Ship* nearbyShip = spawnShip(glm::vec3(100.0f, 0.0f, 0.0f));
            Ship* distantShip = spawnShip(glm::vec3(1000.0f, 0.0f, 0.0f));
            const auto nearbyId = *world->entityId(nearbyShip);
            const auto distantId = *world->entityId(distantShip);
            const auto contains = [&client](voxellancer::protocol::EntityId id) {
                return std::any_of(
                    client.replicaState().begin(),
                    client.replicaState().end(),
                    [id](const auto& snapshot) { return snapshot.id == id; }
                );
            };
            const auto hasContent = [&client](voxellancer::protocol::EntityId id) {
                return std::any_of(
                    client.entityContents().begin(),
                    client.entityContents().end(),
                    [id](const auto& content) { return content.id == id; }
                );
            };

            AssertThat(pollUntil([&]() {
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }, [&]() {
                return contains(nearbyId) && hasContent(nearbyId);
            }), IsTrue());
            const auto nearbyContentChanges =
                client.drainEntityContentChanges();
            AssertThat(contains(nearbyId), IsTrue());
            AssertThat(contains(distantId), IsFalse());
            AssertThat(
                std::find(
                    nearbyContentChanges.begin(),
                    nearbyContentChanges.end(),
                    nearbyId) != nearbyContentChanges.end(),
                IsTrue());
            AssertThat(
                std::find(
                    nearbyContentChanges.begin(),
                    nearbyContentChanges.end(),
                    distantId) == nearbyContentChanges.end(),
                IsTrue());
            AssertThat(hasContent(nearbyId), IsTrue());
            AssertThat(hasContent(distantId), IsFalse());

            distantShip->transform().setPosition(glm::vec3(120.0f, 0.0f, 0.0f));
            AssertThat(pollUntil([&]() {
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }, [&]() {
                return contains(distantId) && hasContent(distantId);
            }), IsTrue());
            AssertThat(contains(distantId), IsTrue());
            AssertThat(hasContent(distantId), IsTrue());
            const auto enteredRangeChanges =
                client.drainEntityContentChanges();
            AssertThat(
                std::find(
                    enteredRangeChanges.begin(),
                    enteredRangeChanges.end(),
                    distantId) != enteredRangeChanges.end(),
                IsTrue());

            distantShip->transform().setPosition(glm::vec3(1000.0f, 0.0f, 0.0f));
            AssertThat(pollUntil([&]() {
                session.advance(SimulationTickRunner::TickDurationSeconds);
                server.poll();
                AssertThat(client.poll(), IsTrue());
            }, [&]() {
                return !contains(distantId) && !hasContent(distantId);
            }), IsTrue());
            AssertThat(contains(distantId), IsFalse());
            AssertThat(hasContent(distantId), IsFalse());
            const auto leftRangeChanges =
                client.drainEntityContentChanges();
            AssertThat(
                std::find(
                    leftRangeChanges.begin(),
                    leftRangeChanges.end(),
                    distantId) != leftRangeChanges.end(),
                IsTrue());
            client.disconnect();
        });
    });
});
