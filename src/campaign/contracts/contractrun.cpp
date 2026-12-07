#include "contractrun.h"
#include "contractlevel.h"
#include "contractthreat.h"
#include "combat/combat.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <locale>
#include <memory>
#include <numeric>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

#ifdef __EMSCRIPTEN__
#include "web/persistence.h"
#endif
#include "ai/basictasks/fighttask.h"
#include "ai/character.h"
#include "equipment/hardpoint.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weapon.h"
#include "equipment/weaponcatalog.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "geometry/speed.h"
#include "physics/physics.h"
#include "procedural/covergenerator.h"
#include "procedural/coverlayout.h"
#include "property/property.h"
#include "resource/shieldbuilder.h"
#include "resource/weaponbuilder.h"
#include "resource/worldobjectbuilder.h"
#include "world/god.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include "voxel/voxel.h"
#include "voxel/voxelclusterbounds.h"

using namespace voxellancer::protocol;

namespace {
    constexpr char CheckpointHeader[] = "VOXELLANCER SOLO CHECKPOINT 4";
    constexpr std::uint8_t CheckpointStatusVersion = 0;
    static_assert(ContractRouteOffset == 183 && ContractRunOffset == 446 &&
        ContractResourceOffset == 486 && ContractStatusPacketSize == 554,
        "Checkpoint status layout changed; add a checkpoint format migration.");

    std::uint64_t playerKey(EntityId actor) {
        return (static_cast<std::uint64_t>(actor.generation) << 32) | actor.index;
    }

    glm::vec3 berth(std::size_t index) {
        return glm::vec3(static_cast<float>(index) * 70.0f, 0.0f, 0.0f);
    }

    std::unique_ptr<Ship> enemyBuild(World& world, unsigned variant, float target) {
        const auto key = "contractenemy" + std::to_string(variant) + ".";
        auto object = std::unique_ptr<Ship>(WorldObjectBuilder(
            Property<std::string>::get(key + "ship"), world).buildShip());
        auto& components = object->components();
        std::vector<std::shared_ptr<Hardpoint>> mounts(
            components.hardpoints().begin(), components.hardpoints().end());
        std::sort(mounts.begin(), mounts.end(), [](const auto& a, const auto& b) {
            const auto x = a->voxel()->cell(), y = b->voxel()->cell();
            return x.x != y.x ? x.x < y.x : x.y != y.y ? x.y < y.y : x.z < y.z;
        });
        std::vector<std::string> weapons;
        std::istringstream stream(Property<std::string>::get(key + "weapons"));
        for (std::string name; std::getline(stream, name, ',');) weapons.push_back(name);
        if (weapons.empty() || weapons.size() > mounts.size())
            throw std::invalid_argument("Contract enemy loadout does not fit its hull.");
        for (std::size_t i = 0; i < mounts.size(); ++i) {
            if (i < weapons.size()) mounts[i]->setMountable(weapons[i], true);
            mounts[i]->setWeapon(i < weapons.size() ?
                std::shared_ptr<Weapon>(WeaponBuilder(weapons[i]).build()) : nullptr);
        }
        if (components.shieldSlots().size() != 1)
            throw std::invalid_argument("Contract enemy needs exactly one shield slot.");
        auto shield = std::shared_ptr<Shield>(ShieldBuilder("thinshield").build());
        components.shieldSlots().front()->setShield(shield);
        const float hp = Property<float>::get(key + "shield");
        const float recovery = Property<float>::get(key + "recovery");
        float drain = 0;
        for (const auto& gun : ContractThreat::guns(*object)) drain += gun.energy / gun.cooldown;
        const float regeneration = drain * Property<float>::get(key + "energyDuty");
        const float capacity = std::max(40.0f, ContractThreat::burstCapacity(
            ContractThreat::guns(*object), regeneration, 0));
        auto scale = [&](float multiplier) {
            object->info().setWeaponDamageMultiplier(multiplier);
            shield->setMaxHP(hp * multiplier);
            shield->setRegeneration(recovery * multiplier);
            components.configureWeaponEnergy(capacity, regeneration * multiplier, 0);
        };
        scale(1);
        if (target > ContractThreat::points(*object)) {
            float low = 1, high = 20;
            scale(high);
            if (ContractThreat::points(*object) < target)
                throw std::invalid_argument("Contract threat exceeds the authored scaling range.");
            for (unsigned iteration = 0; iteration < 20; ++iteration) {
                const float middle = (low + high) * 0.5f;
                scale(middle);
                if (ContractThreat::points(*object) < target) low = middle;
                else high = middle;
            }
            scale(low);
        }
        shield->refill();
        if (ContractThreat::firingFraction(ContractThreat::guns(*object),
                components.weaponEnergyCapacity(), components.weaponEnergyRegeneration(),
                components.weaponEnergyDelay(), ContractThreat::BurstSeconds) < 0.999f)
            throw std::logic_error("Enemy loadout cannot sustain a five-second burst.");
        return object;
    }

    void grantCredits(std::uint32_t& credits, std::uint32_t& earned, std::uint32_t amount) {
        if (credits > std::numeric_limits<std::uint32_t>::max() - amount ||
            earned > std::numeric_limits<std::uint32_t>::max() - amount)
            throw std::overflow_error("Contract reward credits overflow.");
        credits += amount;
        earned += amount;
    }
}

std::vector<EntityId> ContractRun::createPlayers(World& world, std::size_t count) {
    if (count == 0 || count > 4) {
        throw std::invalid_argument("Contracts require between one and four players.");
    }
    std::vector<Ship*> ships;
    for (std::size_t index = 0; index < count; ++index) {
        Ship* ship = WorldObjectBuilder("contractship", world).buildShip();
        ship->setPlayerControlled(true);
        ship->transform().setPosition(berth(index));
        ship->info().setName("Pilot " + std::to_string(index + 1));
        world.god().scheduleSpawn(ship);
        ships.push_back(ship);
    }
    world.god().spawn();
    std::vector<EntityId> actors;
    for (Ship* ship : ships) {
        const auto id = world.entityId(ship);
        if (!id) {
            throw std::runtime_error("Could not spawn a contract player ship.");
        }
        actors.push_back(*id);
    }
    return actors;
}

ContractRun::ContractRun(World& world, const std::vector<EntityId>& players,
    std::filesystem::path checkpoint, bool allowClientShieldShape,
    std::optional<std::uint32_t> seed):
    m_world(world),
    m_checkpoint(std::move(checkpoint)),
    m_allowClientShieldShape(allowClientShieldShape),
    m_damageBonus(Property<float>("contracts.damageRewardBonus")),
    m_shieldBonus(Property<float>("contracts.shieldRewardBonus"))
{
    if (seed) {
        m_offerRandom.seed(*seed);
        m_lootRandom.seed(*seed ^ 0x9E3779B9u);
    }
    if (players.empty() || players.size() > 4 ||
        !std::isfinite(m_damageBonus) || m_damageBonus <= 0 ||
        !std::isfinite(m_shieldBonus) || m_shieldBonus <= 0) {
        throw std::invalid_argument("Invalid contract party or economy configuration.");
    }
    for (const auto actor : players) {
        const auto object = m_world.worldObject(actor);
        if (!object || object->objectType() != WorldObjectType::Ship ||
            !m_players.emplace(playerKey(actor), PlayerState{actor}).second) {
            throw std::invalid_argument("Invalid or duplicate contract player.");
        }
        object->info().setInvulnerable(Property<bool>("general.playerShipUndestroyable"));
        m_players.at(playerKey(actor)).protection = object->info().invulnerable();
        if (object->components().hardpoints().size() > MaxContractMounts)
            throw std::invalid_argument("Contract ship has too many hardpoints.");
        refreshOffer(m_players.at(playerKey(actor)));
    }
    for (std::uint8_t id = 1; id <= 3; ++id) {
        contractLevel(id);
        contractSignal(id);
    }
    contractLevel(FlagshipLevel);
    for (std::uint8_t id = 0; id <= ShieldCatalogSize; ++id) catalogShield(id);
    m_startTick = m_world.simulationTickIndex();
    if ((!m_checkpoint.empty() || m_allowClientShieldShape) && players.size() != 1)
        throw std::invalid_argument("Checkpoints require a solo contract.");
    if (!loadCheckpoint()) {
        generateRoute();
        if (!m_checkpoint.empty()) saveCheckpoint();
    }
    m_world.god().setSalvageTracking(true);
}

