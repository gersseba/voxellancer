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
#include "client/tcpclient.h"
#include "client/localcontractsession.h"
#include "client/inputpredictor.h"
#include "equipment/engineslot.h"
#include "equipment/hardpoint.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weapons/gun.h"
#include "equipment/weapons/rocket.h"
#include "geometry/speed.h"
#include "missions/missionsystem.h"
#include "missions/mission.h"
#include "physics/physics.h"
#include "property/property.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "resource/worldobjectbuilder.h"
#include "scenarios/battlescenario.h"
#include "scenarios/weaponrangescenario.h"
#include "server/tcpserver.h"
#include "simulation/simulationsession.h"
#include "campaign/contracts/contractrun.h"
#include "campaign/contracts/contractscampaign.h"
#include "campaign/contracts/contractlevel.h"
#include "campaign/contracts/contractthreat.h"
#include "voxel/specialvoxels/energygeneratorvoxel.h"
#include "utils/simulationtickrunner.h"
#include "voxel/voxel.h"
#include "voxel/voxelaimselection.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/specialvoxels/engineslotvoxel.h"
#include "voxel/specialvoxels/crucialvoxel.h"
#include "equipment/weapons/bullet.h"
#include "equipment/weaponcatalog.h"
#include "equipment/weapontuning.h"
#include "resource/colorcoder.h"
#include "resource/weaponbuilder.h"
#include "resource/shieldbuilder.h"
#include "world/handler/mover.h"
#include "world/god.h"
#include "world/helper/damageimpact.h"
#include "world/world.h"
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

    voxellancer::protocol::RewardChoice creditChoice(const voxellancer::protocol::ContractStatus& state) {
        for (std::size_t i = 0; i < state.loot.size(); ++i)
            if (state.loot[i].kind == voxellancer::protocol::LootKind::Credits)
                return static_cast<voxellancer::protocol::RewardChoice>(i+1);
        throw std::logic_error("Contract rewards have no financial fallback.");
    }

    // Loopback delivery is not immediate on every platform; retry a poll step
    // until the expected state is observed.
    template<typename Step, typename Done>
    bool pollUntil(Step step, Done done, int attempts = 500) {
        for (int attempt = 0; attempt < attempts && !done(); ++attempt) {
            step();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return done();
    }

    // Projectile hull damage is data-tuned (base gun = half a 50 HP block); these tests
    // keep their arithmetic on the original scale.
    constexpr float kLegacyDamageScale = 0.4f;

    WeaponProfile legacyProfile(const std::string& key) {
        auto profile = WeaponProfile::load(key);
        profile.normal *= kLegacyDamageScale;
        profile.armor *= kLegacyDamageScale;
        return profile;
    }

    void shootProfile(World& world, const std::string& key, const glm::vec3& origin,
        float deltaSec = 0.1f, const WeaponProfile* profile = nullptr) {
        auto* bullet = WorldObjectBuilder(key, world).buildBullet();
        if (profile) bullet->profile = *profile;
        else { bullet->profile.normal *= kLegacyDamageScale; bullet->profile.armor *= kLegacyDamageScale; }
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
            auto* voxel = new Voxel(glm::ivec3(10,10,20-z),0x778899,armor ? 3 : 1,
                armor ? 150 : 50);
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
    describe("TCP simulation client and server", []() {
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

        it("runs a contracts client and server over an in-process stream", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World& world = *World::instance(World::Mode::Server);
            SimulationSession session(world);
            auto streams = LocalStream::createPair();
            TcpServer server(world, session, 0, ContractInterestRadius,
                std::nullopt, 1, std::move(streams.second));
            TcpClient client;
            AssertThat(client.connectInProcess(std::move(streams.first)), IsTrue());
            server.poll();
            AssertThat(server.clientCount(), Equals(std::size_t(1)));
            const auto players = ContractRun::createPlayers(world, 1);
            server.enableCampaign(std::make_unique<ContractsCampaign>(world, players));
            server.startWorldForPlayers(players);
            const auto exchange = [&]() {
                for (int i = 0; i < 8; ++i) {
                    session.advance(SimulationTickRunner::TickDurationSeconds);
                    server.poll();
                    AssertThat(client.poll(), IsTrue());
                }
            };
            exchange();
            AssertThat(client.actor().has_value(), IsTrue());
            AssertThat(*client.actor(), Equals(players.front()));
            AssertThat(client.lobbyStatus().has_value(), IsTrue());
            AssertThat(client.lobbyStatus()->worldStarted, IsTrue());
            AssertThat(client.snapshotSequence() > 0, IsTrue());
            AssertThat(client.contractStatus().has_value(), IsTrue());
            AssertThat(client.contractStatus()->phase, Equals(ContractPhase::Station));
            const auto generatorCount = [&](EquipmentSlotKind kind = EquipmentSlotKind::ShieldGenerator) {
                const auto& contents = client.entityContents();
                const auto actor = std::find_if(contents.begin(), contents.end(),
                    [&](const auto& entry) { return entry.id == players.front(); });
                AssertThat(actor != contents.end(),IsTrue());
                return std::count_if(actor->equipment.begin(), actor->equipment.end(),
                    [kind](const auto& item) { return item.kind == kind; });
            };
            AssertThat(generatorCount(),Equals(std::ptrdiff_t(5)));
            auto* pilot = world.worldObject(players.front());
            pilot->removeVoxel(pilot->components().shieldGenerators().front());
            exchange();
            AssertThat(generatorCount(),Equals(std::ptrdiff_t(4)));
            AssertThat(client.contractStatus()->shieldCapacity,EqualsWithDelta(160.0f,0.001f));
            AssertThat(generatorCount(EquipmentSlotKind::EnergyGenerator),Equals(std::ptrdiff_t(2)));
            pilot->removeVoxel(pilot->components().energyGenerators().front());
            exchange();
            AssertThat(generatorCount(EquipmentSlotKind::EnergyGenerator),Equals(std::ptrdiff_t(1)));
            AssertThat(client.contractStatus()->weaponEnergyCapacity,Equals(50.0f));
            AssertThat(client.contractStatus()->weaponEnergyRegeneration,Equals(20.0f));
            AssertThat(client.sendContractAction(ContractActionKind::DisableInvulnerability), IsTrue());
            exchange();
            AssertThat(client.contractStatus()->invulnerable, IsFalse());
            AssertThat(client.contractStatus()->result, Equals(ContractResult::Accepted));
            AssertThat(client.sendContractAction(ContractActionKind::Ready,0,glm::ivec3(0),
                NoRouteNode,RewardChoice::None,0,ShieldType::Hull),IsTrue());
            exchange();
            AssertThat(client.contractStatus()->phase, Equals(ContractPhase::Mission));
            AssertThat(world.shieldShape() == ShieldType::Sphere,IsTrue());
            client.disconnect();
            server.poll();
            AssertThat(server.clientCount(), Equals(std::size_t(0)));
        });

        it("starts and advances a self-contained in-process contracts session", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            LocalContractSession session({});
            auto client = session.takeClient();
            AssertThrows(std::logic_error, session.takeClient());
            const auto exchange = [&]() {
                for (int i = 0; i < 8; ++i) {
                    session.advance(SimulationTickRunner::TickDurationSeconds);
                    AssertThat(client->poll(), IsTrue());
                }
            };
            exchange();
            AssertThat(client->lobbyStatus().has_value(), IsTrue());
            AssertThat(client->lobbyStatus()->worldStarted, IsTrue());
            AssertThat(client->contractStatus().has_value(), IsTrue());
            AssertThat(client->contractStatus()->phase, Equals(ContractPhase::Station));
            AssertThat(client->sendContractAction(ContractActionKind::DisableInvulnerability), IsTrue());
            exchange();
            AssertThat(client->contractStatus()->invulnerable, IsFalse());
            AssertThat(client->contractStatus()->result, Equals(ContractResult::Accepted));
            AssertThat(client->sendContractAction(
                ContractActionKind::SelectNode, 0, glm::ivec3(0), 2), IsTrue());
            exchange();
            AssertThat(client->contractStatus()->selectedNode, Equals(std::uint8_t(2)));
            AssertThat(client->sendContractAction(ContractActionKind::Ready,0,glm::ivec3(0),
                NoRouteNode,RewardChoice::None,0,ShieldType::Hull), IsTrue());
            exchange();
            AssertThat(client->contractStatus()->phase, Equals(ContractPhase::Mission));
            const auto actorContent = std::find_if(client->entityContents().begin(),
                client->entityContents().end(),[&](const auto& content) {
                    return content.id == *client->actor();
                });
            AssertThat(actorContent != client->entityContents().end(),IsTrue());
            AssertThat(actorContent->shieldType == ShieldType::Hull,IsTrue());
            AssertThat(client->contractStatus()->remaining, Equals(std::uint16_t(2)));
            AssertThat(std::count_if(client->replicaState().begin(), client->replicaState().end(),
                [](const auto& contact) { return contact.hostile; }) > 0, IsTrue());
            InputCommand command;
            command.sequence = 1;
            command.tick = client->snapshotTick() + 2;
            command.moveZ = -32768;
            AssertThat(client->sendInput(command), IsTrue());
            session.advance(0.15);
            AssertThat(client->poll(), IsTrue());
            const auto acknowledgements = client->drainAcknowledgements();
            AssertThat(std::any_of(acknowledgements.begin(), acknowledgements.end(),
                [](const auto& ack) {
                    return ack.sequence == 1 && ack.result == InputCommandResult::Accepted;
                }), IsTrue());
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
                if (i < WeaponCatalogSize) {
                    tuning.set(5, 80);
                    tuning.set(7, 3);
                    tuning.set(8, 3);
                    tuning.set(9, 2);
                    tuning.set(10, 0.5f);
                    tuning.refresh(world);
                    AssertThat(gun->profile().normal, Equals(80.0f));
                    AssertThat(gun->profile().armor, Equals(80.0f));
                    AssertThat(gun->profile().pellets, Equals(3));
                    AssertThrows(std::invalid_argument, tuning.set(7, 1.5f));
                    const auto count = world.worldObjects().size();
                    gun->fireAtPoint(range.targetShip()->position(),false);
                    world.god().spawn();
                    AssertThat(world.worldObjects().size(), Equals(count + 3));
                    for (auto* object : world.worldObjects()) {
                        if (object->objectType() != WorldObjectType::Bullet) continue;
                        const auto* bullet = static_cast<Bullet*>(object);
                        AssertThat(bullet->profile.normal, Equals(80.0f));
                        AssertThat(bullet->profile.speed, Equals(900.0f));
                        AssertThat(bullet->profile.radius, Equals(3.0f));
                        AssertThat(bullet->profile.propagationAngle, Equals(2.0f));
                        AssertThat(bullet->profile.propagationFraction, Equals(0.5f));
                    }
                    AssertThat(WeaponProfile::load(gun->projectileName()).normal,
                        Equals(tuning.fields()[5].initial));
                }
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
            Voxel source(glm::ivec3(1), 0x000A00, 1, 50);
            std::unique_ptr<Voxel> decoded(ColorCoder().newCodedVoxel(source));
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
            std::unique_ptr<Ship> ship(WorldObjectBuilder("contractbulwark", world).buildShip());
            auto& components = ship->components();
            AssertThat(components.shieldGenerators().size(),Equals(std::size_t(5)));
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
            AssertThat(shield->maxHP(),EqualsWithDelta(800.0f,0.001f));
            AssertThat(shield->hp(),EqualsWithDelta(400.0f,0.001f));
            ship->removeVoxel(components.shieldGenerators().front());
            AssertThat(shield->maxHP(),EqualsWithDelta(600.0f,0.001f));
            AssertThat(shield->hp(),EqualsWithDelta(300.0f,0.001f));
            auto replacement = std::shared_ptr<Shield>(ShieldBuilder("thinshield").build());
            components.shieldSlots().front()->setShield(replacement);
            AssertThat(replacement->maxHP(),EqualsWithDelta(120.0f,0.001f));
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
                    "basicship", "bastion", "capital", "contractbulwark", "contractflagship",
                    "contractgunner", "contractraider", "contractship", "contractwingman",
                    "eagle", "kestrel", "mistral", "flyingtortress", "mox", "lumen",
                    "piratefrigatte", "pirategunboat", "pirateheavy", "piratelight",
                    "smallpolice", "specialbasicship", "startortress"}) {
                std::unique_ptr<Ship> ship(WorldObjectBuilder(definition, world).buildShip());
                AssertThat(ship->shieldType() != ShieldType::None,IsTrue());
                AssertThat(ship->components().shieldSlots().size(),Equals(std::size_t(1)));
                AssertThat(ship->components().shieldSlots().front()->shield() != nullptr,IsTrue());
                AssertThat(ship->components().shieldGenerators().size(),IsGreaterThan(std::size_t(4)));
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
            AssertThat(target->info().definitionKey(),Equals(std::string("bastion")));
            const int initialVoxels = target->voxelCount();
            AssertThat(initialVoxels > 10000,IsTrue());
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
            const std::array<std::string, WeaponRangeScenario::GunCount> keys{{
                "pulselaser", "pulselasermk2", "heavyautocannon", "kineticrailgun",
                "plasmamortar", "scattercannon", "disruptor", "barrage",
                "gun", "ioncannon", "railgun", "snowcanon"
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
            range.selectNumber(9);
            AssertThat(range.selectedGun(),Equals(std::size_t(8)));
            range.selectNumber(9);
            AssertThat(range.selectedGun(),Equals(std::size_t(9)));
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

        it("rates usable contract damage, reactor reserves and intermittent shield recovery", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            const auto players = ContractRun::createPlayers(world,1);
            auto& ship = *world.worldObject(players.front());
            AssertThat(ContractThreat::points(ship),EqualsWithDelta(7.5f,0.001f));
            const auto load = ContractThreat::guns(ship);
            AssertThat(ContractThreat::firingFraction(load,100,40,0,5),EqualsWithDelta(1.0f,0.001f));
            AssertThat(ContractThreat::firingFraction(load,30,5,0,20) < 0.3f,IsTrue());
            const auto required = ContractThreat::burstCapacity(load,10,1);
            AssertThat(ContractThreat::firingFraction(load,required,10,1,5),EqualsWithDelta(1.0f,0.001f));
            AssertThat(ContractThreat::firingFraction(load,10,10,1,5) < 1,IsTrue());
            AssertThat(ContractThreat::shieldRecoveryPoints(200,20,2),Equals(0.0f));
            AssertThat(ContractThreat::shieldRecoveryPoints(150,50,1),EqualsWithDelta(0.45f,0.001f));
            AssertThat(ContractThreat::shieldRecoveryPoints(450,20,5),Equals(0.0f));
            for (const auto& key : {"thinshield","thinshieldmk2","fluxshield"}) {
                auto shield = std::unique_ptr<Shield>(ShieldBuilder(key).build());
                const float capacity = shield->maxHP();
                for (int cycle = 0; cycle < 3; ++cycle) {
                    shield->compensate(capacity*0.999f);
                    const float damaged = shield->hp();
                    shield->update(5);
                    const float recoveryPoints = glm::clamp(
                        (shield->hp()-damaged-60.0f)/200.0f,0.0f,0.5f);
                    AssertThat(recoveryPoints,EqualsWithDelta(ContractThreat::shieldRecoveryPoints(
                        capacity,shield->regeneration(),shield->rechargeDelay()),0.01f));
                    shield->refill();
                }
            }
            ship.components().configureWeaponEnergy(30,5,0);
            AssertThat(ContractThreat::points(ship) < 5.0f,IsTrue());
            ship.components().configureWeaponEnergy(200,80,0);
            AssertThat(ContractThreat::points(ship) > 6.0f,IsTrue());
            AssertThrows(std::invalid_argument,
                ContractThreat::firingFraction(load,100,-1,0,5));
        });

        it("loses finite weapon reserves and regeneration with reactor voxels without granting unlimited fire", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            const auto players = ContractRun::createPlayers(world,1);
            auto& ship = *world.worldObject(players.front());
            auto& components = ship.components();
            AssertThat(components.energyGenerators().size(),Equals(std::size_t(2)));
            ship.removeVoxel(components.energyGenerators().front());
            AssertThat(components.weaponEnergyCapacity(),Equals(50.0f));
            AssertThat(components.weaponEnergyRegeneration(),Equals(20.0f));
            ship.removeVoxel(components.energyGenerators().front());
            components.refillWeaponEnergy();
            components.update(10);
            AssertThat(components.weaponEnergyCapacity(),Equals(0.0f));
            AssertThat(components.weaponEnergy(),Equals(0.0f));
            AssertThat(components.consumeWeaponEnergy(10),IsFalse());
            AssertThat(components.hasFiniteWeaponEnergy(),IsTrue());
            components.configureWeaponEnergy(0,0,0);
            AssertThat(components.consumeWeaponEnergy(10),IsTrue());
        });

        it("captures only surviving attached enemy equipment before wreck removal", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            const auto players = ContractRun::createPlayers(world,1);
            ContractRun run(world,players,{},false,123);
            auto& ship = *world.worldObject(players.front());
            auto& components = ship.components();
            unsigned installed = 0;
            for (const auto& mount : components.hardpoints()) if (mount->weapon()) ++installed;
            const auto mount = std::find_if(components.hardpoints().begin(),components.hardpoints().end(),
                [](const auto& slot) { return slot->weapon() != nullptr; });
            ship.removeVoxel((*mount)->voxel());
            ship.removeVoxel(components.shieldGenerators().front());
            ship.removeVoxel(components.energyGenerators().front());
            const auto generators = components.shieldGenerators().size();
            world.god().scheduleRemoval(&ship);
            world.god().remove();
            const auto records = world.god().drainSalvage();
            AssertThat(records.size(),Equals(std::size_t(1)));
            AssertThat(records.front().actor,Equals(players.front()));
            AssertThat(records.front().weapons.size(),Equals(std::size_t(installed-1)));
            AssertThat(records.front().shields.size(),Equals(generators));
            AssertThat(records.front().energyGenerators,Equals(std::size_t(1)));
            AssertThat(world.god().drainSalvage().empty(),IsTrue());
        });

        it("keeps depth budgets and actual five-second enemy volleys valid throughout a longer run", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            const auto players = ContractRun::createPlayers(world,4);
            const auto pilot = players.front();
            ContractRun run(world,players,{},false,123);
            std::uint64_t sequence = 0;
            AssertThat(run.status(pilot).route.size(),Equals(std::size_t(32)));
            for (unsigned depth = 1; depth <= FinaleRow; ++depth) {
                auto state = run.status(pilot);
                auto node = state.route.end();
                for (auto candidate = state.route.begin(); candidate != state.route.end(); ++candidate) {
                    const auto index = candidate-state.route.begin();
                    if ((state.route[state.currentNode].links & (1u << index)) &&
                        candidate->kind == RouteNodeKind::Attack &&
                        (node == state.route.end() || candidate->lane == 1)) node = candidate;
                }
                AssertThat(node != state.route.end(),IsTrue());
                const auto next = static_cast<std::uint8_t>(node-state.route.begin());
                const bool risky = node->level > 1;
                run.act(pilot,{++sequence,state.mission,ContractActionKind::SelectNode,0,glm::ivec3(0),next});
                for (const auto player : players)
                    run.act(player,{++sequence,run.status(player).mission,ContractActionKind::Ready});
                state = run.status(pilot);
                const auto budget = ContractThreat::budget(depth,risky,depth == FinaleRow)*players.size();
                AssertThat(state.encounterThreat <= budget+0.001f,IsTrue());
                AssertThat(state.encounterThreat >= budget*0.99f,IsTrue());
                std::vector<Ship*> enemies;
                for (auto* enemy : world.ships()) if (run.isEnemy(*world.entityId(enemy))) {
                    enemies.push_back(enemy);
                    enemy->character()->setTask(nullptr);
                    auto& components = enemy->components();
                    for (int tick = 0; tick < 150; ++tick) {
                        for (const auto& slot : components.hardpoints()) {
                            auto* gun = dynamic_cast<Gun*>(slot->weapon().get());
                            if (!gun || !gun->canFire()) continue;
                            const float before = components.weaponEnergy();
                            const float cost = components.effectiveGunEnergyCost(gun->energyCost());
                            gun->fireAtPoint(slot->voxel()->position()+glm::vec3(0,0,-1000),false);
                            AssertThat(before-components.weaponEnergy(),EqualsWithDelta(cost,0.001f));
                        }
                        components.update(1.0f/30.0f);
                    }
                }
                world.god().clearPending();
                for (auto* enemy : enemies) world.god().scheduleRemoval(enemy);
                world.god().remove();
                run.update();
                state = run.status(pilot);
                AssertThat(state.phase,Equals(ContractPhase::Reward));
                AssertThat(std::all_of(state.loot.begin(),state.loot.end(),[](const auto& item) {
                    return item.kind != LootKind::None;
                }),IsTrue());
                for (const auto player : players)
                    run.act(player,{++sequence,run.status(player).mission,ContractActionKind::ClaimReward,0,glm::ivec3(0),
                        NoRouteNode,creditChoice(run.status(player))});
            }
            AssertThat(run.status(pilot).phase,Equals(ContractPhase::Complete));
        });

        it("offers repeatable condition-based salvage and never invents destroyed weapons", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            Property<float>("contracts.weaponSalvageChance").set(1);
            Property<float>("contracts.generatorSalvageChance").set(1);
            std::array<ContractLoot,3> previous{};
            bool sawWeapon = false, sawShield = false, sawEnergy = false;
            for (unsigned attempt = 0; attempt < 10; ++attempt) {
                World::reset(false);
                WorldResetGuard guard;
                auto& world = *World::instance(World::Mode::Server);
                const auto players = ContractRun::createPlayers(world,1);
                ContractRun run(world,players,{},false,attempt < 2 ? 123 : 123+attempt);
                run.act(players.front(),{1,0,ContractActionKind::Ready});
                for (auto* enemy : world.ships()) {
                    if (!run.isEnemy(*world.entityId(enemy))) continue;
                    if (attempt >= 8) {
                        std::vector<Voxel*> lost;
                        for (const auto& mount : enemy->components().hardpoints())
                            lost.push_back(mount->voxel());
                        for (auto* voxel : lost) enemy->removeVoxel(voxel);
                        lost = enemy->components().shieldGenerators();
                        for (auto* voxel : lost) enemy->removeVoxel(voxel);
                        lost = enemy->components().energyGenerators();
                        for (auto* voxel : lost) enemy->removeVoxel(voxel);
                    }
                    world.god().scheduleRemoval(enemy);
                }
                world.god().remove();
                run.update();
                const auto state = run.status(players.front());
                AssertThat(state.phase,Equals(ContractPhase::Reward));
                for (std::size_t i = 0; i < state.loot.size(); ++i) {
                    const auto& offer = state.loot[i];
                    if (attempt == 1) {
                        AssertThat(offer.kind,Equals(previous[i].kind));
                        AssertThat(offer.item,Equals(previous[i].item));
                        AssertThat(offer.amount,Equals(previous[i].amount));
                    }
                    if (attempt >= 8) {
                        AssertThat(offer.kind == LootKind::Weapon,IsFalse());
                        AssertThat(offer.kind == LootKind::ShieldGenerator,IsFalse());
                        AssertThat(offer.kind == LootKind::EnergyGenerator,IsFalse());
                    } else {
                        sawWeapon = sawWeapon || offer.kind == LootKind::Weapon;
                        sawShield = sawShield || offer.kind == LootKind::ShieldGenerator;
                        sawEnergy = sawEnergy || offer.kind == LootKind::EnergyGenerator;
                    }
                }
                previous = state.loot;
                if (attempt < 8) {
                    const auto generator = std::find_if(state.loot.begin(),state.loot.end(),[](const auto& item) {
                        return item.kind == LootKind::EnergyGenerator || item.kind == LootKind::ShieldGenerator;
                    });
                    if (generator != state.loot.end()) {
                        run.act(players.front(),{2,state.mission,ContractActionKind::ClaimReward,0,glm::ivec3(0),
                            NoRouteNode,static_cast<RewardChoice>(generator-state.loot.begin()+1)});
                        const auto upgraded = run.status(players.front());
                        AssertThat(generator->kind == LootKind::EnergyGenerator ? upgraded.energyUpgrades :
                            upgraded.shieldUpgrades,Equals(std::uint8_t(2)));
                    }
                }
            }
            AssertThat(sawWeapon,IsTrue());
            AssertThat(sawShield,IsTrue());
            AssertThat(sawEnergy,IsTrue());
            loadSimulationData();
        });

        it("funds a three-to-four-times starter build through real rewards and station purchases before the finale", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            for (const auto seed : {123u,456u,789u}) {
                World::reset(false);
                WorldResetGuard guard;
                auto& world = *World::instance(World::Mode::Server);
                const auto players = ContractRun::createPlayers(world,1);
                const auto pilot = players.front();
                ContractRun run(world,players,{},false,seed);
                std::uint64_t sequence = 0;
                const auto act = [&](ContractActionKind kind, std::uint8_t weapon = 0,
                        glm::ivec3 cell = glm::ivec3(0),std::uint8_t node = NoRouteNode,
                        RewardChoice choice = RewardChoice::None,std::uint8_t shield = 0) {
                    run.act(pilot,{++sequence,run.status(pilot).mission,kind,weapon,cell,node,choice,shield});
                };
                for (unsigned depth = 1; depth < FinaleRow; ++depth) {
                    auto state = run.status(pilot);
                    std::uint8_t next = NoRouteNode;
                    int best = 10;
                    for (std::size_t i = 0; i < state.route.size(); ++i) {
                        const auto& node = state.route[i];
                        if (!(state.route[state.currentNode].links & (1u << i))) continue;
                        int rank = node.kind == RouteNodeKind::Base ? 0 :
                            node.kind == RouteNodeKind::Attack ? 2 : 3;
                        for (std::size_t j = 0; j < state.route.size(); ++j)
                            if ((node.links & (1u << j)) && state.route[j].kind == RouteNodeKind::Base)
                                rank = std::min(rank,1);
                        if (rank < best) { best = rank; next = static_cast<std::uint8_t>(i); }
                    }
                    AssertThat(next != NoRouteNode,IsTrue());
                    act(ContractActionKind::SelectNode,0,glm::ivec3(0),next);
                    act(ContractActionKind::Ready);
                    state = run.status(pilot);
                    if (state.phase == ContractPhase::Mission) {
                        for (auto* enemy : world.ships())
                            if (run.isEnemy(*world.entityId(enemy))) world.god().scheduleRemoval(enemy);
                        world.god().remove();
                        run.update();
                        act(ContractActionKind::ClaimReward,0,glm::ivec3(0),NoRouteNode,
                            creditChoice(run.status(pilot)));
                    } else if (state.phase == ContractPhase::Station) {
                        if (state.shieldBuild != 2) {
                            act(ContractActionKind::BuyShield,0,glm::ivec3(0),NoRouteNode,RewardChoice::None,2);
                            AssertThat(run.status(pilot).result,Equals(ContractResult::Accepted));
                        }
                        state = run.status(pilot);
                        if (state.credits >= state.gunPrice && state.threatPoints < 18.5f) {
                            act(ContractActionKind::BuyGun);
                            AssertThat(run.status(pilot).result,Equals(ContractResult::Accepted));
                            const auto& mounts = world.worldObject(pilot)->components().hardpoints();
                            const auto empty = std::find_if(mounts.begin(),mounts.end(),
                                [](const auto& mount) { return !mount->weapon(); });
                            const auto selected = empty != mounts.end() ? empty :
                                std::find_if(mounts.begin(),mounts.end(),[](const auto& mount) {
                                    return catalogWeaponId(mount->weapon()->equipmentKey()) == 1;
                                });
                            AssertThat(selected != mounts.end(),IsTrue());
                            act(ContractActionKind::EquipGun,state.offer,(*selected)->voxel()->cell());
                        }
                        while (run.status(pilot).threatPoints < 18.5f) {
                            state = run.status(pilot);
                            const auto kind = state.shieldUpgrades < MaxRunUpgradeStacks ?
                                ContractActionKind::UpgradeShield : state.damageUpgrades < MaxRunUpgradeStacks ?
                                ContractActionKind::UpgradePayload : ContractActionKind::UpgradeEnergy;
                            const auto stacks = kind == ContractActionKind::UpgradeShield ? state.shieldUpgrades :
                                kind == ContractActionKind::UpgradePayload ? state.damageUpgrades : state.energyUpgrades;
                            if (stacks == MaxRunUpgradeStacks || state.credits < 75u+stacks*25u) break;
                            act(kind);
                            AssertThat(run.status(pilot).result,Equals(ContractResult::Accepted));
                        }
                    }
                }
                const auto points = run.status(pilot).threatPoints;
                AssertThat(points >= 3*ContractThreat::StarterPoints,IsTrue());
                AssertThat(points <= 4*ContractThreat::StarterPoints,IsTrue());
                AssertThat(run.status(pilot).basesVisited,Equals(std::uint16_t(5)));
            }
        });

        it("spends contract energy once per volley and honors an optional recharge delay", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            const auto actor = ContractRun::createPlayers(world,1).front();
            auto& components = world.worldObject(actor)->components();
            const auto slot = components.hardpoints().front();
            slot->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder("scattercannon").build()));
            auto* gun = static_cast<Gun*>(slot->weapon().get());
            const auto aim = slot->voxel()->position()+glm::vec3(0,0,-100);
            components.configureWeaponEnergy(16,10,1);
            gun->fireAtPoint(slot->voxel()->position()+glm::vec3(0,0,100),false);
            AssertThat(components.weaponEnergy(),Equals(16.0f));
            gun->fireAtPoint(aim,false);
            world.god().spawn();
            AssertThat(components.weaponEnergy(),Equals(0.0f));
            const auto projectiles = world.worldObjects().size();
            AssertThat(projectiles,Equals(std::size_t(9)));
            gun->update(10);
            gun->fireAtPoint(aim,false);
            world.god().spawn();
            AssertThat(world.worldObjects().size(),Equals(projectiles));
            components.update(0.5f);
            AssertThat(components.weaponEnergy(),Equals(0.0f));
            components.update(1.0f);
            AssertThat(components.weaponEnergy(),EqualsWithDelta(5.0f,0.0001f));
            components.update(10);
            AssertThat(components.weaponEnergy(),Equals(16.0f));
            gun->fireAtPoint(aim,false);
            world.god().spawn();
            AssertThat(world.worldObjects().size(),Equals(projectiles+8));
            AssertThat(components.weaponEnergy(),Equals(0.0f));
        });

        it("shares contract energy across mounts and fairly rotates firing priority", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            world.worldLogic().setWeaponEventReplicationEnabled(true);
            const auto actor = ContractRun::createPlayers(world,1).front();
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

        it("sustains the two-gun starter pair and breaks an identical ship's shield in five seconds", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            const auto pilots = ContractRun::createPlayers(world, 2);
            auto* shooter = world.worldObject(pilots[0]);
            auto* target = world.worldObject(pilots[1]);
            const glm::quat forward(1, 0, 0, 0);
            shooter->updateTransformAndGeode(glm::vec3(0), forward);
            target->updateTransformAndGeode(glm::vec3(0, 0, -200), forward);
            target->info().setInvulnerable(false);
            auto& components = shooter->components();
            AssertThat(components.hardpoints().size(), Equals(std::size_t(5)));
            std::vector<glm::ivec3> fitted;
            for (const auto& mount : components.hardpoints()) {
                AssertThat(mount->mountable("pulselaser"), IsTrue());
                if (mount->weapon()) {
                    AssertThat(mount->weapon()->equipmentKey(), Equals(std::string("pulselaser")));
                    fitted.push_back(mount->voxel()->cell());
                }
            }
            AssertThat(fitted.size(), Equals(std::size_t(2)));
            AssertThat(fitted[0].x + fitted[1].x, Equals(14));
            const auto shield = target->components().shieldSlots().front()->shield();
            world.worldLogic().setWeaponEventReplicationEnabled(true);
            SimulationSession session(world);
            InputCommand command{1};
            command.tick = session.tickIndex();
            command.buttons = FirePrimary;
            command.firePoint = glm::vec3(0, 0, -200);
            AssertThat(session.submitInputCommand(pilots[0], command), Equals(InputCommandResult::Queued));
            const float tick = static_cast<float>(SimulationTickRunner::TickDurationSeconds);
            float shieldDownAt = -1, lowestEnergy = components.weaponEnergy();
            std::size_t shots = 0;
            // 290 ticks covers volleys at 0, 0.5, ... 9.5 s: twenty per gun.
            for (int i = 0; i < 290; ++i) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
                shots += world.worldLogic().drainWeaponFiredEvents().size();
                lowestEnergy = std::min(lowestEnergy, components.weaponEnergy());
                if (shieldDownAt < 0 && shield->hp() <= 0.01f) shieldDownAt = (i+1)*tick;
            }
            AssertThat(shield->maxHP(), Equals(200.0f));
            AssertThat(shieldDownAt, EqualsWithDelta(4.9f, 0.15f));
            AssertThat(shots, Equals(std::size_t(40)));
            AssertThat(lowestEnergy >= 80.0f - 0.01f, IsTrue());
        });

        it("recovers broken contract shield builds after damage delays and accounts for partial ticks", []() {
            loadSimulationData();
            for (std::uint8_t id = 1; id <= ShieldCatalogSize; ++id) {
                const auto profile = catalogShield(id);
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
            auto* voxel = new Voxel(glm::ivec3(10,10,20),0x778899,1,50);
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
            AssertThat(voxel->hp() < 50.0f,IsTrue());
            AssertThat(shield->rechargeRemaining(),EqualsWithDelta(5.0f,0.0001f));
            for (int i = 0; i < 49; ++i) world.update(0.1f);
            AssertThat(shield->hp(),Equals(0.0f));
            world.update(0.1f);
            AssertThat(shield->hp(),EqualsWithDelta(0.0f,0.0001f));
            world.update(0.1f);
            AssertThat(shield->hp() > 0,IsTrue());
        });

        it("resolves contract hull budgets through surface or narrow-cone propagation", []() {
            loadSimulationData();
            for (const auto& test : std::vector<std::tuple<std::string,int,float>>{
                    {"pulselaser_bullet",0,40},{"pulselasermk2_bullet",0,35},
                    {"heavyautocannon_bullet",0,20},{"kineticrailgun_bullet",1,25}}) {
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

        it("spends contract rail energy across armor and normal blocks without duplication", []() {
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

        it("keeps contract plasma damage on exposed surfaces rather than hidden layers", []() {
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

        it("spreads blast damage over intact exposed voxels but not through them", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = blockTarget(world,2);
            target->addVoxel(new Voxel(glm::ivec3(11,10,20),0x778899,1,50));
            const auto origin = target->voxel(glm::ivec3(10,10,20))->position()+glm::vec3(0,0,10);
            shootProfile(world,"plasmamortar_bullet",origin);
            const auto first = target->voxel(glm::ivec3(10,10,20))->hp();
            const auto neighbour = target->voxel(glm::ivec3(11,10,20))->hp();
            AssertThat(first < neighbour && neighbour < 50.0f,IsTrue());
            AssertThat(first + neighbour,EqualsWithDelta(60.0f,0.001f));
            AssertThat(target->voxel(glm::ivec3(10,10,19))->hp(),Equals(50.0f));
        });

        it("carries blast overkill to newly exposed voxels without exceeding its budget", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = blockTarget(world,2);
            target->removeVoxel(target->voxel(glm::ivec3(10,10,20)));
            target->addVoxel(new Voxel(glm::ivec3(10,10,20),0x778899,1,5));
            target->addVoxel(new Voxel(glm::ivec3(11,10,20),0x778899,1,50));
            const auto origin = target->voxel(glm::ivec3(10,10,20))->position()+glm::vec3(0,0,10);
            shootProfile(world,"plasmamortar_bullet",origin);
            AssertThat(target->voxel(glm::ivec3(10,10,20)) == nullptr,IsTrue());
            const float neighbour = target->voxel(glm::ivec3(11,10,20))->hp();
            const float behind = target->voxel(glm::ivec3(10,10,19))->hp();
            AssertThat(neighbour < 50.0f && behind < 50.0f,IsTrue());
            AssertThat((50.0f - neighbour) + (50.0f - behind) + 5.0f,
                EqualsWithDelta(40.0f,0.001f));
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

        it("balances blast damage equally against armor and normal blocks", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = blockTarget(world,2);
            target->removeVoxel(target->voxel(glm::ivec3(10,10,20)));
            auto* armor = new Voxel(glm::ivec3(10,10,20),0x778899,3,5);
            armor->setArmored(true);
            target->addVoxel(armor);
            const auto origin = armor->position()+glm::vec3(0,0,10);
            shootProfile(world,"plasmamortar_bullet",origin);
            AssertThat(target->voxel(glm::ivec3(10,10,20)) == nullptr,IsTrue());
            // Armor spends the same 40-point budget as normal hull.
            AssertThat(target->voxel(glm::ivec3(10,10,19))->hp(),
                EqualsWithDelta(15.0f,0.001f));
        });

        it("carries successive blast waves only within the configured range", []() {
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
            auto profile = legacyProfile("plasmamortar_bullet");
            profile.radius = 3;
            shootProfile(world,"plasmamortar_bullet",origin,0.1f,&profile);
            AssertThat(target->voxel(glm::ivec3(10,10,20)) == nullptr,IsTrue());
            AssertThat(target->voxel(glm::ivec3(10,10,19)) == nullptr,IsTrue());
            AssertThat(target->voxel(glm::ivec3(10,10,18)) == nullptr,IsTrue());
            AssertThat(target->voxel(glm::ivec3(10,10,17))->hp(),Equals(50.0f));
        });

        it("limits the blast cone and applies its propagation fraction at the virtual point", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = blockTarget(world,1);
            target->addVoxel(new Voxel(glm::ivec3(11,10,20),0x778899,1,50));
            const auto origin = target->voxel(glm::ivec3(10,10,20))->position()+glm::vec3(0,0,10);
            auto profile = legacyProfile("plasmamortar_bullet");
            profile.propagationAngle = 0;
            profile.propagationFraction = 0.5f;
            shootProfile(world,"plasmamortar_bullet",origin,0.1f,&profile);
            AssertThat(target->voxel(glm::ivec3(10,10,20))->hp(),EqualsWithDelta(30.0f,0.001f));
            AssertThat(target->voxel(glm::ivec3(11,10,20))->hp(),Equals(50.0f));
        });

        it("measures blast range in target voxel lengths at different scales", []() {
            loadSimulationData();
            float reference = 0;
            for (float scale : {1.0f,2.0f}) {
                World::reset(false);
                WorldResetGuard resetGuard;
                auto& world = *World::instance(World::Mode::Server);
                auto* target = new WorldObject();
                target->setWorld(world);
                target->transform().setScale(scale);
                target->addVoxel(new Voxel(glm::ivec3(10,10,20),0x778899,1,50));
                target->addVoxel(new Voxel(glm::ivec3(11,10,20),0x778899,1,50));
                world.god().scheduleSpawn(target);
                world.god().spawn();
                const auto origin = target->voxel(glm::ivec3(10,10,20))->position()+
                    glm::vec3(0,0,10 * scale);
                shootProfile(world,"plasmamortar_bullet",origin);
                const float hp = target->voxel(glm::ivec3(11,10,20))->hp();
                AssertThat(hp < 50.0f,IsTrue());
                if (scale == 1) reference = hp;
                else AssertThat(hp,EqualsWithDelta(reference,0.001f));
            }
        });

        it("starts blast only at the hull after a partial shield hit", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            auto* target = new Ship(world);
            target->setWorld(world);
            target->setShieldType(ShieldType::Sphere);
            auto* first = new Voxel(glm::ivec3(10,10,20),0x778899,1,50);
            auto* neighbour = new Voxel(glm::ivec3(11,10,20),0x778899,1,50);
            target->addVoxel(first);
            target->addVoxel(neighbour);
            auto slot = std::make_shared<ShieldSlot>(&target->components(),0);
            slot->setMountable("thinshield",true);
            slot->setShield(std::shared_ptr<Shield>(ShieldBuilder("thinshield").build()));
            target->components().addShieldSlot(slot);
            world.god().scheduleSpawn(target);
            world.god().spawn();
            const auto origin = first->position()+glm::vec3(0,0,10);
            shootProfile(world,"plasmamortar_bullet",origin);
            AssertThat(slot->shield()->hp(),Equals(160.0f));
            AssertThat(first->hp(),Equals(50.0f));
            AssertThat(neighbour->hp(),Equals(50.0f));
            slot->shield()->setHP(20);
            shootProfile(world,"plasmamortar_bullet",origin);
            AssertThat(slot->shield()->hp(),Equals(0.0f));
            AssertThat(first->hp() < 50.0f && neighbour->hp() < 50.0f,IsTrue());
            AssertThat(first->hp() + neighbour->hp(),EqualsWithDelta(80.0f,0.001f));
        });

        it("enforces contract projectile travel distance before a distant hull", []() {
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

        it("absorbs contract energy once and passes only shield overflow to hull", []() {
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
            AssertThat(voxel->hp(),EqualsWithDelta(35.0f,0.001f));
        });

        it("intercepts a legacy projectile spawned inside an active sphere", []() {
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
            auto* bullet = WorldObjectBuilder("gunbullet",world).buildBullet();
            bullet->transform().setPosition({0,0,0});
            world.god().scheduleSpawn(SpawnRequest(bullet,false));
            world.god().spawn();
            AssertThat(bullet->spawnState() == SpawnState::Spawned,IsTrue());
            world.worldLogic().update(0.01f);
            AssertThat(shield->hp() < shield->maxHP(),IsTrue());
            AssertThat(voxel->hp(),Equals(50.0f));
            const float hp = shield->hp();
            target->info().setInvulnerable(true);
            auto* next = WorldObjectBuilder("gunbullet",world).buildBullet();
            next->transform().setPosition({0,0,0});
            world.god().scheduleSpawn(next);
            world.god().spawn();
            world.worldLogic().update(0.01f);
            AssertThat(shield->hp(),Equals(hp));
            AssertThat(voxel->hp(),Equals(50.0f));
        });

        it("fires eight contract scatter pellets with one shared volley budget", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            const auto pilot = ContractRun::createPlayers(world,1).front();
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

        it("scatters contract shots inside a small deterministic aim cone", []() {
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
            auto* ship = world.worldObject(ContractRun::createPlayers(world, 1).front());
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

        it("aims a contract pilot's primary fire from TCP independently of steering", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);
            const auto pilot = ContractRun::createPlayers(*world, 1).front();
            auto* ship = static_cast<Ship*>(world->worldObject(pilot));
            const auto orientation = glm::angleAxis(0.7f, glm::vec3(0, 1, 0));
            ship->updateTransformAndGeode(glm::vec3(120, 25, -80), orientation);
            SimulationSession session(*world);
            TcpServer server(*world, session, 0, 650.0f, pilot);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            for (int attempt = 0; attempt < 100 && !client.actor(); ++attempt) {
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
            for (int attempt = 0; attempt < 100 && !bullet; ++attempt) {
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

        it("leads a crossing target separately for each contract gun and ignores stale targets", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            const auto pilots = ContractRun::createPlayers(world, 2);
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
            command.firePoint = glm::vec3(-60, 0, -300); // Not the assisted aim.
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
                    std::tan(glm::radians(Property<float>::get("pulselaser_bullet.impact.scatter")));
                AssertThat(glm::distance(spawn + velocity * time,
                    targetStart + targetVelocity * time) < 0.1f + scatterRadius, IsTrue());
                directions.push_back(glm::normalize(velocity));
            }
            AssertThat(directions.size(), Equals(std::size_t(2)));
            AssertThat(glm::distance(directions[0], directions[1]) > 0.02f, IsTrue());
        });

        it("hits a hollow stationary hull with assisted fire instead of shooting through its center", []() {
            loadSimulationData();
            World world(World::Mode::Server);
            auto* shooter = WorldObjectBuilder("contractship", world).buildShip();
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

        it("keeps all authored contract and legacy gun speeds within the launch speed band", []() {
            loadSimulationData();
            std::size_t guns = 0;
            for (const auto& entry : std::filesystem::directory_iterator("data/equipment/weapons")) {
                if (entry.path().extension() != ".ini") continue;
                const auto key = entry.path().stem().string();
                if (Property<std::string>::get(key + ".general.type") != "gun") continue;
                const auto projectile = Property<std::string>::get(key + ".general.bullet");
                const float speed = Property<float>::get(projectile + ".general.speed");
                AssertThat(speed >= 375.0f && speed <= 625.0f, IsTrue());
                ++guns;
            }
            AssertThat(guns >= WeaponCatalogSize, IsTrue());
        });

        it("protects contract player shields and hull while leaving enemies damageable", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);
            const auto players = ContractRun::createPlayers(*world, 1);
            ContractRun run(*world, players);
            const auto pilot = players.front();
            auto* ship = static_cast<Ship*>(world->worldObject(pilot));
            Voxel* voxel = ship->voxelMap().begin()->second;
            const float hp = voxel->hp();
            const auto shield = ship->components().shieldSlots().front()->shield();
            const float shieldHP = shield->hp();
            const int count = ship->voxelCount();
            AssertThat(run.status(pilot).invulnerable, IsTrue());
            world->worldLogic().processDamageImpacts({
                DamageImpact(ship, voxel, glm::vec3(1000000.0f, 0.0f, 0.0f), 1.0f)
            });
            AssertThat(voxel->hp(), Equals(hp));
            AssertThat(shield->hp(), Equals(shieldHP));
            AssertThat(ship->voxelCount(), Equals(count));

            run.act(pilot, {1, 0, ContractActionKind::DisableInvulnerability});
            AssertThat(run.status(pilot).invulnerable, IsFalse());
            shield->setHP(10.0f);
            world->worldLogic().processDamageImpacts({
                DamageImpact(ship, voxel, glm::vec3(5.0f, 0.0f, 0.0f), 1.0f)
            });
            AssertThat(shield->hp(), Equals(5.0f));
            shield->setHP(0.0f);
            const float damage = std::min(hp * 0.5f, 2.0f);
            world->worldLogic().processDamageImpacts({
                DamageImpact(ship, voxel, glm::vec3(damage, 0.0f, 0.0f), 1.0f)
            });
            AssertThat(voxel->hp(), Equals(hp - damage));
            run.act(pilot, {2, 0, ContractActionKind::Ready});
            // A preference change must survive a concurrent mission transition.
            run.act(pilot, {3, 0, ContractActionKind::EnableInvulnerability});
            AssertThat(run.status(pilot).result, Equals(ContractResult::Accepted));
            AssertThat(run.status(pilot).invulnerable, IsTrue());
            world->worldLogic().processDamageImpacts({
                DamageImpact(ship, voxel, glm::vec3(damage, 0.0f, 0.0f), 1.0f)
            });
            AssertThat(voxel->hp(), Equals(hp - damage));
            run.act(pilot, {1, 1, ContractActionKind::DisableInvulnerability});
            AssertThat(run.status(pilot).result, Equals(ContractResult::StaleRequest));
            AssertThat(run.status(pilot).invulnerable, IsTrue());
            for (Ship* enemy : world->ships()) {
                if (enemy == ship) continue;
                AssertThat(enemy->info().invulnerable(), IsFalse());
                enemy->setShieldType(ShieldType::None);
                Voxel* target = enemy->voxelMap().begin()->second;
                const float before = target->hp();
                world->worldLogic().processDamageImpacts({
                    DamageImpact(enemy, target, glm::vec3(before * 0.5f, 0.0f, 0.0f), 1.0f)
                });
                AssertThat(target->hp(), Equals(before * 0.5f));
            }
        });

        it("loads distinct contract attacks with authored enemies shields and debris", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            for (std::uint8_t id = 1; id <= 3; ++id) {
                World::reset(false);
                WorldResetGuard resetGuard;
                auto& world = *World::instance(World::Mode::Server);
                const auto players = ContractRun::createPlayers(world,1);
                ContractRun run(world,players);
                run.act(players[0],{1,0,ContractActionKind::SelectNode,0,glm::ivec3(0),id});
                run.act(players[0],{2,run.status(players[0]).mission,ContractActionKind::Ready});
                const auto level = contractLevel(run.status(players[0]).route[id].level);
                const auto state = run.status(players[0]);
                AssertThat(state.remaining >= 1 && state.remaining <= 2,IsTrue());
                const auto budget = ContractThreat::budget(1,id > 1,false);
                AssertThat(state.encounterThreat <= budget+0.001f,IsTrue());
                AssertThat(state.encounterThreat >= budget*0.99f,IsTrue());
                AssertThat(level.objective.empty(), IsFalse());
                AssertThat(std::find(level.layouts.begin(), level.layouts.end(), run.coverLayout()) !=
                    level.layouts.end(), IsTrue());
                const glm::vec3 pilot = world.worldObject(players[0])->position();
                std::size_t cover = 0;
                for (auto* object : world.worldObjects()) {
                    if (dynamic_cast<Ship*>(object)) continue;
                    ++cover;
                    const auto& name = object->info().name();
                    const bool rock = name == "ASTEROID";
                    AssertThat(rock || name == "WRECKAGE" || name == "DERELICT HULK", IsTrue());
                    const bool rocky = run.coverLayout() == procedural::CoverLayout::AsteroidField ||
                        run.coverLayout() == procedural::CoverLayout::AsteroidLine;
                    AssertThat(rock, Equals(rocky));
                    // Cover lies along the approach, between the pilot and the enemy line.
                    AssertThat(object->position().z < pilot.z, IsTrue());
                    AssertThat(std::abs(object->position().x - pilot.x) < 800.0f, IsTrue());
                }
                AssertThat(cover == 0, Equals(run.coverLayout() == procedural::CoverLayout::Empty));
                AssertThat(world.worldObjects().size(),
                    Equals(std::size_t(1 + state.remaining) + cover));
                std::vector<std::pair<Ship*, std::shared_ptr<FightTask>>> squad;
                for (auto* ship : world.ships()) {
                    if (world.entityId(ship) == players[0]) continue;
                    squad.emplace_back(ship, std::dynamic_pointer_cast<FightTask>(ship->character()->task()));
                    AssertThat(glm::distance(ship->position(), pilot) > contractEngagementRange(), IsTrue());
                }
                for (int tick = 0; tick < 30; ++tick) {
                    world.update(1.0f / 30.0f);
                    run.update();
                }
                for (const auto& member : squad) AssertThat(member.second->engaged(), IsFalse());
                squad.front().first->voxelMap().begin()->second->applyDamage(1.0f);
                for (std::uint32_t tick = 0; tick < Ship::AiUpdateIntervalTicks; ++tick)
                    world.update(1.0f / 30.0f);
                run.update();
                // One ambushed ship alerts the whole squad.
                for (const auto& member : squad) AssertThat(member.second->engaged(), IsTrue());
                for (auto* ship : world.ships()) {
                    if (world.entityId(ship) == players[0]) continue;
                    if (id == 3) {
                        AssertThat(ship->components().shieldSlots().empty(),IsFalse());
                        AssertThat(ship->components().shieldSlots().front()->shield()->hp() > 0,IsTrue());
                    }
                    AssertThat(std::any_of(ship->components().hardpoints().begin(),
                        ship->components().hardpoints().end(),[](const auto& slot) {
                            return slot->weapon() && catalogWeaponId(slot->weapon()->equipmentKey()) != 0;
                        }),IsTrue());
                    AssertThat(ContractThreat::firingFraction(ContractThreat::guns(*ship),
                        ship->components().weaponEnergyCapacity(),ship->components().weaponEnergyRegeneration(),
                        ship->components().weaponEnergyDelay(),5),EqualsWithDelta(1.0f,0.0001f));
                }
            }
        });

        it("flies both two-enemy contract ships with bounded normal engine inputs", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World world(World::Mode::Server);
            const auto players = ContractRun::createPlayers(world, 1);
            ContractRun run(world, players);
            run.act(players[0], {1, 0, ContractActionKind::SelectNode, 0, glm::ivec3(0), 2});
            run.act(players[0], {2, run.status(players[0]).mission, ContractActionKind::Ready});
            std::vector<Ship*> enemies;
            std::vector<glm::vec3> starts;
            for (auto* ship : world.ships()) {
                if (world.entityId(ship) == players[0]) continue;
                enemies.push_back(ship);
                starts.push_back(ship->position());
                const auto task = std::dynamic_pointer_cast<FightTask>(ship->character()->task());
                AssertThat(bool(task), IsTrue());
                AssertThat(task->archetype(), Equals(AiArchetype::Interceptor));
                task->engage();
                for (const auto& mount : ship->components().hardpoints()) mount->setWeapon(nullptr);
            }
            AssertThat(enemies.size(), Equals(std::size_t(2)));
            for (int tick = 0; tick < 90; ++tick) {
                world.update(1.0f / 30.0f);
                for (auto* ship : enemies) {
                    const auto& input = ship->components().engineState();
                    AssertThat(glm::length(input.directional()) <= 1.00001f, IsTrue());
                    AssertThat(glm::length(input.angular()) <= 1.00001f, IsTrue());
                    const auto power = ship->components().enginePower();
                    const float maxThrust = std::max({power.directional().x, power.directional().y,
                        power.directional().z, power.directional().w}) / ship->physics().maxMass();
                    const float maxTurn = std::max({power.angular().x, power.angular().y,
                        power.angular().z}) / ship->physics().maxMass();
                    AssertThat(glm::length(ship->physics().speed().directional()) <=
                        maxThrust / ship->physics().directionalDampening() + 0.1f, IsTrue());
                    AssertThat(glm::length(ship->physics().speed().angular()) <=
                        maxTurn / ship->physics().angularDampening() + 0.1f, IsTrue());
                }
            }
            for (std::size_t i = 0; i < enemies.size(); ++i)
                AssertThat(glm::distance(enemies[i]->position(), starts[i]) > 1.0f, IsTrue());
        });

        it("validates shared contract destinations and requires fresh co-op readiness", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            const auto players = ContractRun::createPlayers(world,2);
            ContractRun run(world,players);
            run.act(players[0],{1,0,ContractActionKind::Ready});
            run.act(players[1],{1,0,ContractActionKind::SelectNode,0,glm::ivec3(0),2});
            AssertThat(run.status(players[0]).readyPlayers,Equals(std::uint8_t(0)));
            run.act(players[0],{2,0,ContractActionKind::Ready});
            AssertThat(run.status(players[0]).result,Equals(ContractResult::StaleRequest));
            AssertThat(run.status(players[0]).acknowledgedSequence,Equals(std::uint64_t(2)));
            const auto revision = run.status(players[0]).mission;
            run.act(players[0],{3,revision,ContractActionKind::Ready});
            run.act(players[1],{2,revision,ContractActionKind::Ready});
            auto shield = world.worldObject(players[0])->components().shieldSlots().front()->shield();
            shield->setHP(42);
            for (auto* ship : world.ships())
                if (std::find(players.begin(),players.end(),*world.entityId(ship)) == players.end())
                    world.god().scheduleRemoval(ship);
            world.god().remove();
            run.update();
            run.act(players[0],{4,run.status(players[0]).mission,ContractActionKind::ClaimReward,
                0,glm::ivec3(0),NoRouteNode,creditChoice(run.status(players[0]))});
            run.act(players[1],{3,run.status(players[1]).mission,ContractActionKind::ClaimReward,
                0,glm::ivec3(0),NoRouteNode,creditChoice(run.status(players[1]))});
            auto state = run.status(players[0]);
            AssertThat(state.phase,Equals(ContractPhase::Route));
            AssertThat(shield->hp(),Equals(42.0f));
            std::uint8_t base = NoRouteNode, encounter = NoRouteNode;
            for (std::size_t i = 0; i < state.route.size(); ++i)
                if (state.route[state.currentNode].links & (1u << i)) {
                    if (state.route[i].kind == RouteNodeKind::Base) base = static_cast<std::uint8_t>(i);
                    if (state.route[i].kind == RouteNodeKind::Encounter) encounter = static_cast<std::uint8_t>(i);
                }
            run.act(players[0],{5,state.mission,ContractActionKind::SelectNode,0,glm::ivec3(0),16});
            AssertThat(run.status(players[0]).result,Equals(ContractResult::InvalidRoute));
            run.act(players[0],{6,state.mission,ContractActionKind::SelectNode,0,glm::ivec3(0),encounter});
            AssertThat(run.status(players[0]).result,Equals(ContractResult::Accepted));
            AssertThat(run.status(players[0]).selectedNode,Equals(encounter));
            run.act(players[0],{7,run.status(players[0]).mission,ContractActionKind::SelectNode,0,glm::ivec3(0),base});
            const auto baseRevision = run.status(players[0]).mission;
            run.act(players[0],{8,baseRevision,ContractActionKind::Ready});
            run.act(players[1],{4,baseRevision,ContractActionKind::Ready});
            AssertThat(run.status(players[0]).phase,Equals(ContractPhase::Station));
            AssertThat(shield->hp(),Equals(shield->maxHP()));
            AssertThat(run.status(players[0]).credits,Equals(state.credits));
            auto* ship = world.worldObject(players[0]);
            auto* voxel = std::find_if(ship->voxelMap().begin(),ship->voxelMap().end(),
                [](const auto& entry) {
                    return dynamic_cast<HardpointVoxel*>(entry.second) == nullptr;
                })->second;
            const auto cell = voxel->cell();
            ship->removeVoxel(voxel);
            const auto quote = run.status(players[0]);
            AssertThat(quote.repairPrice,Equals(std::uint32_t(1)));
            run.act(players[0],{9,quote.mission,ContractActionKind::RepairHull});
            AssertThat(ship->voxel(cell)->hp(),Equals(ship->voxel(cell)->maxHP()));
            AssertThat(run.status(players[0]).credits,Equals(state.credits-1));
            run.act(players[0],{10,quote.mission,ContractActionKind::RepairHull});
            AssertThat(run.status(players[0]).result,Equals(ContractResult::HullIntact));
            AssertThat(run.status(players[0]).credits,Equals(state.credits-1));
        });

        it("carries only missing voxels between sorties and checkpoints until paid reconstruction", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            struct CheckpointFile {
                std::filesystem::path path = std::filesystem::temp_directory_path() /
                    ("voxellancer-repair-" + std::to_string(std::random_device{}()) + ".checkpoint");
                ~CheckpointFile() {
                    std::error_code error;
                    std::filesystem::remove(path,error);
                }
            } save;
            glm::ivec3 damagedCell, lostMount, emptyMount, lostEngine, lostShield, lostEnergy;
            std::size_t hullCount = 0, mountCount = 0, engineCount = 0;
            float fullHP = 0, originalMass = 0;
            ContractStatus docked;
            const auto price = catalogWeapon(6).price / 2 + 4;
            {
                World::reset(false);
                WorldResetGuard guard;
                auto& world = *World::instance(World::Mode::Server);
                const auto players = ContractRun::createPlayers(world,1);
                const auto pilot = players.front();
                ContractRun run(world,players,save.path,false,123);
                auto* ship = world.worldObject(pilot);
                hullCount = ship->voxelMap().size();
                mountCount = ship->components().hardpoints().size();
                engineCount = ship->components().engineSlots().size();
                originalMass = ship->physics().mass();
                const auto normal = std::find_if(ship->voxelMap().begin(),ship->voxelMap().end(),
                    [](const auto& entry) { return typeid(*entry.second) == typeid(Voxel); });
                AssertThat(normal != ship->voxelMap().end(),IsTrue());
                damagedCell = normal->first;
                fullHP = normal->second->maxHP();
                normal->second->applyDamage(1);
                run.act(pilot,{1,0,ContractActionKind::RepairHull});
                AssertThat(run.status(pilot).result,Equals(ContractResult::HullIntact));
                AssertThat(run.status(pilot).repairPrice,Equals(std::uint32_t(0)));
                AssertThat(normal->second->hp(),Equals(normal->second->maxHP()-1));
                normal->second->restoreHP();
                for (const auto& mount : ship->components().hardpoints()) {
                    if (mount->weapon()) lostMount = mount->voxel()->cell();
                    else emptyMount = mount->voxel()->cell();
                }
                auto loadout = run.loadout(pilot);
                for (auto& mount : loadout.mounts)
                    if (mount.cell == lostMount) mount.weapon = 6;
                run.setLoadout(pilot,loadout);
                ship->removeVoxel(ship->voxel(emptyMount));
                run.act(pilot,{2,0,ContractActionKind::RepairHull});
                AssertThat(run.status(pilot).result,Equals(ContractResult::InsufficientCredits));
                AssertThat(ship->voxel(emptyMount) == nullptr,IsTrue());
                lostEngine = ship->components().engineSlots().front()->voxel()->cell();
                lostShield = ship->components().shieldGenerators().front()->cell();
                lostEnergy = ship->components().energyGenerators().front()->cell();
                std::uint64_t sequence = 2;
                const auto act = [&](ContractActionKind kind, std::uint8_t node = NoRouteNode) {
                    run.act(pilot,{++sequence,run.status(pilot).mission,kind,0,glm::ivec3(0),node});
                };
                const auto travel = [&](RouteNodeKind kind) {
                    const auto state = run.status(pilot);
                    auto chosen = NoRouteNode;
                    for (std::size_t i = 0; i < state.route.size(); ++i)
                        if ((state.route[state.currentNode].links & (1u << i)) &&
                            state.route[i].kind == kind) {
                            chosen = static_cast<std::uint8_t>(i);
                            if (state.route[i].lane == 1) break;
                        }
                    AssertThat(chosen != NoRouteNode,IsTrue());
                    act(ContractActionKind::SelectNode,chosen);
                    act(ContractActionKind::Ready);
                };
                const auto finish = [&]() {
                    for (auto* enemy : world.ships())
                        if (run.isEnemy(*world.entityId(enemy))) world.god().scheduleRemoval(enemy);
                    world.god().remove();
                    run.update();
                    run.act(pilot,{++sequence,run.status(pilot).mission,ContractActionKind::ClaimReward,
                        0,glm::ivec3(0),NoRouteNode,creditChoice(run.status(pilot))});
                };
                travel(RouteNodeKind::Attack);
                ship->voxel(damagedCell)->applyDamage(9);
                AssertThat(ship->voxel(damagedCell)->hp(),Equals(fullHP-9));
                for (const auto cell : {lostMount,lostEngine,lostShield,lostEnergy})
                    ship->removeVoxel(ship->voxel(cell));
                act(ContractActionKind::RepairHull);
                AssertThat(run.status(pilot).result,Equals(ContractResult::WrongPhase));
                finish();
                AssertThat(ship->voxel(damagedCell)->hp(),Equals(fullHP));
                AssertThat(run.status(pilot).missingHullBlocks,Equals(std::uint32_t(5)));
                travel(RouteNodeKind::Attack);
                AssertThat(ship->voxel(lostMount) == nullptr,IsTrue());
                AssertThat(ship->voxel(damagedCell)->hp(),Equals(fullHP));
                finish();
                travel(RouteNodeKind::Attack);
                finish();
                travel(RouteNodeKind::Base);
                docked = run.status(pilot);
                AssertThat(docked.phase,Equals(ContractPhase::Station));
                AssertThat(docked.repairPrice,Equals(price));
                AssertThat(ship->voxel(damagedCell)->hp(),Equals(fullHP));
                // Even incidental station HP loss is not stored in a departure checkpoint.
                ship->voxel(damagedCell)->applyDamage(7);
                act(ContractActionKind::Ready);
            }
            {
                World::reset(false);
                WorldResetGuard guard;
                auto& world = *World::instance(World::Mode::Server);
                const auto players = ContractRun::createPlayers(world,1);
                const auto pilot = players.front();
                ContractRun run(world,players,save.path);
                auto* ship = world.worldObject(pilot);
                AssertThat(run.status(pilot).repairPrice,Equals(price));
                AssertThat(ship->voxel(damagedCell)->hp(),Equals(fullHP));
                AssertThat(ship->voxel(lostMount) == nullptr,IsTrue());
                const auto inventory = run.status(pilot).inventory;
                const auto revision = ship->voxelRevision();
                run.act(pilot,{1,run.status(pilot).mission,ContractActionKind::RepairHull});
                const auto repaired = run.status(pilot);
                AssertThat(repaired.result,Equals(ContractResult::Accepted));
                AssertThat(repaired.credits,Equals(docked.credits-price));
                AssertThat(repaired.repairPrice,Equals(std::uint32_t(0)));
                AssertThat(repaired.missingHullBlocks,Equals(std::uint32_t(0)));
                AssertThat(repaired.inventory == inventory,IsTrue());
                AssertThat(ship->voxelRevision() > revision,IsTrue());
                AssertThat(ship->voxelMap().size(),Equals(hullCount));
                AssertThat(ship->components().hardpoints().size(),Equals(mountCount));
                AssertThat(ship->components().engineSlots().size(),Equals(engineCount));
                AssertThat(ship->physics().mass(),EqualsWithDelta(originalMass,0.001f));
                for (const auto& entry : ship->voxelMap())
                    AssertThat(entry.second->hp(),Equals(entry.second->maxHP()));
                for (const auto& slot : ship->components().engineSlots())
                    AssertThat(slot->engine() != nullptr,IsTrue());
                for (const auto& slot : ship->components().hardpoints()) {
                    AssertThat(slot->mountable(catalogWeapon(6).key),IsTrue());
                    if (slot->voxel()->cell() == lostMount)
                        AssertThat(slot->weapon()->equipmentKey(),Equals(catalogWeapon(6).key));
                    if (slot->voxel()->cell() == emptyMount)
                        AssertThat(slot->weapon() == nullptr,IsTrue());
                }
                AssertThat(repaired.shieldCapacity,Equals(200.0f));
                AssertThat(repaired.weaponEnergyCapacity,Equals(100.0f));
                ship->removeVoxel(ship->voxel(lostShield));
                ship->removeVoxel(ship->voxel(lostEnergy));
                AssertThat(run.status(pilot).repairPrice,Equals(std::uint32_t(2)));
                run.act(pilot,{2,repaired.mission,ContractActionKind::RepairHull});
                AssertThat(run.status(pilot).shieldCapacity,Equals(200.0f));
                AssertThat(run.status(pilot).weaponEnergyCapacity,Equals(100.0f));
                const auto balance = run.status(pilot).credits;
                run.act(pilot,{3,repaired.mission,ContractActionKind::RepairHull});
                AssertThat(run.status(pilot).result,Equals(ContractResult::HullIntact));
                AssertThat(run.status(pilot).credits,Equals(balance));
                ship->voxel(lostMount)->applyDamage(1);
                AssertThat(run.status(pilot).repairPrice,Equals(std::uint32_t(0)));
                run.act(pilot,{4,repaired.mission,ContractActionKind::RepairHull});
                AssertThat(run.status(pilot).result,Equals(ContractResult::HullIntact));
                AssertThat(run.status(pilot).credits,Equals(balance));
            }
        });

        it("restores solo contracts at the latest base arrival or departure", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            struct CheckpointFile {
                std::filesystem::path path = std::filesystem::temp_directory_path() /
                    ("voxellancer-contract-" + std::to_string(std::random_device{}()) + ".checkpoint");
                ~CheckpointFile() {
                    std::error_code error;
                    std::filesystem::remove(path, error);
                }
            } save;
            const auto setCheckpointStatusVersion = [&](std::uint8_t version) {
                std::fstream file(save.path, std::ios::in | std::ios::out | std::ios::binary);
                std::string header;
                AssertThat(static_cast<bool>(std::getline(file, header)), IsTrue());
                const auto offset = file.tellg();
                file.seekp(offset);
                file.put(static_cast<char>(version));
                file.flush();
                AssertThat(static_cast<bool>(file), IsTrue());
            };
            const auto convertLegacyCheckpoint = [&](std::uint8_t version, unsigned format = 1) {
                std::ifstream in(save.path,std::ios::binary);
                std::string header;
                std::getline(in,header);
                ContractStatusPacket packet{};
                in.read(reinterpret_cast<char*>(packet.data()),packet.size());
                packet[0] = ProtocolVersion;
                ContractStatus state;
                AssertThat(decodeContractStatus(packet.data(),packet.size(),state),Equals(DecodeError::None));
                state.route.resize(17);
                state.route.back() = {RouteNodeKind::Attack,FlagshipLevel,6,1,0};
                for (auto& node : state.route) {
                    node.links &= 0x1ffffu;
                    if (node.row == 5) node.links = 1u << 16;
                }
                AssertThat(encodeContractStatus(state,packet),IsTrue());
                std::mt19937 offers, loot;
                in >> offers >> loot;
                std::size_t count;
                in >> count;
                std::ostringstream hull;
                hull << '\n' << count << '\n';
                std::string line;
                std::getline(in,line);
                for (std::size_t i = 0; i < count; ++i) {
                    std::getline(in,line);
                    hull << line;
                    if (header == "VOXELLANCER SOLO CHECKPOINT 4") hull << " 1";
                    hull << '\n';
                }
                const std::string loadout((std::istreambuf_iterator<char>(in)),
                    std::istreambuf_iterator<char>());
                in.close();
                std::array<std::uint8_t,407> legacy{};
                std::copy_n(packet.begin(),326,legacy.begin());
                std::copy(packet.begin()+ContractRunOffset,packet.begin()+ContractLootOffset,
                    legacy.begin()+326);
                legacy[0] = version;
                std::ofstream out(save.path,std::ios::binary|std::ios::trunc);
                if (format != 1) {
                    packet[0] = 0;
                    out << "VOXELLANCER SOLO CHECKPOINT " << format << '\n';
                    out.write(reinterpret_cast<const char*>(packet.data()),packet.size());
                    out << '\n' << offers << '\n' << loot << hull.str();
                    if (format == 3) out << loadout;
                } else {
                    out << "VOXELLANCER SOLO CHECKPOINT 1\n";
                    out.write(reinterpret_cast<const char*>(legacy.data()),legacy.size());
                    out << '\n' << offers << hull.str();
                }
                out.close();
                AssertThat(static_cast<bool>(out),IsTrue());
            };
            ContractStatus arrival, departure;
            glm::ivec3 damagedCell, lostMount, lostGenerator, emptiedMount, fittedMount;
            float fullHP = 0;
            {
                World::reset(false);
                WorldResetGuard guard;
                auto& world = *World::instance(World::Mode::Server);
                const auto players = ContractRun::createPlayers(world, 1);
                const auto pilot = players.front();
                ContractRun run(world, players, save.path);
                AssertThat(std::filesystem::exists(save.path), IsTrue());
                std::uint64_t sequence = 0;
                const auto act = [&](ContractActionKind action, std::uint8_t node = NoRouteNode,
                        RewardChoice choice = RewardChoice::None) {
                    run.act(pilot,{++sequence,run.status(pilot).mission,action,0,glm::ivec3(0),node,choice});
                };
                act(ContractActionKind::SelectNode, 2);
                act(ContractActionKind::Ready);
                for (auto* object : world.ships())
                    if (run.isEnemy(*world.entityId(object))) world.god().scheduleRemoval(object);
                world.god().remove();
                run.update();
                act(ContractActionKind::ClaimReward, NoRouteNode, creditChoice(run.status(pilot)));
                auto* ship = world.worldObject(pilot);
                lostMount = ship->components().hardpoints().back()->voxel()->cell();
                std::shared_ptr<Hardpoint> occupied, empty;
                for (const auto& mount : ship->components().hardpoints()) {
                    if (mount->voxel()->cell() == lostMount) continue;
                    if (mount->weapon()) occupied = mount;
                    else empty = mount;
                }
                AssertThat(occupied != nullptr && empty != nullptr, IsTrue());
                emptiedMount = occupied->voxel()->cell();
                fittedMount = empty->voxel()->cell();
                const auto weapon = occupied->weapon();
                occupied->setWeapon(nullptr);
                empty->setWeapon(weapon);
                ship->removeVoxel(ship->voxel(lostMount));
                lostGenerator = ship->components().shieldGenerators().front()->cell();
                ship->removeVoxel(ship->voxel(lostGenerator));
                auto* voxel = ship->voxelMap().begin()->second;
                voxel->applyDamage(2);
                damagedCell = voxel->cell();
                fullHP = voxel->maxHP();
                const auto route = run.status(pilot);
                const auto base = std::find_if(route.route.begin(), route.route.end(), [](const auto& node) {
                    return node.row == 2 && node.kind == RouteNodeKind::Base;
                });
                AssertThat(base != route.route.end(), IsTrue());
                act(ContractActionKind::SelectNode, static_cast<std::uint8_t>(base-route.route.begin()));
                act(ContractActionKind::Ready);
                arrival = run.status(pilot);
                AssertThat(arrival.phase, Equals(ContractPhase::Station));
                AssertThat(arrival.missingHullBlocks, Equals(std::uint32_t(2)));
                AssertThat(arrival.shieldCapacity, EqualsWithDelta(160.0f,0.001f));
                act(ContractActionKind::RepairHull); // Not checkpointed until departure.
                AssertThat(voxel->hp(), Equals(voxel->maxHP()));
            }
            convertLegacyCheckpoint(30);
            {
                World::reset(false);
                WorldResetGuard guard;
                auto& world = *World::instance(World::Mode::Server);
                const auto players = ContractRun::createPlayers(world, 1);
                const auto pilot = players.front();
                ContractRun run(world, players, save.path);
                auto* ship = world.worldObject(pilot);
                const auto restored = run.status(pilot);
                AssertThat(restored.currentNode, Equals(arrival.currentNode));
                AssertThat(restored.visitedNodes, Equals(arrival.visitedNodes));
                AssertThat(restored.credits, Equals(arrival.credits));
                AssertThat(restored.offer, Equals(arrival.offer));
                AssertThat(restored.acknowledgedSequence, Equals(std::uint64_t(0)));
                AssertThat(ship->voxel(lostMount) == nullptr, IsTrue());
                AssertThat(ship->voxel(lostGenerator) == nullptr, IsTrue());
                AssertThat(ship->components().shieldGenerators().size(),Equals(std::size_t(4)));
                AssertThat(restored.shieldCapacity,EqualsWithDelta(160.0f,0.001f));
                AssertThat(ship->voxel(damagedCell)->hp(), Equals(fullHP));
                bool sawEmpty = false, sawFitted = false;
                for (const auto& mount : ship->components().hardpoints()) {
                    if (mount->voxel()->cell() == emptiedMount) {
                        sawEmpty = true;
                        AssertThat(mount->weapon() == nullptr, IsTrue());
                    }
                    if (mount->voxel()->cell() == fittedMount) {
                        sawFitted = true;
                        AssertThat(mount->weapon() != nullptr, IsTrue());
                        AssertThat(mount->weapon()->equipmentKey(), Equals(std::string("pulselaser")));
                    }
                }
                AssertThat(sawEmpty && sawFitted, IsTrue());
                run.act(pilot,{1,restored.mission,ContractActionKind::RepairHull});
                departure = run.status(pilot);
                run.act(pilot,{2,departure.mission,ContractActionKind::Ready});
                AssertThat(run.inMission(), IsTrue());
                ship->voxel(damagedCell)->applyDamage(4);
            }
            convertLegacyCheckpoint(31);
            {
                World::reset(false);
                WorldResetGuard guard;
                auto& world = *World::instance(World::Mode::Server);
                const auto players = ContractRun::createPlayers(world, 1);
                ContractRun run(world, players, save.path);
                const auto restored = run.status(players.front());
                const auto* voxel = world.worldObject(players.front())->voxel(damagedCell);
                AssertThat(restored.phase, Equals(ContractPhase::Station));
                AssertThat(restored.ready, IsFalse());
                AssertThat(restored.selectedNode, Equals(departure.selectedNode));
                AssertThat(restored.credits, Equals(departure.credits));
                AssertThat(voxel->hp(), Equals(voxel->maxHP()));
                AssertThat(world.ships().size(), Equals(std::size_t(1)));
                const auto pilot = players.front();
                world.god().scheduleRemoval(world.worldObject(pilot));
                world.god().remove();
                run.update();
                AssertThat(run.status(pilot).phase, Equals(ContractPhase::Defeat));
                run.act(pilot,{1,run.status(pilot).mission,ContractActionKind::NewRun});
                AssertThat(run.status(pilot).run, Equals(restored.run + 1));
            }
            {
                World::reset(false);
                WorldResetGuard guard;
                auto& world = *World::instance(World::Mode::Server);
                const auto players = ContractRun::createPlayers(world, 1);
                ContractRun run(world, players, save.path);
                const auto restored = run.status(players.front());
                AssertThat(restored.run, Equals(departure.run + 1));
                AssertThat(restored.currentNode, Equals(std::uint8_t(0)));
                AssertThat(restored.missingHullBlocks, Equals(std::uint32_t(0)));
            }
            {
                std::ifstream file(save.path, std::ios::binary);
                std::string header;
                std::getline(file, header);
                AssertThat(file.get(), Equals(0));
            }
            for (const unsigned format : {3u,2u}) {
                convertLegacyCheckpoint(0,format);
                World::reset(false);
                WorldResetGuard guard;
                auto& world = *World::instance(World::Mode::Server);
                const auto players = ContractRun::createPlayers(world,1);
                ContractRun run(world,players,save.path);
                AssertThat(run.status(players.front()).run,Equals(departure.run+1));
                for (const auto& entry : world.worldObject(players.front())->voxelMap())
                    AssertThat(entry.second->hp(),Equals(entry.second->maxHP()));
            }
            setCheckpointStatusVersion(32);
            {
                std::ifstream file(save.path, std::ios::binary);
                const std::string before((std::istreambuf_iterator<char>(file)),
                    std::istreambuf_iterator<char>());
                World::reset(false);
                WorldResetGuard guard;
                auto& world = *World::instance(World::Mode::Server);
                const auto players = ContractRun::createPlayers(world, 1);
                AssertThrows(std::runtime_error, ContractRun(world, players, save.path));
                std::ifstream unchanged(save.path, std::ios::binary);
                const std::string after((std::istreambuf_iterator<char>(unchanged)),
                    std::istreambuf_iterator<char>());
                AssertThat(after, Equals(before));
            }
            setCheckpointStatusVersion(0);
            std::filesystem::resize_file(save.path, std::filesystem::file_size(save.path) / 2);
            World::reset(false);
            WorldResetGuard guard;
            auto& world = *World::instance(World::Mode::Server);
            const auto players = ContractRun::createPlayers(world, 1);
            AssertThrows(std::runtime_error, ContractRun(world, players, save.path));
        });

        it("keeps every contract route playable and completes a finite run without replay rewards", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            for (int attempt = 0; attempt < 4; ++attempt) {
                World::reset(false);
                WorldResetGuard resetGuard;
                auto& world = *World::instance(World::Mode::Server);
                const auto players = ContractRun::createPlayers(world,1);
                const auto pilot = players[0];
                ContractRun run(world,players);
                const auto graph = run.status(pilot).route;
                std::uint32_t reachable = 1;
                for (std::size_t i = 0; i < graph.size(); ++i) {
                    std::uint32_t usable = 0;
                    for (std::size_t j = 0; j < graph.size(); ++j)
                        if (graph[i].links & (1u << j))
                            usable |= 1u << j;
                    AssertThat(graph[i].row == FinaleRow || usable != 0,IsTrue());
                    if (reachable & (1u << i)) reachable |= usable;
                }
                AssertThat((reachable & (1u << (graph.size()-1))) != 0,IsTrue());
                std::uint64_t sequence = 0;
                std::uint32_t earned = 0;
                for (int step = 0; step < FinaleRow; ++step) {
                    auto state = run.status(pilot);
                    int selected = -1;
                    for (std::size_t i = 0; i < graph.size(); ++i)
                        if (graph[state.currentNode].links & (1u << i)) {
                            if (selected < 0 ||
                                (step == 1 ? graph[i].kind == RouteNodeKind::Encounter :
                                    graph[i].lane == 1))
                                selected = static_cast<int>(i);
                        }
                    AssertThat(selected >= 0,IsTrue());
                    if (step == 1) AssertThat(graph[selected].kind,Equals(RouteNodeKind::Encounter));
                    run.act(pilot,{++sequence,state.mission,ContractActionKind::SelectNode,0,
                        glm::ivec3(0),static_cast<std::uint8_t>(selected)});
                    run.act(pilot,{++sequence,run.status(pilot).mission,ContractActionKind::Ready});
                    if (run.inMission()) {
                        if (step == FinaleRow-1) {
                            AssertThat(graph[selected].level,Equals(FlagshipLevel));
                            auto* flagship = [&]() -> Ship* {
                                for (auto* ship : world.ships())
                                    if (ship->info().name() == contractLevel(FlagshipLevel).name) return ship;
                                return nullptr;
                            }();
                            AssertThat(flagship != nullptr,IsTrue());
                            AssertThat(run.status(pilot).remaining,Equals(std::uint16_t(4)));
                            auto& components = flagship->components();
                            const auto shield = components.shieldSlots().front();
                            AssertThat(shield->shield() != nullptr,IsTrue());
                            const auto armed = components.hardpoints().size();
                            const auto generators = components.shieldGenerators().size();
                            AssertThat(generators > 0,IsTrue());
                            const auto capacity = shield->shield()->maxHP();
                            flagship->removeVoxel(components.shieldGenerators().front());
                            run.update();
                            AssertThat(components.hardpoints().size(),Equals(armed));
                            AssertThat(shield->shield()->maxHP(),EqualsWithDelta(
                                capacity*(generators-1)/generators,0.001f));
                            AssertThat(run.inMission(),IsTrue());
                        }
                        for (auto* ship : world.ships())
                            if (world.entityId(ship) != pilot) world.god().scheduleRemoval(ship);
                        world.god().remove();
                        run.update();
                    }
                    if (run.status(pilot).phase == ContractPhase::Reward) {
                        const auto reward = run.status(pilot);
                        const auto choice = creditChoice(reward);
                        earned = reward.credits + reward.loot[static_cast<unsigned>(choice)-1].amount;
                        run.act(pilot,{++sequence,run.status(pilot).mission,ContractActionKind::ClaimReward,
                            0,glm::ivec3(0),NoRouteNode,choice});
                    }
                    AssertThat(world.worldObjects().size(),Equals(std::size_t(1)));
                }
                auto state = run.status(pilot);
                AssertThat(state.phase,Equals(ContractPhase::Complete));
                AssertThat(state.selectedNode,Equals(NoRouteNode));
                AssertThat(state.credits,Equals(earned));
                run.update();
                run.act(pilot,{++sequence,state.mission,ContractActionKind::Ready});
                AssertThat(run.status(pilot).result,Equals(ContractResult::WrongPhase));
                AssertThat(run.status(pilot).credits,Equals(earned));
                run.act(pilot,{++sequence,state.mission,ContractActionKind::NewRun});
                const auto restarted = run.status(pilot);
                AssertThat(restarted.phase,Equals(ContractPhase::Station));
                AssertThat(restarted.run,Equals(std::uint32_t(2)));
                AssertThat(restarted.attacksCleared,Equals(std::uint16_t(0)));
                AssertThat(restarted.credits,Equals(std::uint32_t(0)));
                AssertThat(restarted.viewActor != pilot,IsTrue());
                AssertThat(world.worldObject(restarted.viewActor) != nullptr,IsTrue());
            }
        });

        it("pays the contract rescue bonus only for a surviving wingman", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            const auto distress = contractSignal(static_cast<std::uint8_t>(SignalKind::Distress));
            for (const bool saveWingman : {true, false}) {
                World::reset(false);
                WorldResetGuard resetGuard;
                auto& world = *World::instance(World::Mode::Server);
                const auto players = ContractRun::createPlayers(world, saveWingman ? 1 : 2);
                const auto pilot = players.front();
                ContractRun run(world, players);
                const auto route = run.status(pilot).route;
                const auto signal = std::find_if(route.begin(), route.end(), [](const auto& node) {
                    return node.kind == RouteNodeKind::Encounter &&
                        node.level == static_cast<std::uint8_t>(SignalKind::Distress);
                });
                AssertThat(signal != route.end(), IsTrue());
                const auto destination = static_cast<std::uint8_t>(signal - route.begin());
                std::uint32_t leadsToRescue = 1u << destination;
                for (std::size_t i = destination; i-- > 0;)
                    if (route[i].links & leadsToRescue) leadsToRescue |= 1u << i;
                std::uint64_t sequence = 0;
                const auto removeHostiles = [&] {
                    for (auto* ship : world.ships())
                        if (run.isEnemy(world.entityId(ship).value())) world.god().scheduleRemoval(ship);
                    world.god().remove();
                    run.update();
                };
                const auto claim = [&]() {
                    for (const auto player : players)
                        run.act(player, {++sequence, run.status(player).mission, ContractActionKind::ClaimReward,
                            0, glm::ivec3(0), NoRouteNode, creditChoice(run.status(player))});
                };
                for (int step = 0; step < signal->row; ++step) {
                    const auto state = run.status(pilot);
                    const auto choices = route[state.currentNode].links & leadsToRescue;
                    AssertThat(choices != 0, IsTrue());
                    std::uint8_t next = 0;
                    while (!(choices & (1u << next))) ++next;
                    run.act(pilot, {++sequence, state.mission, ContractActionKind::SelectNode,
                        0, glm::ivec3(0), next});
                    for (const auto player : players)
                        run.act(player, {++sequence, run.status(player).mission, ContractActionKind::Ready});
                    if (next == destination) break;
                    if (run.inMission()) removeHostiles();
                    if (run.status(pilot).phase == ContractPhase::Reward) claim();
                }
                AssertThat(run.inMission(), IsTrue());
                Ship* wingman = nullptr;
                for (auto* ship : world.ships())
                    if (ship->info().definitionKey() == DistressWingmanDefinition) wingman = ship;
                AssertThat(wingman != nullptr, IsTrue());
                const auto allyId = world.entityId(wingman).value();
                AssertThat(run.isEnemy(allyId), IsFalse());
                const auto task = std::dynamic_pointer_cast<FightTask>(wingman->character()->task());
                AssertThat(task != nullptr, IsTrue());
                AssertThat(task->targets().size(), Equals(std::size_t(run.status(pilot).remaining)));
                for (const auto& target : task->targets())
                    AssertThat(run.isEnemy(world.entityId(target.get()).value()), IsTrue());
                for (auto* ship : world.ships()) {
                    if (!run.isEnemy(world.entityId(ship).value())) continue;
                    const auto raider = std::dynamic_pointer_cast<FightTask>(ship->character()->task());
                    AssertThat(raider != nullptr, IsTrue());
                    AssertThat(std::any_of(raider->targets().begin(), raider->targets().end(),
                        [wingman](const auto& target) { return target.get() == wingman; }), IsTrue());
                }
                const auto missionReward = distress.reward + 25*(signal->row-1);
                AssertThat(run.status(pilot).remaining >= players.size(),IsTrue());
                AssertThat(run.status(pilot).reward, Equals(missionReward + distress.rescueBonus));
                if (!saveWingman) {
                    world.god().scheduleRemoval(wingman);
                    world.god().remove();
                    run.update();
                    AssertThat(run.inMission(), IsTrue());
                    AssertThat(run.status(pilot).reward, Equals(missionReward));
                }
                removeHostiles();
                const auto reward = missionReward + (saveWingman ? distress.rescueBonus : 0);
                AssertThat(run.status(pilot).phase, Equals(ContractPhase::Reward));
                AssertThat(run.status(pilot).reward, Equals(reward));
                AssertThat(world.worldObject(allyId) == nullptr, IsTrue());
                std::vector<std::uint32_t> expectedCredits;
                for (const auto player : players) {
                    const auto state = run.status(player);
                    expectedCredits.push_back(state.credits +
                        state.loot[static_cast<unsigned>(creditChoice(state))-1].amount);
                }
                claim();
                for (std::size_t i = 0; i < players.size(); ++i)
                    AssertThat(run.status(players[i]).credits, Equals(expectedCredits[i]));
            }
        });

        it("plays the contract station reward and upgrade loop for a solo pilot", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);
            const auto players = ContractRun::createPlayers(*world, 1);
            ContractRun run(*world, players);
            const auto pilot = players.front();
            std::uint64_t sequence = 0;
            const auto act = [&](ContractActionKind kind, std::uint8_t weapon = 0,
                    glm::ivec3 cell = glm::ivec3(0), std::uint8_t node = NoRouteNode) {
                run.act(pilot,{++sequence,run.status(pilot).mission,kind,weapon,cell,node});
            };
            std::uint32_t earned = 0;
            const auto finish = [&]() {
                const auto before = run.status(pilot).credits;
                for (Ship* enemy : world->ships())
                    if (world->entityId(enemy) != pilot) world->god().scheduleRemoval(enemy);
                world->god().remove();
                run.update();
                const auto reward = run.status(pilot);
                const auto choice = creditChoice(reward);
                earned += reward.credits-before+reward.loot[static_cast<unsigned>(choice)-1].amount;
                run.act(pilot,{++sequence,run.status(pilot).mission,ContractActionKind::ClaimReward,
                    0,glm::ivec3(0),NoRouteNode,choice});
            };
            const auto initialOffer = run.status(pilot).offer;
            act(ContractActionKind::BuyGun);
            AssertThat(run.status(pilot).result, Equals(ContractResult::InsufficientCredits));
            AssertThat(run.status(pilot).offer,Equals(initialOffer));
            act(ContractActionKind::SelectNode,0,glm::ivec3(0),2);
            act(ContractActionKind::Ready);
            AssertThat(run.inMission(), IsTrue());
            act(ContractActionKind::BuyShield);
            AssertThat(run.status(pilot).result, Equals(ContractResult::WrongPhase));
            finish();
            run.update();
            AssertThat(run.inMission(), IsFalse());
            AssertThat(run.status(pilot).credits, Equals(earned));
            AssertThat(run.status(pilot).phase, Equals(ContractPhase::Route));
            act(ContractActionKind::BuyGun);
            AssertThat(run.status(pilot).result,Equals(ContractResult::WrongPhase));
            const auto travel = [&](RouteNodeKind kind) {
                const auto state = run.status(pilot);
                int chosen = -1;
                for (std::size_t i = 0; i < state.route.size(); ++i)
                    if ((state.route[state.currentNode].links & (1u << i)) &&
                            state.route[i].kind == kind) {
                        chosen = static_cast<int>(i);
                        if (state.route[i].lane == 1) break;
                    }
                AssertThat(chosen >= 0,IsTrue());
                act(ContractActionKind::SelectNode,0,glm::ivec3(0),static_cast<std::uint8_t>(chosen));
                act(ContractActionKind::Ready);
            };
            travel(RouteNodeKind::Attack); finish();
            travel(RouteNodeKind::Attack); finish();
            auto& reactor = world->worldObject(pilot)->components();
            AssertThat(reactor.consumeWeaponEnergy(80),IsTrue());
            reactor.shieldSlots().front()->shield()->compensate(100);
            travel(RouteNodeKind::Base);
            AssertThat(run.status(pilot).phase,Equals(ContractPhase::Station));
            AssertThat(run.status(pilot).weaponEnergy,Equals(100.0f));
            AssertThat(run.status(pilot).shieldHP,Equals(200.0f));
            const auto offer = run.status(pilot).offer;
            const auto price = run.status(pilot).gunPrice;
            act(ContractActionKind::BuyGun);
            AssertThat(run.status(pilot).credits, Equals(earned-price));
            AssertThat(run.status(pilot).gun, IsTrue());
            AssertThat(run.status(pilot).inventory[offer-1],Equals(std::uint16_t(1)));
            auto* ship = static_cast<Ship*>(world->worldObject(pilot));
            unsigned fitted = 0;
            for (const auto& slot : ship->components().hardpoints())
                if (slot->weapon()) {
                    ++fitted;
                    AssertThat(slot->weapon()->equipmentKey(),Equals(std::string("pulselaser")));
                }
            AssertThat(fitted,Equals(2u));
            auto slot = ship->components().hardpoints().front();
            const std::uint8_t previous = offer == 1 ? 2 : 1;
            slot->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder(catalogWeapon(previous).key).build()));
            act(ContractActionKind::EquipGun,offer,slot->voxel()->cell());
            AssertThat(run.status(pilot).result,Equals(ContractResult::Accepted));
            AssertThat(slot->weapon()->equipmentKey(),Equals(catalogWeapon(offer).key));
            AssertThat(run.status(pilot).inventory[offer-1],Equals(std::uint16_t(0)));
            AssertThat(run.status(pilot).inventory[previous-1],Equals(std::uint16_t(1)));
            act(ContractActionKind::EquipGun,previous,glm::ivec3(255));
            AssertThat(run.status(pilot).result,Equals(ContractResult::InvalidSlot));
            AssertThat(run.status(pilot).inventory[previous-1],Equals(std::uint16_t(1)));
            run.act(pilot,{sequence,run.status(pilot).mission,ContractActionKind::BuyGun});
            AssertThat(run.status(pilot).result, Equals(ContractResult::StaleRequest));
            act(ContractActionKind::BuyGun);
            AssertThat(run.status(pilot).result, Equals(ContractResult::AlreadyOwned));
            act(ContractActionKind::BuyShield);
            AssertThat(run.status(pilot).shield, IsTrue());
            AssertThat(run.status(pilot).credits, Equals(earned-price-100));
            AssertThat(ship->components().shieldSlots().front()->shield()->maxHP(),
                Equals(300.0f));
            run.act(pilot,{++sequence,run.status(pilot).mission+1,
                ContractActionKind::SellGun,previous});
            AssertThat(run.status(pilot).result, Equals(ContractResult::StaleRequest));
            AssertThat(run.status(pilot).inventory[previous-1], Equals(std::uint16_t(1)));
            act(ContractActionKind::SellGun, previous);
            const auto sale = catalogWeapon(previous).price / 2;
            AssertThat(run.status(pilot).result, Equals(ContractResult::Accepted));
            AssertThat(run.status(pilot).inventory[previous-1], Equals(std::uint16_t(0)));
            AssertThat(run.status(pilot).credits, Equals(earned-price-100+sale));
            act(ContractActionKind::SellGun, previous);
            AssertThat(run.status(pilot).result, Equals(ContractResult::Unavailable));
            act(ContractActionKind::SellGun, 0);
            AssertThat(run.status(pilot).result, Equals(ContractResult::Incompatible));
            act(ContractActionKind::Ready);
            act(ContractActionKind::EquipGun,previous,slot->voxel()->cell());
            AssertThat(run.status(pilot).result,Equals(ContractResult::WrongPhase));
            act(ContractActionKind::SellGun, previous);
            AssertThat(run.status(pilot).result,Equals(ContractResult::WrongPhase));
            finish();
            AssertThat(run.status(pilot).gun,IsTrue());
            AssertThat(run.status(pilot).inventory[previous-1],Equals(std::uint16_t(0)));
            AssertThat(run.status(pilot).credits, Equals(earned-price-100+sale));
        });

        it("synchronizes two contract pilots and keeps purchases personal", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);
            SimulationSession session(*world);
            const auto players = ContractRun::createPlayers(*world, 2);
            TcpServer server(*world, session, 0, ContractInterestRadius, std::nullopt, 2);
            server.enableCampaign(std::make_unique<ContractsCampaign>(*world, players));
            TcpClient first;
            TcpClient second;
            AssertThat(first.connectLocal(server.port()), IsTrue());
            AssertThat(second.connectLocal(server.port()), IsTrue());
            const auto deadline = std::chrono::steady_clock::now() +
                std::chrono::seconds(2);
            while (server.clientCount() < players.size() &&
                std::chrono::steady_clock::now() < deadline) {
                server.poll();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(server.clientCount(), Equals(players.size()));
            server.startWorldForPlayers(players);
            const auto exchange = [&]() {
                for (int i = 0; i < 12; ++i) {
                    session.advance(SimulationTickRunner::TickDurationSeconds);
                    server.poll();
                    AssertThat(first.poll(), IsTrue());
                    AssertThat(second.poll(), IsTrue());
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            };
            exchange();
            AssertThat(first.contractStatus().has_value(), IsTrue());
            AssertThat(second.contractStatus().has_value(), IsTrue());
            AssertThat(first.contractStatus()->invulnerable, IsTrue());
            AssertThat(second.contractStatus()->invulnerable, IsTrue());
            AssertThat(first.sendContractAction(ContractActionKind::DisableInvulnerability), IsTrue());
            exchange();
            AssertThat(first.contractStatus()->invulnerable, IsFalse());
            AssertThat(second.contractStatus()->invulnerable, IsTrue());
            InputCommand stationInput;
            stationInput.sequence = 1;
            stationInput.tick = first.snapshotTick() + 2;
            stationInput.moveZ = -32768;
            stationInput.buttons = FirePrimary;
            AssertThat(first.sendInput(stationInput), IsTrue());
            const auto stationPosition = world->worldObject(players[0])->position();
            exchange();
            AssertThat(world->worldObject(players[0])->position() == stationPosition, IsTrue());
            AssertThat(world->worldObjects().size(), Equals(std::size_t(2)));
            AssertThat(first.sendContractAction(ContractActionKind::Ready), IsTrue());
            exchange();
            AssertThat(first.contractStatus()->phase, Equals(ContractPhase::Station));
            AssertThat(second.contractStatus()->readyPlayers, Equals(std::uint8_t(1)));
            AssertThat(second.sendContractAction(ContractActionKind::SelectNode,0,glm::ivec3(0),2),IsTrue());
            exchange();
            AssertThat(first.contractStatus()->selectedNode,Equals(std::uint8_t(2)));
            AssertThat(first.contractStatus()->readyPlayers,Equals(std::uint8_t(0)));
            AssertThat(first.sendContractAction(ContractActionKind::Ready), IsTrue());
            AssertThat(second.sendContractAction(ContractActionKind::Ready), IsTrue());
            exchange();
            AssertThat(first.contractStatus()->phase, Equals(ContractPhase::Mission));
            AssertThat(first.contractStatus()->remaining, Equals(std::uint16_t(4)));
            for (const auto* client : {&first, &second}) {
                const auto& contacts = client->replicaState();
                AssertThat(std::count_if(contacts.begin(), contacts.end(),
                    [](const auto& contact) { return contact.hostile; }), Equals(4));
                for (const auto& contact : contacts) {
                    if (std::find(players.begin(), players.end(), contact.id) != players.end()) {
                        AssertThat(contact.hostile, IsFalse());
                    }
                }
            }
            AssertThat(first.sendContractAction(ContractActionKind::EnableInvulnerability), IsTrue());
            exchange();
            AssertThat(first.contractStatus()->invulnerable, IsTrue());
            for (Ship* ship : world->ships()) {
                if (std::find(players.begin(), players.end(), *world->entityId(ship)) == players.end()) {
                    world->god().scheduleRemoval(ship);
                }
            }
            world->god().remove();
            exchange();
            const auto claimCredits = [&]() {
                for (auto* client : {&first,&second})
                    AssertThat(client->sendContractAction(ContractActionKind::ClaimReward,0,
                        glm::ivec3(0),NoRouteNode,creditChoice(*client->contractStatus())),IsTrue());
                exchange();
            };
            claimCredits();
            std::uint32_t earned = first.contractStatus()->credits;
            std::uint32_t secondEarned = second.contractStatus()->credits;
            AssertThat(earned >= 210 && secondEarned >= 210,IsTrue());
            AssertThat(first.contractStatus()->phase,Equals(ContractPhase::Route));
            AssertThat(std::none_of(first.replicaState().begin(), first.replicaState().end(),
                [](const auto& contact) { return contact.hostile; }), IsTrue());
            const auto travel = [&](RouteNodeKind kind) {
                const auto state = *first.contractStatus();
                int chosen = -1;
                for (std::size_t i = 0; i < state.route.size(); ++i)
                    if ((state.route[state.currentNode].links & (1u << i)) &&
                            state.route[i].kind == kind) {
                        chosen = static_cast<int>(i);
                        if (state.route[i].lane == 1) break;
                    }
                AssertThat(chosen >= 0,IsTrue());
                AssertThat(first.sendContractAction(ContractActionKind::SelectNode,0,glm::ivec3(0),
                    static_cast<std::uint8_t>(chosen)),IsTrue());
                exchange();
                AssertThat(second.contractStatus()->selectedNode,Equals(static_cast<std::uint8_t>(chosen)));
                AssertThat(first.sendContractAction(ContractActionKind::Ready),IsTrue());
                AssertThat(second.sendContractAction(ContractActionKind::Ready),IsTrue());
                exchange();
            };
            const auto finish = [&]() {
                for (Ship* ship : world->ships())
                    if (std::find(players.begin(),players.end(),*world->entityId(ship)) == players.end())
                        world->god().scheduleRemoval(ship);
                world->god().remove();
                exchange();
                claimCredits();
                earned = first.contractStatus()->credits;
                secondEarned = second.contractStatus()->credits;
            };
            travel(RouteNodeKind::Attack); finish();
            travel(RouteNodeKind::Attack); finish();
            travel(RouteNodeKind::Base);
            AssertThat(first.contractStatus()->phase,Equals(ContractPhase::Station));
            const auto offer = first.contractStatus()->offer;
            const auto price = first.contractStatus()->gunPrice;
            AssertThat(first.sendContractAction(ContractActionKind::BuyGun), IsTrue());
            exchange();
            AssertThat(first.contractStatus()->gun, IsTrue());
            AssertThat(first.contractStatus()->credits, Equals(earned-price));
            AssertThat(first.contractStatus()->inventory[offer-1],Equals(std::uint16_t(1)));
            AssertThat(second.contractStatus()->gun, IsFalse());
            AssertThat(second.contractStatus()->credits, Equals(secondEarned));
            auto slot = world->worldObject(*first.actor())->components().hardpoints().front();
            const std::uint8_t previous = offer == 1 ? 2 : 1;
            slot->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder(catalogWeapon(previous).key).build()));
            exchange();
            AssertThat(first.sendContractAction(ContractActionKind::EquipGun,offer,
                slot->voxel()->cell()),IsTrue());
            exchange();
            AssertThat(first.contractStatus()->result,Equals(ContractResult::Accepted));
            AssertThat(first.contractStatus()->inventory[offer-1],Equals(std::uint16_t(0)));
            AssertThat(first.contractStatus()->inventory[previous-1],Equals(std::uint16_t(1)));
            const auto& mounts = world->worldObject(*first.actor())->components().hardpoints();
            const auto empty = std::find_if(mounts.begin(),mounts.end(),
                [](const auto& mount) { return !mount->weapon(); });
            AssertThat(empty != mounts.end(),IsTrue());
            AssertThat(first.sendContractAction(ContractActionKind::Ready), IsTrue());
            exchange();
            AssertThat(first.contractStatus()->ready, IsTrue());
            AssertThat(first.sendContractAction(ContractActionKind::EquipGun,previous,
                (*empty)->voxel()->cell()),IsTrue());
            exchange();
            AssertThat(first.contractStatus()->result,Equals(ContractResult::Accepted));
            AssertThat(first.contractStatus()->ready, IsFalse());
            AssertThat((*empty)->weapon()->equipmentKey(),Equals(catalogWeapon(previous).key));
            AssertThat(first.contractStatus()->inventory[previous-1],Equals(std::uint16_t(0)));
            const auto otherInventory = second.contractStatus()->inventory;
            AssertThat(std::all_of(otherInventory.begin(),otherInventory.end(),
                [](auto count) { return count == 0; }),IsTrue());
            AssertThat(first.sendContractAction(ContractActionKind::BuyShield,0,glm::ivec3(0),
                NoRouteNode,RewardChoice::None,3),IsTrue());
            exchange();
            AssertThat(first.contractStatus()->shieldBuild,Equals(std::uint8_t(3)));
            AssertThat(first.contractStatus()->shieldCapacity,Equals(150.0f));
            AssertThat(second.contractStatus()->shieldBuild,Equals(std::uint8_t(0)));
            AssertThat(second.contractStatus()->shieldCapacity,Equals(200.0f));
            for (std::uint8_t build : {1,2}) {
                AssertThat(second.sendContractAction(ContractActionKind::BuyShield,0,glm::ivec3(0),
                    NoRouteNode,RewardChoice::None,build),IsTrue());
                exchange();
                AssertThat(second.contractStatus()->result,Equals(ContractResult::Accepted));
            }
            AssertThat(second.contractStatus()->shieldBuild,Equals(std::uint8_t(2)));
            AssertThat(second.contractStatus()->shieldCapacity,Equals(450.0f));
            AssertThat(second.contractStatus()->credits,Equals(secondEarned-250));
            AssertThat(first.contractStatus()->shieldCapacity,Equals(150.0f));
            AssertThat(second.sendContractAction(ContractActionKind::BuyShield,0,glm::ivec3(0),
                NoRouteNode,RewardChoice::None,2),IsTrue());
            exchange();
            AssertThat(second.contractStatus()->result,Equals(ContractResult::AlreadyOwned));
            AssertThat(second.contractStatus()->credits,Equals(secondEarned-250));
            AssertThat(second.contractStatus()->credits, Equals(secondEarned-250));
            AssertThat(first.sendContractAction(ContractActionKind::Ready), IsTrue());
            AssertThat(second.sendContractAction(ContractActionKind::Ready), IsTrue());
            exchange();
            AssertThat(first.contractStatus()->phase, Equals(ContractPhase::Mission));
            const auto& contents = first.entityContents();
            const auto own = std::find_if(contents.begin(), contents.end(),
                [&first](const auto& content) { return content.id == *first.actor(); });
            AssertThat(own != contents.end(), IsTrue());
            AssertThat(std::any_of(own->equipment.begin(), own->equipment.end(),
                [offer](const auto& item) { return item.equipmentKey == catalogWeapon(offer).key; }), IsTrue());
            InputCommand firing{2,session.tickIndex()+2};
            firing.buttons = FirePrimary;
            AssertThat(first.sendInput(firing),IsTrue());
            exchange();
            AssertThat(first.contractStatus()->weaponEnergy < 100.0f,IsTrue());
            AssertThat(first.contractStatus()->weaponEnergy >= 0.0f,IsTrue());
            AssertThat(second.contractStatus()->weaponEnergy,Equals(100.0f));
            for (const auto actor : players) world->god().scheduleRemoval(world->worldObject(actor));
            world->god().remove();
            exchange();
            AssertThat(first.contractStatus()->phase,Equals(ContractPhase::Defeat));
            AssertThat(first.sendContractAction(ContractActionKind::NewRun),IsTrue());
            AssertThat(second.sendContractAction(ContractActionKind::NewRun),IsTrue());
            exchange();
            for (const auto* client : {&first,&second}) {
                AssertThat(client->contractStatus()->phase,Equals(ContractPhase::Station));
                AssertThat(client->contractStatus()->shieldBuild,Equals(std::uint8_t(0)));
                AssertThat(client->contractStatus()->shieldCapacity,Equals(200.0f));
                AssertThat(client->contractStatus()->weaponEnergy,Equals(100.0f));
            }
        });

        it("makes random contract rewards personal and once-only and applies paid run upgrades", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            const auto players = ContractRun::createPlayers(world,2);
            ContractRun run(world,players);
            std::uint64_t sequences[]{0,0};
            const auto act = [&](int player, ContractActionKind kind, RewardChoice choice = RewardChoice::None) {
                run.act(players[player],{++sequences[player],run.status(players[player]).mission,
                    kind,0,glm::ivec3(0),NoRouteNode,choice});
            };
            const auto shield = world.worldObject(players[0])->components().shieldSlots().front()->shield();
            const float initialCapacity = shield->maxHP();
            shield->setHP(initialCapacity*0.25f);
            for (int step = 0; step < 1; ++step) {
                const auto route = run.status(players[0]);
                std::uint8_t attack = NoRouteNode;
                for (std::size_t i = 0; i < route.route.size(); ++i)
                    if ((route.route[route.currentNode].links & (1u << i)) &&
                        route.route[i].kind == RouteNodeKind::Attack &&
                        (attack == NoRouteNode || route.route[i].lane == 1))
                        attack = static_cast<std::uint8_t>(i);
                AssertThat(attack != NoRouteNode,IsTrue());
                run.act(players[0],{++sequences[0],route.mission,ContractActionKind::SelectNode,
                    0,glm::ivec3(0),attack});
                act(0,ContractActionKind::Ready);
                act(1,ContractActionKind::Ready);
                for (auto* object : world.ships())
                    if (run.isEnemy(*world.entityId(object))) world.god().scheduleRemoval(object);
                world.god().remove();
                run.update();
                const auto reward = run.status(players[0]);
                AssertThat(reward.phase,Equals(ContractPhase::Reward));
                AssertThat(reward.credits,Equals(std::uint32_t(60)));
                act(0,ContractActionKind::Ready);
                AssertThat(run.status(players[0]).result,Equals(ContractResult::WrongPhase));
                act(0,ContractActionKind::ClaimReward,creditChoice(reward));
                const auto upgraded = run.status(players[0]);
                AssertThat(upgraded.pendingRewards,Equals(std::uint8_t(1)));
                AssertThat(upgraded.rewardClaimed,IsTrue());
                AssertThat(upgraded.phase,Equals(ContractPhase::Reward));
                const auto upgradeCount = upgraded.damageUpgrades+upgraded.shieldUpgrades+upgraded.energyUpgrades;
                act(0,ContractActionKind::ClaimReward,RewardChoice::First);
                AssertThat(run.status(players[0]).result,Equals(ContractResult::RewardAlreadyClaimed));
                AssertThat(run.status(players[0]).credits,Equals(upgraded.credits));
                AssertThat(run.status(players[0]).damageUpgrades+run.status(players[0]).shieldUpgrades+
                    run.status(players[0]).energyUpgrades,
                    Equals(upgradeCount));
                const auto other = run.status(players[1]);
                const auto offer = std::find_if(other.loot.begin(),other.loot.end(),[](const auto& item) {
                    return item.kind == LootKind::Payload || item.kind == LootKind::Energy ||
                        item.kind == LootKind::EnergyGenerator ||
                        ((item.kind == LootKind::Shield || item.kind == LootKind::ShieldGenerator) && item.item == 0);
                });
                AssertThat(offer != other.loot.end(),IsTrue());
                act(1,ContractActionKind::ClaimReward,
                    static_cast<RewardChoice>(offer-other.loot.begin()+1));
                const auto otherUpgrade = run.status(players[1]);
                AssertThat(otherUpgrade.damageUpgrades+otherUpgrade.shieldUpgrades+otherUpgrade.energyUpgrades,
                    Equals(offer->kind == LootKind::EnergyGenerator ||
                        offer->kind == LootKind::ShieldGenerator ? 2 : 1));
                AssertThat(run.status(players[0]).damageUpgrades,Equals(std::uint8_t(0)));
                AssertThat(run.status(players[0]).phase,Equals(ContractPhase::Route));
            }
            auto state = run.status(players[0]);
            const auto base = std::find_if(state.route.begin(),state.route.end(),[&](const auto& node) {
                return node.kind == RouteNodeKind::Base &&
                    (state.route[state.currentNode].links & (1u << (&node-state.route.data())));
            });
            AssertThat(base != state.route.end(),IsTrue());
            run.act(players[0],{++sequences[0],state.mission,ContractActionKind::SelectNode,
                0,glm::ivec3(0),static_cast<std::uint8_t>(base-state.route.begin())});
            act(0,ContractActionKind::Ready);
            act(1,ContractActionKind::Ready);
            shield->setHP(initialCapacity*0.25f);
            act(0,ContractActionKind::UpgradePayload);
            AssertThat(run.status(players[0]).result,Equals(ContractResult::Accepted));
            act(0,ContractActionKind::UpgradeShield);
            AssertThat(run.status(players[0]).result,Equals(ContractResult::Accepted));
            state = run.status(players[0]);
            AssertThat(state.damageUpgrades,Equals(std::uint8_t(1)));
            AssertThat(state.shieldUpgrades,Equals(std::uint8_t(1)));
            AssertThat(state.weaponEnergyRegeneration,EqualsWithDelta(40.0f,0.001f));
            AssertThat(std::abs(shield->maxHP() - initialCapacity*1.2f) < 0.01f,IsTrue());
            AssertThat(std::abs(shield->hp()/shield->maxHP()-0.25f) < 0.0001f,IsTrue());
            auto* ship = world.worldObject(players[0]);
            const auto& mounts = ship->components().hardpoints();
            const auto fitted = std::find_if(mounts.begin(),mounts.end(),
                [](const auto& mount) { return mount->weapon() != nullptr; });
            AssertThat(fitted != mounts.end(),IsTrue());
            auto slot = *fitted;
            auto* target = blockTarget(world,1,true);
            target->updateTransformAndGeode(target->position()+slot->voxel()->position()+
                glm::vec3(0,0,-80)-target->voxel(glm::ivec3(10,10,20))->position(),glm::quat(1,0,0,0));
            auto* gun = static_cast<Gun*>(slot->weapon().get());
            auto& components = ship->components();
            AssertThat(components.effectiveGunEnergyCost(gun->energyCost()),Equals(gun->energyCost()));
            shield->refill();
            AssertThat(components.effectiveGunEnergyCost(gun->energyCost()),
                EqualsWithDelta(gun->energyCost()*0.9f,0.001f));
            const float energyBeforeShot = components.weaponEnergy();
            gun->fireAtPoint(slot->voxel()->position()+glm::vec3(0,0,-100),false);
            AssertThat(components.weaponEnergy(),
                EqualsWithDelta(energyBeforeShot-gun->energyCost()*0.9f,0.001f));
            world.god().spawn();
            int projectiles = 0;
            for (auto* object : world.worldObjects()) {
                if (object->objectType() != WorldObjectType::Bullet) continue;
                ++projectiles;
                AssertThat(std::abs(static_cast<Bullet*>(object)->impactBudget-1.15f) < 0.0001f,IsTrue());
            }
            AssertThat(projectiles > 0,IsTrue());
            Mover(world).moveProfiledProjectiles(0.3f);
            world.god().remove();
            AssertThat(std::abs(target->voxel(glm::ivec3(10,10,20))->hp()-121.25f) < 0.001f,IsTrue());
            for (auto player : players) world.god().scheduleRemoval(world.worldObject(player));
            world.god().remove();
            run.update();
            state = run.status(players[0]);
            AssertThat(state.phase,Equals(ContractPhase::Defeat));
            act(0,ContractActionKind::DisableInvulnerability);
            act(0,ContractActionKind::NewRun);
            AssertThat(run.status(players[0]).phase,Equals(ContractPhase::Defeat));
            act(1,ContractActionKind::NewRun);
            const auto fresh = run.status(players[0]);
            AssertThat(fresh.phase,Equals(ContractPhase::Station));
            AssertThat(fresh.alive,IsTrue());
            AssertThat(fresh.invulnerable,IsFalse());
            AssertThat(fresh.damageUpgrades+fresh.shieldUpgrades,Equals(0));
            AssertThat(run.status(players[1]).weaponsFound,Equals(std::uint16_t(0)));
            const auto inventory = run.status(players[1]).inventory;
            AssertThat(std::all_of(inventory.begin(),inventory.end(),[](auto n) { return n == 0; }),IsTrue());
            AssertThat(world.worldObject(fresh.viewActor)->info().weaponDamageMultiplier(),Equals(1.0f));
            AssertThat(world.worldObject(fresh.viewActor)->components().shieldSlots().front()->shield()->maxHP(),
                Equals(initialCapacity));
            run.act(players[0],{++sequences[0],state.mission,ContractActionKind::NewRun});
            AssertThat(run.status(players[0]).result,Equals(ContractResult::StaleRequest));
            AssertThat(run.status(players[0]).run,Equals(std::uint32_t(2)));
        });

        it("keeps dead contract pilots connected through bases and restarts a wiped party on the same sockets", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            SimulationSession session(world);
            const auto players = ContractRun::createPlayers(world,2);
            TcpServer server(world,session,0,650.0f,std::nullopt,2);
            server.enableCampaign(std::make_unique<ContractsCampaign>(world, players));
            TcpClient first, second;
            AssertThat(first.connectLocal(server.port()),IsTrue());
            AssertThat(second.connectLocal(server.port()),IsTrue());
            const auto deadline = std::chrono::steady_clock::now()+std::chrono::seconds(2);
            while (server.clientCount() < 2 && std::chrono::steady_clock::now() < deadline) {
                server.poll();
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            AssertThat(server.clientCount(),Equals(std::size_t(2)));
            server.startWorldForPlayers(players);
            const auto exchange = [&]() {
                for (int i = 0; i < 12; ++i) {
                    session.advance(SimulationTickRunner::TickDurationSeconds);
                    server.poll();
                    AssertThat(first.poll(),IsTrue());
                    AssertThat(second.poll(),IsTrue());
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            };
            exchange();
            AssertThat(first.sendContractAction(ContractActionKind::SelectNode,0,glm::ivec3(0),2),IsTrue());
            exchange();
            for (auto* client : {&first,&second})
                AssertThat(client->sendContractAction(ContractActionKind::Ready),IsTrue());
            exchange();
            world.god().scheduleRemoval(world.worldObject(players[0]));
            world.god().remove();
            exchange();
            AssertThat(first.contractStatus()->phase,Equals(ContractPhase::Mission));
            AssertThat(first.contractStatus()->alive,IsFalse());
            AssertThat(first.contractStatus()->viewActor,Equals(players[1]));
            AssertThat(server.clientCount(),Equals(std::size_t(2)));
            InputCommand spectatorInput{1,first.snapshotTick()+2};
            spectatorInput.moveX = 32767;
            AssertThat(first.sendInput(spectatorInput),IsTrue());
            exchange();
            const auto rejected = first.drainAcknowledgements();
            AssertThat(std::any_of(rejected.begin(),rejected.end(),[](const auto& ack) {
                return ack.sequence == 1 && ack.result == InputCommandResult::Invalid;
            }),IsTrue());
            for (auto* ship : world.ships())
                if (world.entityId(ship) != players[1]) world.god().scheduleRemoval(ship);
            world.god().remove();
            exchange();
            AssertThat(first.contractStatus()->phase,Equals(ContractPhase::Reward));
            AssertThat(first.contractStatus()->pendingRewards,Equals(std::uint8_t(1)));
            AssertThat(first.sendContractAction(ContractActionKind::ClaimReward,0,glm::ivec3(0),
                NoRouteNode,RewardChoice::First),IsTrue());
            exchange();
            AssertThat(first.contractStatus()->result,Equals(ContractResult::Unavailable));
            AssertThat(second.sendContractAction(ContractActionKind::ClaimReward,0,glm::ivec3(0),
                NoRouteNode,creditChoice(*second.contractStatus())),IsTrue());
            exchange();
            auto state = *second.contractStatus();
            std::uint8_t base = NoRouteNode;
            for (std::size_t i = 0; i < state.route.size(); ++i)
                if ((state.route[state.currentNode].links & (1u << i)) &&
                    state.route[i].kind == RouteNodeKind::Base) base = static_cast<std::uint8_t>(i);
            AssertThat(base != NoRouteNode,IsTrue());
            AssertThat(second.sendContractAction(ContractActionKind::SelectNode,0,glm::ivec3(0),base),IsTrue());
            exchange();
            AssertThat(second.sendContractAction(ContractActionKind::Ready),IsTrue());
            exchange();
            AssertThat(first.contractStatus()->phase,Equals(ContractPhase::Station));
            AssertThat(first.contractStatus()->alive,IsFalse());
            AssertThat(world.worldObject(players[0]) == nullptr,IsTrue());
            AssertThat(first.contractStatus()->credits,Equals(std::uint32_t(0)));
            AssertThat(second.sendContractAction(ContractActionKind::Ready),IsTrue());
            exchange();
            AssertThat(second.contractStatus()->phase,Equals(ContractPhase::Mission));
            world.god().scheduleRemoval(world.worldObject(players[1]));
            world.god().remove();
            exchange();
            AssertThat(first.contractStatus()->phase,Equals(ContractPhase::Defeat));
            AssertThat(first.contractStatus()->viewActor.valid(),IsFalse());
            AssertThat(first.sendContractAction(ContractActionKind::NewRun),IsTrue());
            exchange();
            AssertThat(first.contractStatus()->readyPlayers,Equals(std::uint8_t(1)));
            AssertThat(second.contractStatus()->phase,Equals(ContractPhase::Defeat));
            AssertThat(second.sendContractAction(ContractActionKind::NewRun),IsTrue());
            exchange();
            AssertThat(server.clientCount(),Equals(std::size_t(2)));
            for (auto* client : {&first,&second}) {
                AssertThat(client->contractStatus()->run,Equals(std::uint32_t(2)));
                AssertThat(client->contractStatus()->alive,IsTrue());
                AssertThat(client->contractStatus()->phase,Equals(ContractPhase::Station));
                const auto actor = client->contractStatus()->viewActor;
                AssertThat(actor != *client->actor(),IsTrue());
                AssertThat(std::any_of(client->replicaState().begin(),client->replicaState().end(),
                    [actor](const auto& snapshot) { return snapshot.id == actor; }),IsTrue());
                AssertThat(client->sendContractAction(ContractActionKind::Ready),IsTrue());
            }
            exchange();
            const auto actor = first.contractStatus()->viewActor;
            const auto origin = world.worldObject(actor)->position();
            InputCommand input{2,session.tickIndex()+2};
            input.moveX = 32767;
            AssertThat(first.sendInput(input),IsTrue());
            exchange();
            AssertThat(world.worldObject(actor)->position().x > origin.x,IsTrue());
            const auto accepted = first.drainAcknowledgements();
            AssertThat(std::any_of(accepted.begin(),accepted.end(),[](const auto& ack) {
                return ack.sequence == 2 && ack.result == InputCommandResult::Accepted;
            }),IsTrue());
        });

        it("ends a solo contract on death and starts a fresh run without a revive action", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            auto& world = *World::instance(World::Mode::Server);
            const auto players = ContractRun::createPlayers(world,1);
            ContractRun run(world,players);
            SimulationSession session(world);
            run.act(players[0],{1,0,ContractActionKind::Ready});
            session.advance(SimulationTickRunner::TickDurationSeconds);
            world.god().scheduleRemoval(world.worldObject(players[0]));
            world.god().remove();
            run.update();
            const auto lost = run.status(players[0]);
            AssertThat(lost.phase,Equals(ContractPhase::Defeat));
            AssertThat(lost.alive,IsFalse());
            AssertThat(lost.remaining,Equals(std::uint16_t(0)));
            AssertThat(lost.elapsedTicks,Equals(std::uint64_t(1)));
            session.advance(SimulationTickRunner::TickDurationSeconds);
            run.update();
            AssertThat(run.status(players[0]).elapsedTicks,Equals(lost.elapsedTicks));
            run.act(players[0],{2,lost.mission,ContractActionKind::Ready});
            AssertThat(run.status(players[0]).result,Equals(ContractResult::Unavailable));
            run.act(players[0],{3,lost.mission,ContractActionKind::NewRun});
            const auto fresh = run.status(players[0]);
            AssertThat(fresh.phase,Equals(ContractPhase::Station));
            AssertThat(fresh.alive,IsTrue());
            AssertThat(fresh.run,Equals(std::uint32_t(2)));
            AssertThat(fresh.creditsEarned,Equals(std::uint32_t(0)));
            AssertThat(fresh.elapsedTicks,Equals(std::uint64_t(0)));
            AssertThat(world.worldObjects().size(),Equals(std::size_t(1)));
        });

        it("continues a contract after a pilot disconnects without paying premature rewards", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);
            const auto players = ContractRun::createPlayers(*world, 2);
            ContractRun run(*world, players);
            run.act(players[0], {1, 0, ContractActionKind::Ready});
            run.act(players[1], {1, 0, ContractActionKind::Ready});
            run.removePlayer(players[1]);
            run.update();
            AssertThat(run.inMission(), IsTrue());
            AssertThat(run.status(players[0]).credits, Equals(std::uint32_t(0)));
            AssertThat(run.status(players[0]).ready, IsFalse());
            AssertThat(run.status(players[0]).remaining, Equals(std::uint16_t(4)));
        });

        it("completes a contract through authoritative combat damage", []() {
            using namespace voxellancer::protocol;
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);
            SimulationSession session(*world);
            const auto players = ContractRun::createPlayers(*world, 1);
            ContractRun run(*world, players,{},false,123);
            run.act(players.front(), {1, 0, ContractActionKind::Ready});
            std::vector<EntityId> enemies;
            for (Ship* ship : world->ships()) {
                if (run.isEnemy(*world->entityId(ship))) {
                    ship->character()->setTask(nullptr);
                    enemies.push_back(*world->entityId(ship));
                }
            }
            AssertThat(enemies.empty(),IsFalse());
            std::uint64_t sequence = 0;
            for (const auto id : enemies) {
                auto* enemy = world->worldObject(id);
                if (!enemy) continue;
                // Clear the cover and close to firing range for each hostile.
                for (WorldObject* object : world->worldObjects())
                    if (!dynamic_cast<Ship*>(object)) world->god().scheduleRemoval(object);
                world->god().remove();
                world->worldObject(players.front())->transform().setPosition(
                    enemy->position() + glm::vec3(0.0f, 0.0f, 250.0f));
                InputCommand input;
                input.sequence = ++sequence;
                input.tick = session.tickIndex()+1;
                input.buttons = FirePrimary | FireSecondary;
                input.target = *world->entityId(enemy);
                input.firePoint = enemy->crucialVoxel()->position() -
                    world->worldObject(players.front())->position();
                AssertThat(session.submitInputCommand(players.front(), input),
                    Equals(InputCommandResult::Queued));
                for (int tick = 0; tick < 1800 && world->worldObject(id); ++tick) {
                    session.advance(SimulationTickRunner::TickDurationSeconds);
                    run.update();
                }
                AssertThat(world->worldObject(id) == nullptr,IsTrue());
            }
            AssertThat(run.inMission(), IsFalse());
            AssertThat(run.status(players.front()).phase,Equals(ContractPhase::Reward));
            AssertThat(run.status(players.front()).credits, Equals(std::uint32_t(60)));
            AssertThat(run.status(players.front()).result, Equals(ContractResult::MissionCompleted));
            const auto reward = run.status(players.front());
            const auto choice = creditChoice(reward);
            run.act(players.front(),{2,reward.mission,ContractActionKind::ClaimReward,
                0,glm::ivec3(0),NoRouteNode,choice});
            AssertThat(run.status(players.front()).credits,Equals(
                reward.credits+reward.loot[static_cast<unsigned>(choice)-1].amount));
        });
        it("assigns a local battle client to the scenario player ship", []() {
            loadSimulationData();
            World::reset(false);
            WorldResetGuard resetGuard;
            World* world = World::instance(World::Mode::Server);
            SimulationSession session(*world);
            BattleScenario scenario(*world);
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

            Ship* firstShip = WorldObjectBuilder("mox", *world).buildShip();
            firstShip->transform().setPosition(glm::vec3(0.0f, 0.0f, 0.0f));
            Ship* secondShip = WorldObjectBuilder("mox", *world).buildShip();
            secondShip->transform().setPosition(glm::vec3(1000.0f, 0.0f, 0.0f));
            Ship* nearFirstShip = WorldObjectBuilder("mox", *world).buildShip();
            nearFirstShip->transform().setPosition(glm::vec3(100.0f, 0.0f, 0.0f));
            Ship* nearSecondShip = WorldObjectBuilder("mox", *world).buildShip();
            nearSecondShip->transform().setPosition(glm::vec3(900.0f, 0.0f, 0.0f));
            Ship* distantShip = WorldObjectBuilder("mox", *world).buildShip();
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
                WorldObjectBuilder("moxtar").buildRocket();
            } catch (const std::logic_error&) {
                rejectedWorldlessBuild = true;
            }
            AssertThat(rejectedWorldlessBuild, IsTrue());

            std::unique_ptr<Rocket> rocket(
                WorldObjectBuilder("moxtar", *world).buildRocket()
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
                 attempt < 100 &&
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
            for (int attempt = 0; attempt < 100 && !inputAccepted; ++attempt) {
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
            for (int attempt = 0; attempt < 100 && server.clientCount() != 0; ++attempt) {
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
                 attempt < 100 &&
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
            for (int attempt = 0; attempt < 100 && !inputAccepted; ++attempt) {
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
                WorldObjectBuilder("basicship", *world).buildShip();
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
                auto* ship = WorldObjectBuilder("contractraider", world).buildShip();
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
                 attempt < 100 &&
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
            for (int attempt = 0; attempt < 100 && !inputAccepted; ++attempt) {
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
                 attempt < 30 && firstClient.snapshotTick() <= command.tick;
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
            for (int attempt = 0; attempt < 100 && server.clientCount() != 1; ++attempt) {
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
            for (int attempt = 0; attempt < 100 && server.clientCount() != 0; ++attempt) {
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

            Ship* ship = WorldObjectBuilder("basicship", world).buildShip();
            ship->info().setName("Scenario display name");
            world.god().scheduleSpawn(ship);
            world.god().spawn();

            SimulationSession session(world);
            TcpServer server(world, session, 0);
            TcpClient client;
            AssertThat(client.connectLocal(server.port()), IsTrue());
            for (int attempt = 0;
                 attempt < 100 && client.entityContents().empty();
                 ++attempt) {
                server.poll();
                AssertThat(client.poll(), IsTrue());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

            AssertThat(client.entityContents().size(), Equals(static_cast<std::size_t>(1)));
            AssertThat(
                client.entityContents().front().definitionKey,
                Equals("basicship"));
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
                hasEquipment(voxellancer::protocol::EquipmentSlotKind::Engine, "piratethruster"),
                IsTrue()
            );
            AssertThat(
                hasEquipment(voxellancer::protocol::EquipmentSlotKind::Weapon, "gun"),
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
                Equals("basicship"));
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
                    voxellancer::protocol::EquipmentSlotKind::Engine, "piratethruster");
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

            Ship* ship = WorldObjectBuilder("basicship", world).buildShip();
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
                 attempt < 100 && client.entityContents().empty();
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
                 attempt < 100 && (!inputAccepted || events.empty());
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
                 attempt < 100 &&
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
            for (int attempt = 0; attempt < 100 && events.empty(); ++attempt) {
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
                 attempt < 100 && !client.actor();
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
            for (int attempt = 0; attempt < 100 && events.empty(); ++attempt) {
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
            for (int attempt = 0; attempt < 100 && events.empty(); ++attempt) {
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
            ship->addVoxel(new Voxel(glm::ivec3(2, 1, 0), 0xffffff));
            ship->addVoxel(new Voxel(glm::ivec3(2, 2, 0), 0xffffff, 1.0f, 1.0f));
            ship->addVoxel(new Voxel(glm::ivec3(2, 3, 0), 0xffffff));
            ship->addVoxel(new Voxel(glm::ivec3(1, 3, 0), 0xffffff));
            ship->addVoxel(new Voxel(glm::ivec3(0, 3, 0), 0xffffff));
            ship->addVoxel(new Voxel(glm::ivec3(3, 3, 0), 0xffffff));
            ship->addVoxel(new Voxel(glm::ivec3(4, 3, 0), 0xffffff));
            ship->addVoxel(new Voxel(glm::ivec3(5, 3, 0), 0xffffff));
            ship->setCrucialVoxel(glm::ivec3(2, 1, 0));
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
                Equals(static_cast<std::size_t>(9)));

            world->worldLogic().processDamageImpacts({
                DamageImpact(ship, destroyedVoxel, glm::vec3(2.0f, 0.0f, 0.0f), 1.0f)
            });
            for (int tick = 0; tick < 3; ++tick) {
                session.advance(SimulationTickRunner::TickDurationSeconds);
            }
            server.poll();
            for (int attempt = 0;
                 attempt < 100 && client.snapshotTick() < session.tickIndex();
                 ++attempt) {
                AssertThat(client.poll(), IsTrue());
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }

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
            AssertThat(originalContent->voxels.size(), Equals(static_cast<std::size_t>(2)));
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
                 attempt < 100 &&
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
            for (int attempt = 0; attempt < 100 && !accepted; ++attempt) {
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