ContractRun::~ContractRun() {
    m_world.god().setSalvageTracking(false);
}

void ContractRun::saveCheckpoint() const {
    const auto& player = m_players.begin()->second;
    const auto* ship = m_world.worldObject(player.actor);
    auto state = statusForPlayer(player);
    state.ready = false;
    state.readyPlayers = 0;
    state.result = ContractResult::None;
    state.viewActor = {};
    state.acknowledgedSequence = 0;
    state.elapsedTicks = m_previousElapsedTicks + m_world.simulationTickIndex() - m_startTick;
    ContractStatusPacket packet{};
    if (m_phase != ContractPhase::Station || !ship || !encodeContractStatus(state, packet))
        throw std::logic_error("Cannot checkpoint outside a live base visit.");
    packet[0] = CheckpointStatusVersion;

    auto temporary = m_checkpoint;
    temporary += "." + std::to_string(std::random_device{}()) + ".tmp";
    try {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out.imbue(std::locale::classic());
        out << CheckpointHeader << '\n';
        out.write(reinterpret_cast<const char*>(packet.data()), packet.size());
        out << '\n' << m_offerRandom << '\n' << m_lootRandom << '\n';
        out << std::count_if(ship->voxelMap().begin(), ship->voxelMap().end(),
            [](const auto& entry) { return entry.second->hp() > 0; }) << '\n';
        for (const auto& entry : ship->voxelMap()) {
            const auto& voxel = *entry.second;
            if (voxel.hp() > 0) {
                const auto cell = voxel.cell();
                out << cell.x << ' ' << cell.y << ' ' << cell.z << '\n';
            }
        }
        const auto loadout = repairLoadout(player);
        out << loadout.size() << '\n';
        for (const auto& mount : loadout)
            out << mount.cell.x << ' ' << mount.cell.y << ' ' << mount.cell.z << ' '
                << static_cast<unsigned>(mount.weapon) << '\n';
        out.close();
        if (!out) throw std::runtime_error("Could not write " + temporary.string());
        std::filesystem::rename(temporary, m_checkpoint);
#ifdef __EMSCRIPTEN__
        persistBrowserFiles();
#endif
    } catch (const std::runtime_error&) {
        std::error_code cleanupError;
        std::filesystem::remove(temporary, cleanupError);
        if (cleanupError) std::cerr << "Could not remove temporary checkpoint: " << cleanupError.message() << '\n';
        throw;
    }
}

bool ContractRun::tryCheckpoint() {
    if (m_checkpoint.empty()) return true;
    try {
        saveCheckpoint();
        return true;
    } catch (const std::runtime_error& error) {
        std::cerr << "Solo checkpoint save failed: " << error.what() << '\n';
        return false;
    }
}

bool ContractRun::loadCheckpoint() {
    if (m_checkpoint.empty() || !std::filesystem::exists(m_checkpoint)) return false;
    const auto invalid = [this]() {
        return std::runtime_error("Invalid or incompatible solo checkpoint: " + m_checkpoint.string());
    };
    if (std::filesystem::file_size(m_checkpoint) > 1024 * 1024) throw invalid();
    std::ifstream in(m_checkpoint, std::ios::binary);
    in.imbue(std::locale::classic());
    std::string header;
    ContractStatusPacket packet{};
    ContractStatus state;
    if (!std::getline(in, header))
        throw invalid();
    if (header == "VOXELLANCER SOLO CHECKPOINT 1") {
        std::array<std::uint8_t, 407> old{};
        if (!in.read(reinterpret_cast<char*>(old.data()), old.size()) ||
            (old[0] != 0 && old[0] != 30 && old[0] != 31)) throw invalid();
        std::copy(old.begin(), old.begin() + 326, packet.begin());
        std::copy(old.begin() + 326, old.end(), packet.begin() + ContractRunOffset);
    } else if ((header != CheckpointHeader && header != "VOXELLANCER SOLO CHECKPOINT 3" &&
        header != "VOXELLANCER SOLO CHECKPOINT 2") ||
        !in.read(reinterpret_cast<char*>(packet.data()), packet.size()) ||
        packet[0] != CheckpointStatusVersion) {
        throw invalid();
    }
    packet[0] = ProtocolVersion;
    if (decodeContractStatus(packet.data(), packet.size(), state) != DecodeError::None ||
        state.phase != ContractPhase::Station || !state.alive || state.players != 1 ||
        state.route.empty() || state.route[state.currentNode].kind != RouteNodeKind::Base ||
        state.selectedNode == NoRouteNode ||
        state.mission == std::numeric_limits<std::uint32_t>::max() ||
        state.run == std::numeric_limits<std::uint32_t>::max() ||
        state.elapsedTicks > std::numeric_limits<std::uint64_t>::max() / 2)
        throw invalid();
    std::mt19937 random;
    if (!(in >> random)) throw invalid();
    std::mt19937 lootRandom = random;
    if (header != "VOXELLANCER SOLO CHECKPOINT 1" && !(in >> lootRandom)) throw invalid();

    auto& player = m_players.begin()->second;
    auto* ship = m_world.worldObject(player.actor);
    std::set<Voxel*> hull;
    std::size_t voxelCount;
    if (!(in >> voxelCount) || voxelCount == 0 || voxelCount > ship->voxelMap().size())
        throw invalid();
    for (std::size_t i = 0; i < voxelCount; ++i) {
        glm::ivec3 cell;
        if (!(in >> cell.x >> cell.y >> cell.z) ||
            glm::any(glm::lessThan(cell, glm::ivec3(0))) ||
            glm::any(glm::greaterThan(cell, glm::ivec3(255))))
            throw invalid();
        auto* voxel = ship->voxel(cell);
        if (!voxel || !hull.insert(voxel).second) throw invalid();
        if (header != CheckpointHeader) {
            float hp;
            if (!(in >> hp) || !std::isfinite(hp) || hp <= 0 || hp > voxel->maxHP())
                throw invalid();
        }
    }
    auto loadout = player.loadout.mounts;
    if (header == CheckpointHeader || header == "VOXELLANCER SOLO CHECKPOINT 3") {
        std::size_t mountCount;
        if (!(in >> mountCount) || mountCount != loadout.size()) throw invalid();
        std::vector<glm::ivec3> seen;
        for (std::size_t i = 0; i < mountCount; ++i) {
            glm::ivec3 cell;
            unsigned weapon;
            if (!(in >> cell.x >> cell.y >> cell.z >> weapon) || weapon > WeaponCatalogSize ||
                std::find(seen.begin(), seen.end(), cell) != seen.end()) throw invalid();
            const auto mount = std::find_if(loadout.begin(), loadout.end(),
                [&](const auto& entry) { return entry.cell == cell; });
            if (mount == loadout.end()) throw invalid();
            const auto slot = std::find_if(ship->components().hardpoints().begin(),
                ship->components().hardpoints().end(),
                [&](const auto& entry) { return entry->voxel()->cell() == cell; });
            if (slot == ship->components().hardpoints().end() ||
                (weapon && !(*slot)->mountable(catalogWeapon(weapon).key))) throw invalid();
            mount->weapon = static_cast<std::uint8_t>(weapon);
            seen.push_back(cell);
        }
        for (const auto& mount : state.mounts) {
            const auto saved = std::find_if(loadout.begin(), loadout.end(),
                [&](const auto& entry) { return entry.cell == mount.cell; });
            if (saved == loadout.end() || saved->weapon != mount.weapon) throw invalid();
        }
    } else {
        // Old saves did not record destroyed mounts; use their authored starting weapons.
        for (const auto& mount : state.mounts)
            for (auto& saved : loadout)
                if (saved.cell == mount.cell) saved.weapon = mount.weapon;
    }
    in >> std::ws;
    if (!in.eof() || (ship->crucialVoxel() && !hull.count(ship->crucialVoxel())))
        throw invalid();

    auto& components = ship->components();
    std::size_t savedMounts = 0;
    for (const auto& slot : components.hardpoints()) {
        if (!hull.count(slot->voxel())) continue;
        const auto mount = std::find_if(state.mounts.begin(), state.mounts.end(),
            [&slot](const auto& entry) { return entry.cell == slot->voxel()->cell(); });
        if (mount == state.mounts.end() ||
            (mount->weapon && !slot->mountable(catalogWeapon(mount->weapon).key)))
            throw invalid();
        ++savedMounts;
    }
    if (savedMounts != state.mounts.size()) throw invalid();

    if (state.shieldBuild) {
        const auto key = catalogShield(state.shieldBuild).key;
        for (auto& slot : components.shieldSlots()) {
            if (!slot->mountable(key)) throw invalid();
            slot->setShield(std::shared_ptr<Shield>(ShieldBuilder(key).build()));
        }
    }
    std::vector<Voxel*> lost;
    for (const auto& entry : ship->voxelMap()) {
        auto* voxel = entry.second;
        if (!hull.count(voxel)) lost.push_back(voxel);
        else voxel->restoreHP();
    }
    for (auto* voxel : lost) ship->removeVoxel(voxel);
    for (const auto& slot : components.hardpoints()) {
        const auto mount = std::find_if(state.mounts.begin(), state.mounts.end(),
            [&slot](const auto& entry) { return entry.cell == slot->voxel()->cell(); });
        slot->setWeapon(mount->weapon
            ? std::shared_ptr<Weapon>(WeaponBuilder(catalogWeapon(mount->weapon).key).build())
            : nullptr);
    }
    player.credits = state.credits;
    player.gun = state.gun;
    player.shield = state.shield;
    player.offer = state.offer;
    player.loadout.shieldBuild = state.shieldBuild;
    player.inventory = state.inventory;
    player.loadout.mounts = std::move(loadout);
    player.creditsEarned = state.creditsEarned;
    player.weaponsFound = state.weaponsFound;
    player.loadout.damageUpgrades = state.damageUpgrades;
    player.loadout.shieldUpgrades = state.shieldUpgrades;
    player.loadout.energyUpgrades = state.energyUpgrades;
    player.rewardWeapon = state.rewardWeapon;
    player.rewardUpgrade = state.rewardUpgrade;
    applyUpgrades(player);
    components.refillWeaponEnergy();
    for (auto& slot : components.shieldSlots())
        if (slot->shield()) slot->shield()->refill();
    m_run = state.run;
    m_mission = state.mission;
    m_route = std::move(state.route);
    m_currentNode = state.currentNode;
    m_selectedNode = state.selectedNode;
    m_visitedNodes = state.visitedNodes;
    m_attacksCleared = state.attacksCleared;
    m_enemiesDefeated = state.enemiesDefeated;
    m_basesVisited = state.basesVisited;
    m_previousElapsedTicks = state.elapsedTicks;
    m_offerRandom = random;
    m_lootRandom = lootRandom;
    return true;
}

bool ContractRun::alive(const PlayerState& player) const {
    return player.alive && m_world.worldObject(player.actor) != nullptr;
}

EntityId ContractRun::controlledActor(EntityId player) const {
    const auto& state = m_players.at(playerKey(player));
    return alive(state) ? state.actor : EntityId{};
}

EntityId ContractRun::viewActor(EntityId player) const {
    const auto own = controlledActor(player);
    if (own.valid()) return own;
    for (const auto& entry : m_players)
        if (alive(entry.second)) return entry.second.actor;
    return {};
}

bool ContractRun::contains(EntityId player) const {
    return m_players.find(playerKey(player)) != m_players.end();
}

bool ContractRun::inMission() const {
    return m_phase == ContractPhase::Mission;
}

bool ContractRun::isEnemy(EntityId actor) const {
    return m_combat && m_combat->isHostile(actor);
}

ContractStatus ContractRun::status(EntityId player) const {
    return statusForPlayer(m_players.at(playerKey(player)));
}

const ShipLoadout& ContractRun::loadout(EntityId player) const {
    return m_players.at(playerKey(player)).loadout;
}

void ContractRun::setLoadout(EntityId player, ShipLoadout loadout) {
    auto& state = m_players.at(playerKey(player));
    state.loadout = std::move(loadout);
    applyLoadout(state);
}

ContractStatus ContractRun::statusForPlayer(const PlayerState& personal) const {
    ContractStatus state;
    state.phase = m_phase;
    state.run = m_run;
    state.alive = alive(personal);
    if (state.alive) {
        state.viewActor = personal.actor;
    } else {
        for (const auto& entry : m_players) {
            if (alive(entry.second)) {
                state.viewActor = entry.second.actor;
                break;
            }
        }
    }
    state.livingPlayers = static_cast<std::uint8_t>(std::count_if(
        m_players.begin(), m_players.end(), [this](const auto& entry) { return alive(entry.second); }));
    state.pendingRewards = m_phase == ContractPhase::Reward
        ? static_cast<std::uint8_t>(std::count_if(m_players.begin(), m_players.end(),
            [this](const auto& entry) { return alive(entry.second) && !entry.second.rewardClaimed; }))
        : 0;
    state.rewardClaimed = personal.rewardClaimed;
    state.rewardWeapon = personal.rewardWeapon;
    state.rewardUpgrade = personal.rewardUpgrade;
    state.damageUpgrades = personal.loadout.damageUpgrades;
    state.shieldUpgrades = personal.loadout.shieldUpgrades;
    state.energyUpgrades = personal.loadout.energyUpgrades;
    state.loot = personal.loot;
    state.encounterThreat = m_encounterThreat;
    state.energyUpgrades = personal.loadout.energyUpgrades;
    state.loot = personal.loot;
    state.encounterThreat = m_encounterThreat;
    state.creditsEarned = personal.creditsEarned;
    state.weaponsFound = personal.weaponsFound;
    state.attacksCleared = m_attacksCleared;
    state.enemiesDefeated = m_enemiesDefeated +
        (m_combat ? static_cast<std::uint16_t>(m_combat->result().hostilesDefeated) : 0);
    state.basesVisited = m_basesVisited;
    state.elapsedTicks = m_phase == ContractPhase::Complete || m_phase == ContractPhase::Defeat
        ? m_previousElapsedTicks + m_endTick - m_startTick : 0;
    state.route = m_route;
    state.currentNode = m_currentNode;
    state.selectedNode = m_selectedNode;
    state.visitedNodes = m_visitedNodes;
    state.mission = m_mission;
    state.credits = personal.credits;
    state.gun = personal.gun;
    state.shield = personal.shield;
    state.ready = personal.ready;
    state.players = static_cast<std::uint8_t>(m_players.size());
    state.readyPlayers = static_cast<std::uint8_t>(std::count_if(
        m_players.begin(), m_players.end(),
        [](const auto& entry) { return entry.second.ready; }));
    state.remaining = m_combat
        ? static_cast<std::uint16_t>(m_combat->result().hostilesRemaining()) : 0;
    state.result = personal.result;
    state.acknowledgedSequence = personal.lastSequence;
    state.offer = personal.offer;
    state.inventory = personal.inventory;
    state.gunPrice = catalogWeapon(personal.offer).price;
    state.shieldPrice = catalogShield(1).price;
    state.shieldBuild = personal.loadout.shieldBuild;
    if (m_phase == ContractPhase::Reward || inMission()) {
        state.reward = encounterReward();
    } else if (m_selectedNode != NoRouteNode) {
        const auto& node = m_route[m_selectedNode];
        if (node.kind == RouteNodeKind::Attack) state.reward = contractLevel(node.level).reward;
        if (node.kind == RouteNodeKind::Encounter) state.reward = contractSignal(node.level).reward;
    }
    auto* object = m_world.worldObject(personal.actor);
    state.invulnerable = personal.protection;
    if (object) {
        state.threatPoints = ContractThreat::points(*object);
        state.threatPoints = ContractThreat::points(*object);
        const auto blocks = object->voxelMap().size();
        if (personal.originalHullBlocks > blocks)
            state.missingHullBlocks = static_cast<std::uint32_t>(personal.originalHullBlocks - blocks);
        if (m_phase == ContractPhase::Station && state.alive)
            state.repairPrice = repairPrice(personal);
        for (const auto& slot : object->components().shieldSlots()) if (slot->shield()) {
            state.shieldHP += slot->shield()->hp();
            state.shieldCapacity += slot->shield()->maxHP();
            state.shieldRegeneration += slot->shield()->regeneration();
            state.shieldRechargeRemaining = std::max(
                state.shieldRechargeRemaining,slot->shield()->rechargeRemaining());
        }
        state.weaponEnergy = object->components().weaponEnergy();
        state.weaponEnergyCapacity = object->components().weaponEnergyCapacity();
        state.weaponEnergyRegeneration = object->components().weaponEnergyRegeneration();
        state.weaponEnergyRechargeRemaining = object->components().weaponEnergyRechargeRemaining();
        for (const auto& slot : object->components().hardpoints()) {
            state.mounts.push_back({slot->voxel()->cell(), slot->weapon()
                ? catalogWeaponId(slot->weapon()->equipmentKey()) : std::uint8_t(0)});
        }
        std::sort(state.mounts.begin(), state.mounts.end(), [](const auto& a, const auto& b) {
            return a.cell.x != b.cell.x ? a.cell.x < b.cell.x
                : a.cell.y != b.cell.y ? a.cell.y < b.cell.y : a.cell.z < b.cell.z;
        });
    }
    return state;
}

void ContractRun::act(EntityId actor, const ContractAction& action) {
    if (action.kind != ContractActionKind::Ready &&
        action.kind != ContractActionKind::BuyGun &&
        action.kind != ContractActionKind::BuyShield &&
        action.kind != ContractActionKind::EnableInvulnerability &&
        action.kind != ContractActionKind::DisableInvulnerability &&
        action.kind != ContractActionKind::EquipGun &&
        action.kind != ContractActionKind::SelectNode &&
        action.kind != ContractActionKind::ClaimReward &&
        action.kind != ContractActionKind::NewRun &&
        action.kind != ContractActionKind::RepairHull &&
        action.kind != ContractActionKind::SellGun &&
        action.kind != ContractActionKind::UpgradeEnergy &&
        action.kind != ContractActionKind::UpgradePayload &&
        action.kind != ContractActionKind::UpgradeShield) {
        throw std::invalid_argument("Unknown contract action.");
    }
    if ((action.shieldShape != ShieldType::None && action.shieldShape != ShieldType::Hull &&
         action.shieldShape != ShieldType::Sphere) ||
        (action.kind != ContractActionKind::Ready && action.kind != ContractActionKind::NewRun &&
         action.shieldShape != ShieldType::None))
        throw std::invalid_argument("Invalid requested shield shape.");
    auto& player = m_players.at(playerKey(actor));
    const bool protectionSetting =
        action.kind == ContractActionKind::EnableInvulnerability ||
        action.kind == ContractActionKind::DisableInvulnerability;
    if (action.sequence <= player.lastSequence) {
        player.result = ContractResult::StaleRequest;
        return;
    }
    player.lastSequence = action.sequence;
    if (!protectionSetting && action.mission != m_mission) {
        player.result = ContractResult::StaleRequest;
        return;
    }
    auto* object = m_world.worldObject(player.actor);
    if (protectionSetting) {
        player.protection = action.kind == ContractActionKind::EnableInvulnerability;
        if (object) object->info().setInvulnerable(player.protection);
        player.result = ContractResult::Accepted;
        return;
    }
    if (action.kind == ContractActionKind::NewRun) {
        if (m_phase != ContractPhase::Complete && m_phase != ContractPhase::Defeat) {
            player.result = ContractResult::WrongPhase;
            return;
        }
        player.ready = true;
        player.result = ContractResult::Accepted;
        if (std::all_of(m_players.begin(), m_players.end(),
                [](const auto& entry) { return entry.second.ready; })) {
            applyRequestedShieldShape(action.shieldShape);
            startNewRun();
        }
        return;
    }
    if (!alive(player)) {
        player.result = ContractResult::Unavailable;
        return;
    }
    if (action.kind == ContractActionKind::ClaimReward) {
        player.result = m_phase == ContractPhase::Reward
            ? claimReward(player, action.choice) : ContractResult::WrongPhase;
        if (player.result == ContractResult::Accepted) finishRewards();
        return;
    }
    if (m_phase != ContractPhase::Station && m_phase != ContractPhase::Route) {
        player.result = ContractResult::WrongPhase;
        return;
    }
    if (action.kind == ContractActionKind::SelectNode) {
        if (action.node >= m_route.size() ||
            !(m_route[m_currentNode].links & (1u << action.node))) {
            player.result = ContractResult::InvalidRoute;
        } else {
            if (m_selectedNode != action.node) {
                advanceRevision();
                m_selectedNode = action.node;
                for (auto& entry : m_players) entry.second.ready = false;
            }
            player.result = ContractResult::Accepted;
        }
        return;
    }
    if (action.kind == ContractActionKind::Ready) {
        if (m_selectedNode == NoRouteNode) {
            player.result = ContractResult::InvalidRoute;
            return;
        }
        player.ready = true;
        player.result = ContractResult::Accepted;
        if (std::all_of(m_players.begin(), m_players.end(),
                [this](const auto& entry) { return !alive(entry.second) || entry.second.ready; })) {
            if (m_phase == ContractPhase::Station && !tryCheckpoint()) {
                player.ready = false;
                player.result = ContractResult::CheckpointFailed;
                return;
            }
            advanceRevision();
            if (m_route[m_selectedNode].kind == RouteNodeKind::Base) {
                m_currentNode = m_selectedNode;
                m_visitedNodes |= 1u << m_currentNode;
                chooseNext();
                ++m_basesVisited;
                visitBase();
            } else {
                applyRequestedShieldShape(action.shieldShape);
                deploy();
            }
        }
    } else {
        if (m_phase != ContractPhase::Station) {
            player.result = ContractResult::WrongPhase;
            return;
        }
        player.result = action.kind == ContractActionKind::RepairHull ? repair(player)
            : action.kind == ContractActionKind::UpgradeEnergy ||
                action.kind == ContractActionKind::UpgradePayload ||
                action.kind == ContractActionKind::UpgradeShield ? upgrade(player, action.kind)
            : action.kind == ContractActionKind::UpgradeEnergy ||
                action.kind == ContractActionKind::UpgradePayload ||
                action.kind == ContractActionKind::UpgradeShield ? upgrade(player, action.kind)
            : action.kind == ContractActionKind::EquipGun
            ? equip(player, action)
            : action.kind == ContractActionKind::SellGun
            ? sell(player, action.weapon)
            : purchase(player, action.kind == ContractActionKind::BuyGun, action.shield ? action.shield : 1);
        if (player.result == ContractResult::Accepted) {
            player.ready = false;
        }
    }
}

void ContractRun::advanceRevision() {
    if (m_mission == std::numeric_limits<std::uint32_t>::max())
        throw std::overflow_error("Contract route revision exhausted.");
    ++m_mission;
}

void ContractRun::generateRoute() {
    m_route.clear();
    m_route.push_back({RouteNodeKind::Base, 0, 0, 1, 0});
    const auto distress = static_cast<int>(SignalKind::Distress);
    const auto otherSignal = static_cast<int>(std::bernoulli_distribution{}(m_offerRandom)
        ? SignalKind::Derelict : SignalKind::Decoy);
    const bool distressFirst = std::bernoulli_distribution{}(m_offerRandom);
    const auto firstSignal = distressFirst ? distress : otherSignal;
    const auto secondSignal = distressFirst ? otherSignal : distress;
    for (std::uint8_t row = 1; row < FinaleRow; ++row) {
        const int baseLane = std::uniform_int_distribution<int>(0, 2)(m_offerRandom);
        for (std::uint8_t lane = 0; lane < 3; ++lane) {
            auto kind = RouteNodeKind::Attack;
            if (row == 2 || row == 4 || row == 7 || row == 9) {
                if (lane == baseLane) kind = RouteNodeKind::Base;
                else if (lane == (baseLane + 1) % 3) kind = RouteNodeKind::Encounter;
            }
            const auto level = kind == RouteNodeKind::Base ? 0
                : kind == RouteNodeKind::Encounter ? (row == 2 ? firstSignal : secondSignal) : row == 1 ? lane + 1
                : std::uniform_int_distribution<int>(1, 3)(m_offerRandom);
            m_route.push_back({kind, static_cast<std::uint8_t>(level), row, lane, 0});
        }
    }
    m_route.push_back({RouteNodeKind::Attack, FlagshipLevel, FinaleRow, 1, 0});
    for (auto& node : m_route) {
        for (std::size_t next = 0; next < m_route.size(); ++next) {
            const auto& candidate = m_route[next];
            if (candidate.row == node.row + 1 &&
                (node.row == 0 || candidate.row == FinaleRow ||
                    std::abs(static_cast<int>(node.lane) - static_cast<int>(candidate.lane)) <= 1))
                node.links |= 1u << next;
        }
    }
    chooseNext();
}

void ContractRun::chooseNext() {
    m_selectedNode = NoRouteNode;
    for (std::size_t i = 0; i < m_route.size(); ++i)
        if (m_route[m_currentNode].links & (1u << i)) {
            m_selectedNode = static_cast<std::uint8_t>(i);
            break;
        }
}

std::uint32_t ContractRun::repairPrice(const PlayerState& player) const {
    const auto* ship = m_world.worldObject(player.actor);
    const auto loadout = repairLoadout(player);
    const auto hullPrice = Property<int>::get("contracts.hullVoxelRepairPrice", 1);
    if (hullPrice <= 0) throw std::invalid_argument("Hull voxel repair price must be positive.");
    std::uint64_t price = 0;
    for (const auto cell : player.hullCells) {
        const auto* voxel = ship->voxel(cell);
        if (voxel) continue;
        const auto mount = std::find_if(loadout.begin(), loadout.end(),
            [&](const auto& entry) { return entry.cell == cell; });
        price += mount != loadout.end() && mount->weapon
            ? catalogWeapon(mount->weapon).price / 2 : static_cast<std::uint32_t>(hullPrice);
    }
    if (price > std::numeric_limits<std::uint32_t>::max())
        throw std::overflow_error("Contract repair price exceeds the credit limit.");
    return static_cast<std::uint32_t>(price);
}

std::vector<ContractMount> ContractRun::repairLoadout(const PlayerState& player) const {
    auto loadout = player.loadout.mounts;
    for (const auto& slot : m_world.worldObject(player.actor)->components().hardpoints())
        for (auto& mount : loadout)
            if (mount.cell == slot->voxel()->cell())
                mount.weapon = slot->weapon() ? catalogWeaponId(slot->weapon()->equipmentKey()) : 0;
    return loadout;
}

ContractResult ContractRun::repair(PlayerState& player) {
    const auto price = repairPrice(player);
    if (price == 0) return ContractResult::HullIntact;
    if (player.credits < price) return ContractResult::InsufficientCredits;
    auto* ship = m_world.worldObject(player.actor);
    const auto loadout = repairLoadout(player);
    WorldObjectBuilder(ship->info().definitionKey(), m_world).restoreMissingVoxels(*ship);
    for (const auto& slot : ship->components().hardpoints()) {
        const auto mount = std::find_if(loadout.begin(), loadout.end(),
            [&](const auto& entry) { return entry.cell == slot->voxel()->cell(); });
        if (mount == loadout.end()) throw std::logic_error("Rebuilt mount has no saved loadout.");
    }
    applyLoadout(player);
    for (const auto& entry : ship->voxelMap())
        entry.second->restoreHP();
    player.loadout.mounts = loadout;
    ship->components().refillWeaponEnergy();
    for (const auto& slot : ship->components().shieldSlots())
        if (slot->shield()) slot->shield()->refill();
    player.credits -= price;
    return ContractResult::Accepted;
}

void ContractRun::visitBase() {
    m_phase = ContractPhase::Station;
    for (auto& entry : m_players) {
        if (!alive(entry.second)) continue;
        refreshOffer(entry.second);
        entry.second.ready = false;
        entry.second.result = ContractResult::Accepted;
        auto* ship = m_world.worldObject(entry.second.actor);
        if (ship) {
            ship->components().refillWeaponEnergy();
            for (auto& slot : ship->components().shieldSlots())
                if (slot->shield()) slot->shield()->refill();
        }
        if (!tryCheckpoint()) m_players.begin()->second.result = ContractResult::CheckpointFailed;
    }
}

ContractResult ContractRun::purchase(PlayerState& player, bool gun, std::uint8_t shieldID) {
    if (!gun && (shieldID == 0 || shieldID > ShieldCatalogSize)) return ContractResult::Incompatible;
    if (gun ? player.gun : player.loadout.shieldBuild == shieldID) {
        return ContractResult::AlreadyOwned;
    }
    const auto price = gun ? catalogWeapon(player.offer).price
        : catalogShield(shieldID).price;
    if (player.credits < price) {
        return ContractResult::InsufficientCredits;
    }
    auto* ship = static_cast<Ship*>(m_world.worldObject(player.actor));
    if (gun) {
        unsigned count = 0;
        for (auto quantity : player.inventory) count += quantity;
        if (count >= ContractInventoryCapacity) return ContractResult::InventoryFull;
        ++player.inventory[player.offer - 1];
        player.gun = true;
    } else {
        const auto key = catalogShield(shieldID).key;
        std::vector<std::pair<std::shared_ptr<ShieldSlot>, std::shared_ptr<Shield>>> shields;
        for (auto& slot : ship->components().shieldSlots()) {
            if (!slot->mountable(key)) {
                return ContractResult::Incompatible;
            }
            auto shield = std::shared_ptr<Shield>(ShieldBuilder(key).build());
            if (!shield) {
                throw std::runtime_error("Could not build the contract shop shield.");
            }
            shields.emplace_back(slot, std::move(shield));
        }
        if (shields.empty()) {
            return ContractResult::Incompatible;
        }
        player.shield = true;
        player.loadout.shieldBuild = shieldID;
        applyLoadout(player);
    }
    player.credits -= price;
    return ContractResult::Accepted;
}

ContractResult ContractRun::sell(PlayerState& player, std::uint8_t weapon) {
    if (weapon == 0 || weapon > WeaponCatalogSize) return ContractResult::Incompatible;
    if (player.inventory[weapon - 1] == 0) return ContractResult::Unavailable;
    const auto price = catalogWeapon(weapon).price / 2;
    if (player.credits > std::numeric_limits<std::uint32_t>::max() - price)
        throw std::overflow_error("Contract sale exceeds the credit limit.");
    --player.inventory[weapon - 1];
    player.credits += price;
    return ContractResult::Accepted;
}

void ContractRun::refreshOffer(PlayerState& player) {
    if (player.originalHullBlocks == 0) {
        auto* ship = m_world.worldObject(player.actor);
        player.originalHullBlocks = ship->voxelMap().size();
        for (const auto& entry : ship->voxelMap()) player.hullCells.push_back(entry.first);
        for (const auto& slot : ship->components().hardpoints())
            player.loadout.mounts.push_back({slot->voxel()->cell(), slot->weapon()
                ? catalogWeaponId(slot->weapon()->equipmentKey()) : std::uint8_t(0)});
    }
    player.offer = static_cast<std::uint8_t>(
        std::uniform_int_distribution<int>(1, WeaponCatalogSize)(m_offerRandom));
    player.gun = false;
}

ContractResult ContractRun::equip(PlayerState& player, const ContractAction& action) {
    if (action.weapon == 0 || action.weapon > WeaponCatalogSize)
        return ContractResult::Incompatible;
    if (player.inventory[action.weapon - 1] == 0) return ContractResult::Unavailable;
    auto* ship = m_world.worldObject(player.actor);
    const auto slot = std::find_if(ship->components().hardpoints().begin(),
        ship->components().hardpoints().end(), [&](const auto& candidate) {
            return candidate->voxel()->cell() == action.cell;
        });
    if (slot == ship->components().hardpoints().end()) return ContractResult::InvalidSlot;
    const auto key = catalogWeapon(action.weapon).key;
    if (!(*slot)->mountable(key)) return ContractResult::Incompatible;
    const auto saved = std::find_if(player.loadout.mounts.begin(), player.loadout.mounts.end(),
        [&](const auto& entry) { return entry.cell == action.cell; });
    if (saved == player.loadout.mounts.end()) throw std::logic_error("Mount has no saved loadout.");
    const auto previous = saved->weapon;
    if (previous == action.weapon) return ContractResult::AlreadyOwned;
    saved->weapon = action.weapon;
    --player.inventory[action.weapon - 1];
    if (previous) ++player.inventory[previous - 1];
    applyLoadout(player);
    return ContractResult::Accepted;
}

namespace {
    float shipRadius(WorldObject& ship) {
        return ship.bounds().sphere().radius();
    }

    std::uint64_t mix(std::uint64_t value) {
        value += 0x9E3779B97F4A7C15ull;
        value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
        value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
        return value ^ (value >> 31);
    }
}

void ContractRun::applyRequestedShieldShape(ShieldType shape) {
    if (!m_allowClientShieldShape || shape == ShieldType::None) return;
    m_world.setShieldShape(shape == ShieldType::Sphere ? "SPHERE" : "HULL");
    for (Ship* ship : m_world.ships())
        if (ship->shieldType() != ShieldType::None) ship->setShieldType(shape);
}

void ContractRun::deploy() {
    for (auto& entry : m_players)
        if (alive(entry.second)) applyLoadout(entry.second);
    const auto& node = m_route[m_selectedNode];
    const auto level = node.kind == RouteNodeKind::Encounter ? contractSignal(node.level) : contractLevel(node.level);
    m_salvage.clear();
    m_world.god().drainSalvage();
    m_encounterThreat = 0;
    m_reward = level.reward + 25 * (node.row - 1);
    if (level.enemiesPerPlayer == 0) {
        finishCombat(true);
        return;
    }
    const float engagement = contractEngagementRange();
    // Enemies start beyond engagement range of every berth and close in once alerted.
    const float depth = engagement + 260.0f;
    std::size_t pilotCount = 0;
    std::vector<procedural::CoverKeepOut> obstacles;
    for (auto& entry : m_players) {
        WorldObject* ship = m_world.worldObject(entry.second.actor);
        if (!alive(entry.second)) continue;
        ++pilotCount;
        obstacles.push_back({ship->position(), shipRadius(*ship) + 60.0f});
        entry.second.ready = false;
    }
    const bool finale = node.kind == RouteNodeKind::Attack && node.level == FlagshipLevel;
    const float budget = ContractThreat::budget(node.row, node.level > 1, finale);
    const unsigned perPilot = static_cast<unsigned>(glm::clamp(
        std::ceil(budget / (6.0f + node.row * 0.35f)), 1.0f, 4.0f));
    const std::size_t count = perPilot * pilotCount;
    const float target = budget / perPilot;
    CombatSpec spec;
    spec.engagementRange = engagement;
    if (level.rescueBonus) {
        Ship* wingman = WorldObjectBuilder(DistressWingmanDefinition, m_world).buildShip();
        wingman->transform().setPosition(glm::vec3(-110.0f, 0.0f, -90.0f));
        obstacles.push_back({wingman->position(), shipRadius(*wingman) + 40.0f});
        spec.allies.push_back({std::unique_ptr<Ship>(wingman),
            AiArchetype::Interceptor, ShootingSkill{0.65f,0.55f,0.55f}});
        m_rescueBonus = level.rescueBonus;
    }
    std::vector<unsigned> eligible;
    for (unsigned variant = 1; variant <= 6; ++variant) {
        auto candidate = enemyBuild(m_world, variant, 0);
        if (ContractThreat::points(*candidate) <= target) eligible.push_back(variant);
    }
    if (eligible.empty())
        throw std::logic_error("No authored enemy fits the encounter threat budget.");
    for (std::size_t index = 0; index < count; ++index) {
        const bool flagship = finale && index == 0;
        const auto variant = eligible[std::uniform_int_distribution<std::size_t>(
            0, eligible.size() - 1)(m_offerRandom)];
        auto built = enemyBuild(m_world, variant, target);
        Ship* enemy = built.get();
        if (flagship) enemy->transform().setScale(enemy->transform().scale() * 2.0f);
        m_encounterThreat += ContractThreat::points(*enemy);
        glm::vec3 position(static_cast<float>(index) * 70.0f, 0.0f, -depth);
        if (level.formation == 2)
            position = glm::vec3(index % 2 ? 150.0f : -150.0f,
                0.0f, -depth - (index / 2) * 60.0f);
        if (level.formation == 3)
            position = glm::vec3(static_cast<float>(index) * 90.0f, 0.0f, -depth - 100.0f);
        if (finale) position = flagship ? glm::vec3(35.0f, 0.0f, -depth - 110.0f) :
            glm::vec3(index % 2 ? -115.0f : 135.0f, 0.0f, -depth - 30.0f - 70.0f * (index / 2));
        const float radius = shipRadius(*enemy) + 60.0f;
        for (std::size_t pass = 0; pass <= obstacles.size(); ++pass) {
            bool relocated = false;
            for (const auto& obstacle : obstacles) {
                const float separation = radius + obstacle.radius;
                if (glm::distance(position,obstacle.position) < separation) {
                    position.z = std::min(position.z,obstacle.position.z-separation-1.0f);
                    relocated = true;
                }
            }
            if (!relocated) break;
            if (pass == obstacles.size())
                throw std::logic_error("Could not separate the contract formation.");
        }
        enemy->transform().setPosition(position);
        enemy->info().setName(finale && !flagship ? "REGENT ESCORT" : level.name);
        CombatShip hostile{nullptr, flagship ? AiArchetype::Cruiser :
            enemy->shipType() == ShipType::Cruiser ? AiArchetype::Cruiser : AiArchetype::Interceptor,
            flagship ? ShootingSkill{0.80f,0.55f,0.60f} : ShootingSkill::defaults()};
        hostile.ship = std::move(built);
        spec.hostiles.push_back(std::move(hostile));
        obstacles.push_back({position, radius});
    }
    // Kept apart from m_offerRandom so cover never shifts reward or route rolls.
    const std::uint64_t coverSeed = mix(m_world.simulationTickIndex() ^ mix(m_selectedNode + 1));
    spec.coverLayout = m_coverLayout = level.layouts[mix(coverSeed) % level.layouts.size()];
    spec.coverSeed = coverSeed;
    spec.coverArena.nearZ = -170.0f;
    spec.coverArena.farZ = -(depth - 150.0f);
    spec.coverArena.centerX = 80.0f;
    spec.coverArena.halfWidth = 520.0f;
    spec.coverArena.keepOut = std::move(obstacles);
    std::vector<EntityId> pilots;
    for (const auto& entry : m_players)
        if (alive(entry.second)) pilots.push_back(entry.second.actor);
    m_combat = std::make_unique<CombatRunner>(m_world, std::move(pilots), std::move(spec));
    m_combat->start();
    m_phase = ContractPhase::Mission;
}

procedural::CoverLayout ContractRun::coverLayout() const {
    return m_coverLayout;
}

std::uint32_t ContractRun::encounterReward() const {
    const bool rescued = m_combat && m_combat->result().alliesSurvived > 0;
    return m_reward + (rescued ? m_rescueBonus : 0);
}

void ContractRun::update() {
    if (m_phase == ContractPhase::Complete || m_phase == ContractPhase::Defeat) return;
    for (auto& entry : m_players) {
        if (!alive(entry.second)) {
            entry.second.alive = false;
            entry.second.ready = false;
        }
    }
    if (m_combat) m_combat->update();
    const auto outcome = m_combat ? m_combat->result().outcome : CombatOutcome::Running;
    if (std::none_of(m_players.begin(), m_players.end(),
            [this](const auto& entry) { return alive(entry.second); }) ||
        outcome == CombatOutcome::Failure)
        finishCombat(false);
    else if (outcome == CombatOutcome::Success) finishCombat(true);
    else if (m_phase == ContractPhase::Reward) finishRewards();
}

void ContractRun::finishCombat(bool success) {
    advanceRevision();
    if (m_combat) {
        m_combat->update();
        m_enemiesDefeated += static_cast<std::uint16_t>(m_combat->result().hostilesDefeated);
        rollSalvage(m_combat->result().salvage);
    }
    if (success) {
        m_reward = encounterReward();
        m_currentNode = m_selectedNode;
        m_visitedNodes |= 1u << m_currentNode;
        chooseNext();
    }
    m_phase = success ? ContractPhase::Reward : ContractPhase::Defeat;
    if (success) {
        if (m_route[m_currentNode].kind == RouteNodeKind::Attack) ++m_attacksCleared;
    } else m_endTick = m_world.simulationTickIndex();
    clearCombat();
    std::size_t index = 0;
    for (auto& entry : m_players) {
        auto& player = entry.second;
        player.ready = false;
        player.rewardClaimed = false;
        player.result = success ? ContractResult::MissionCompleted : ContractResult::RunDefeated;
        if (success) {
            if (alive(player))
                grantCredits(player.credits, player.creditsEarned, 50 + 10 * m_route[m_currentNode].row);
            offerLoot(player);
        }
        auto* ship = m_world.worldObject(player.actor);
        if (ship) {
            for (const auto& entry : ship->voxelMap()) entry.second->restoreHP();
            ship->updateTransformAndGeode(
                berth(index++), glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
            ship->physics().setSpeed(Speed());
            ship->components().setEngineState(EngineState());
        }
    }
}

void ContractRun::clearCombat(bool removePlayers) {
    m_combat.reset();
    m_rescueBonus = 0;
    std::vector<EntityId> keep;
    if (!removePlayers)
        for (const auto& entry : m_players) keep.push_back(entry.second.actor);
    CombatRunner::clearWorld(m_world, keep);
}

void ContractRun::applyUpgrades(PlayerState& player) {
    auto* ship = m_world.worldObject(player.actor);
    if (!ship) throw std::logic_error("Cannot upgrade a missing contract ship.");
    ship->info().setWeaponDamageMultiplier(1.0f + player.loadout.damageUpgrades * m_damageBonus);
    ship->components().setWeaponEnergyUpgradeBonuses(
        1.0f + player.loadout.energyUpgrades * 0.25f,
        std::min(MaxShieldedEnergyDiscount, player.loadout.shieldUpgrades * ShieldedEnergyDiscountPerStack));
    const auto key = ship->info().definitionKey() + ".general.";
    ship->components().configureWeaponEnergy(
        Property<float>::get(key + "weaponEnergyCapacity", 100.0f) *
            (1.0f + player.loadout.energyUpgrades * 0.25f),
        Property<float>::get(key + "weaponEnergyRegeneration", 40.0f),
        Property<float>::get(key + "weaponEnergyDelay", 0.0f));
    for (auto& slot : ship->components().shieldSlots()) {
        auto shield = slot->shield();
        if (!shield) continue;
        const float fraction = shield->maxHP() > 0 ? shield->hp() / shield->maxHP() : 0;
        shield->setMaxHP(Property<float>(shield->equipmentKey() + ".general.hp") *
            (1.0f + player.loadout.shieldUpgrades * m_shieldBonus));
        shield->setHP(shield->maxHP() * fraction);
    }
}

void ContractRun::applyLoadout(PlayerState& player) {
    auto* ship = m_world.worldObject(player.actor);
    if (!ship) throw std::logic_error("Cannot configure a missing contract ship.");
    auto& components = ship->components();
    for (const auto& slot : components.hardpoints()) {
        const auto mount = std::find_if(player.loadout.mounts.begin(), player.loadout.mounts.end(),
            [&](const auto& entry) { return entry.cell == slot->voxel()->cell(); });
        if (mount == player.loadout.mounts.end()) continue;
        const auto current = slot->weapon()
            ? catalogWeaponId(slot->weapon()->equipmentKey()) : std::uint8_t(0);
        if (current == mount->weapon) continue;
        slot->setWeapon(mount->weapon
            ? std::shared_ptr<Weapon>(WeaponBuilder(catalogWeapon(mount->weapon).key).build())
            : nullptr);
    }
    if (player.loadout.shieldBuild) {
        const auto key = catalogShield(player.loadout.shieldBuild).key;
        for (auto& slot : components.shieldSlots()) {
            if (slot->shield() && slot->shield()->equipmentKey() == key) continue;
            slot->setShield(std::shared_ptr<Shield>(ShieldBuilder(key).build()));
        }
    }
    applyUpgrades(player);
}

ContractResult ContractRun::claimReward(PlayerState& player, RewardChoice choice) {
    if (player.rewardClaimed) return ContractResult::RewardAlreadyClaimed;
    const auto index = static_cast<std::uint8_t>(choice);
    if (index < 1 || index > player.loot.size()) return ContractResult::InvalidReward;
    const auto& offer = player.loot[index - 1];
    if (offer.kind == LootKind::Credits) {
        grantCredits(player.credits, player.creditsEarned, offer.amount);
    } else if (offer.kind == LootKind::Weapon) {
        unsigned count = 0;
        for (auto quantity : player.inventory) count += quantity;
        if (count >= ContractInventoryCapacity) return ContractResult::InventoryFull;
        ++player.inventory.at(offer.item - 1);
        ++player.weaponsFound;
    } else if ((offer.kind == LootKind::Shield || offer.kind == LootKind::ShieldGenerator) && offer.item) {
        player.loadout.shieldBuild = offer.item;
        player.shield = true;
        applyLoadout(player);
    } else if (offer.kind == LootKind::Energy || offer.kind == LootKind::Payload ||
        offer.kind == LootKind::Shield || offer.kind == LootKind::EnergyGenerator ||
        offer.kind == LootKind::ShieldGenerator) {
        auto& stacks = (offer.kind == LootKind::Energy || offer.kind == LootKind::EnergyGenerator) ? player.loadout.energyUpgrades :
            offer.kind == LootKind::Payload ? player.loadout.damageUpgrades : player.loadout.shieldUpgrades;
        if (stacks >= MaxRunUpgradeStacks) return ContractResult::InvalidReward;
        const unsigned gain = offer.kind == LootKind::EnergyGenerator ||
            offer.kind == LootKind::ShieldGenerator ? 2 : 1;
        stacks += static_cast<std::uint8_t>(std::min(gain,unsigned(MaxRunUpgradeStacks-stacks)));
        applyUpgrades(player);
    } else return ContractResult::InvalidReward;
    player.rewardClaimed = true;
    return ContractResult::Accepted;
}

void ContractRun::rollSalvage(std::vector<RemovedShipEquipment> records) {
    const float weaponChance = Property<float>::get("contracts.weaponSalvageChance", 0.12f);
    const float generatorChance = Property<float>::get("contracts.generatorSalvageChance", 0.15f);
    if (!std::isfinite(weaponChance) || weaponChance < 0 || weaponChance > 1 ||
        !std::isfinite(generatorChance) || generatorChance < 0 || generatorChance > 1)
        throw std::invalid_argument("Contract salvage chance must be a probability.");
    std::sort(records.begin(),records.end(),[](const auto& a, const auto& b) {
        return playerKey(a.actor) < playerKey(b.actor);
    });
    for (const auto& record : records) {
        for (const auto weapon : record.weapons)
            if (std::bernoulli_distribution(weaponChance)(m_lootRandom))
                m_salvage.push_back({LootKind::Weapon, weapon, 0});
        for (const auto shield : record.shields)
            if (std::bernoulli_distribution(generatorChance)(m_lootRandom))
                m_salvage.push_back({LootKind::ShieldGenerator, shield, 0});
        for (std::size_t i = 0; i < record.energyGenerators; ++i)
            if (std::bernoulli_distribution(generatorChance)(m_lootRandom))
                m_salvage.push_back({LootKind::EnergyGenerator, 0, 0});
    }
}

void ContractRun::offerLoot(PlayerState& player) {
    const ContractLoot cash{LootKind::Credits,0,m_reward +
        static_cast<std::uint32_t>(std::uniform_int_distribution<int>(0,2)(m_lootRandom))*50};
    std::vector<ContractLoot> pool{cash};
    if (player.loadout.damageUpgrades < MaxRunUpgradeStacks) pool.push_back({LootKind::Payload, 0, 0});
    if (player.loadout.shieldUpgrades < MaxRunUpgradeStacks) pool.push_back({LootKind::Shield, 0, 0});
    if (player.loadout.energyUpgrades < MaxRunUpgradeStacks) pool.push_back({LootKind::Energy, 0, 0});
    for (const auto& drop : m_salvage) {
        if (drop.kind == LootKind::Weapon &&
            std::accumulate(player.inventory.begin(), player.inventory.end(), 0u) >= ContractInventoryCapacity)
            continue;
        if ((drop.kind == LootKind::Energy || drop.kind == LootKind::EnergyGenerator) &&
            player.loadout.energyUpgrades == MaxRunUpgradeStacks) continue;
        if ((drop.kind == LootKind::Shield || drop.kind == LootKind::ShieldGenerator) && drop.item == 0 &&
            player.loadout.shieldUpgrades == MaxRunUpgradeStacks) continue;
        if (std::none_of(pool.begin(), pool.end(), [&](const auto& offer) {
                return offer.kind == drop.kind && offer.item == drop.item && offer.amount == drop.amount;
            })) pool.push_back(drop);
    }
    for (unsigned extra = 1; pool.size() < player.loot.size(); ++extra) {
        const auto amount = m_reward + 50 * extra;
        if (amount != cash.amount) pool.push_back({LootKind::Credits, 0, amount});
    }
    std::shuffle(pool.begin(), pool.end(), m_lootRandom);
    std::copy_n(pool.begin(), player.loot.size(), player.loot.begin());
    if (std::none_of(player.loot.begin(),player.loot.end(),[](const auto& item) {
            return item.kind == LootKind::Credits;
        })) player.loot.back() = cash;
    std::shuffle(player.loot.begin(),player.loot.end(),m_lootRandom);
    player.rewardWeapon = player.rewardUpgrade = 0;
    for (const auto& offer : player.loot) {
        if (offer.kind == LootKind::Weapon) player.rewardWeapon = offer.item;
        if (offer.kind == LootKind::Payload) player.rewardUpgrade = 1;
        if (offer.kind == LootKind::Shield && !offer.item) player.rewardUpgrade = 2;
    }
}

ContractResult ContractRun::upgrade(PlayerState& player, ContractActionKind kind) {
    auto& stacks = kind == ContractActionKind::UpgradeEnergy ? player.loadout.energyUpgrades :
        kind == ContractActionKind::UpgradePayload ? player.loadout.damageUpgrades : player.loadout.shieldUpgrades;
    if (stacks >= MaxRunUpgradeStacks) return ContractResult::InvalidReward;
    const std::uint32_t price = 75 + stacks * 25;
    if (player.credits < price) return ContractResult::InsufficientCredits;
    player.credits -= price;
    ++stacks;
    applyUpgrades(player);
    return ContractResult::Accepted;
}

void ContractRun::finishRewards() {
    if (std::any_of(m_players.begin(), m_players.end(),
            [this](const auto& entry) { return alive(entry.second) && !entry.second.rewardClaimed; }))
        return;
    advanceRevision();
    m_phase = m_route[m_currentNode].links ? ContractPhase::Route : ContractPhase::Complete;
    if (m_phase == ContractPhase::Complete) m_endTick = m_world.simulationTickIndex();
}

void ContractRun::startNewRun() {
    if (m_run == std::numeric_limits<std::uint32_t>::max())
        throw std::overflow_error("Contract run counter exhausted.");
    advanceRevision();
    clearCombat(true);
    const auto actors = createPlayers(m_world, m_players.size());
    std::size_t index = 0;
    for (auto& entry : m_players) {
        const auto sequence = entry.second.lastSequence;
        const bool protection = entry.second.protection;
        entry.second = PlayerState{actors[index++]};
        entry.second.lastSequence = sequence;
        entry.second.protection = protection;
        m_world.worldObject(entry.second.actor)->info().setInvulnerable(protection);
        refreshOffer(entry.second);
    }
    ++m_run;
    m_currentNode = 0;
    m_visitedNodes = 1;
    m_reward = 0;
    m_encounterThreat = 0;
    m_salvage.clear();
    m_world.god().drainSalvage();
    m_attacksCleared = m_enemiesDefeated = 0;
    m_basesVisited = 1;
    m_startTick = m_world.simulationTickIndex();
    m_endTick = 0;
    m_previousElapsedTicks = 0;
    generateRoute();
    m_phase = ContractPhase::Station;
    if (!tryCheckpoint()) m_players.begin()->second.result = ContractResult::CheckpointFailed;
}

void ContractRun::removePlayer(EntityId player) {
    auto* ship = m_world.worldObject(m_players.at(playerKey(player)).actor);
    if (ship) {
        m_world.god().scheduleRemoval(ship);
        m_world.god().remove();
    }
    m_players.erase(playerKey(player));
    for (auto& entry : m_players) {
        entry.second.ready = false;
    }
    update();
}
