#include "worldobjectcomponents.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <stdexcept>

#include "equipment/engineslot.h"
#include "equipment/gear.h"
#include "equipment/engine.h"
#include "equipment/hardpoint.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/weapon.h"
#include "equipment/weapons/gun.h"
#include "equipment/weapons/rocket.h"
#include "equipment/rocketcatalog.h"
#include "resource/worldobjectbuilder.h"
#include "world/god.h"
#include "voxel/voxelclusterbounds.h"
#include "physics/physics.h"
#include "voxel/specialvoxels/crewvoxel.h"
#include "voxel/specialvoxels/engineslotvoxel.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "utils/cellorder.h"
#include "worldobject/helper/componentsinfo.h"
#include "worldobject/helper/hardpointaimhelper.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectinfo.h"
#include "world/world.h"
#include "world/worldlogic.h"
#include "voxel/voxel.h"


namespace {
    // What is left of the energy regeneration without engineers, and of the turn rate without a navigator.
    constexpr float EnergyWithoutEngineers = 0.5f;
    constexpr float TurnWithoutNavigator = 0.6f;
}

WorldObjectComponents::WorldObjectComponents(WorldObject* worldObject):
    m_worldObject(worldObject),
    m_componentsInfo(new ComponentsInfo(this))
{
}

WorldObjectComponents::~WorldObjectComponents() = default;

WorldObject* WorldObjectComponents::worldObject() {
    return m_worldObject;
}

const WorldObject* WorldObjectComponents::worldObject() const {
    return m_worldObject;
}

void WorldObjectComponents::addEngineSlot(std::shared_ptr<EngineSlot> engineSlot) {
    m_engineSlots.push_back(engineSlot);
    engineSlot->addObserver(this);
}

void WorldObjectComponents::removeEngineSlot(EngineSlot* engineSlot) {
    m_engineSlots.remove_if([&](std::shared_ptr<EngineSlot> slot) { return slot.get() == engineSlot; });
    engineSlot->removeObserver(this);
    notifyObservers();
}

std::list<std::shared_ptr<EngineSlot>>& WorldObjectComponents::engineSlots() {
    return m_engineSlots;
}

void WorldObjectComponents::setHandling(const ShipHandling& handling, std::size_t engineSlots) {
    m_handling = handling;
    m_handlingEngineSlots = engineSlots;
    // The hull's acceleration and top speed fix its drag.
    if (handling.defined() && m_worldObject)
        m_worldObject->physics().setDirectionalDampening(Property<float>::unnamed(handling.directionalDampening()));
}

EnginePower WorldObjectComponents::enginePower() const {
    EnginePower accumulated;
    for (std::shared_ptr<EngineSlot> engineSlot : m_engineSlots) {
        if (engineSlot->engine()) {
            accumulated += engineSlot->engine()->power();
        }
    }
    return accumulated;
}

Acceleration WorldObjectComponents::currentAcceleration() const {
    Acceleration accumulated;
    for (std::shared_ptr<EngineSlot> engineSlot : m_engineSlots) {
        if (engineSlot->engine()) {
            accumulated += engineSlot->engine()->currentAcceleration();
        }
    }
    return accumulated;

}

const EngineState& WorldObjectComponents::engineState() const {
    return m_engineState;
}

void WorldObjectComponents::setEngineState(const EngineState& engineState) {
    // Nobody is at the helm without a captain, and scrambled engines do not answer: the ship drifts.
    m_engineState = hasCaptain() && !enginesScrambled() ? engineState : EngineState();

    for (std::shared_ptr<EngineSlot> engineSlot : m_engineSlots) {
        if (engineSlot->engine()) {
            engineSlot->engine()->setState(m_engineState);
        }
    }
}

void WorldObjectComponents::addHardpoint(std::shared_ptr<Hardpoint> hardpoint) {
    m_hardpoints.push_back(hardpoint);
    hardpoint->addObserver(this);
}

void WorldObjectComponents::removeHardpoint(Hardpoint* hardpoint) {
    m_lostGun = m_lostGun || hardpoint->weapon();
    m_hardpoints.remove_if([&](std::shared_ptr<Hardpoint> hp) { return hp.get() == hardpoint; });
    hardpoint->removeObserver(this);
    notifyObservers();
}

std::list<std::shared_ptr<Hardpoint>>& WorldObjectComponents::hardpoints() {
    return m_hardpoints;
}

void WorldObjectComponents::fireAtPoint(const glm::vec3& point, bool checkFriendlyFire) {
    fireGuns(point, nullptr, checkFriendlyFire);
}

void WorldObjectComponents::fireGunsAtCrosshair(const glm::vec3& point, bool checkFriendlyFire) {
    fireGuns(point, nullptr, checkFriendlyFire, true);
}

void WorldObjectComponents::fireGunsWithLead(WorldObject& target, bool checkFriendlyFire,
    const std::optional<glm::ivec3>& cell) {
    if (&target != m_worldObject && target.info().canLockOn())
        fireGuns(glm::vec3(0), &target, checkFriendlyFire, false, cell);
}

void WorldObjectComponents::fireGuns(const glm::vec3& point, WorldObject* leadTarget,
    bool checkFriendlyFire, bool compensateVelocity, const std::optional<glm::ivec3>& leadCell) {
    if (m_hardpoints.empty()) return;
    // Rotate after spending, not empty attempts, so recharge timing cannot starve the same mount.
    const float energyBefore = m_weaponEnergy;
    auto next = std::next(m_hardpoints.begin(), m_fireOffset % m_hardpoints.size());
    for (std::size_t i = 0; i < m_hardpoints.size(); ++i) {
        const auto hardpoint = *next;
        if (++next == m_hardpoints.end()) next = m_hardpoints.begin();
        if (hardpoint->weapon()) {
            Gun& gun = dynamic_cast<Gun&>(*hardpoint->weapon().get());
            if (leadTarget) {
                HardpointAimHelper aim(hardpoint.get(), leadTarget, true, true, leadCell);
                if (aim.isHittable()) gun.fireAtPoint(aim.point(), checkFriendlyFire);
            } else if (compensateVelocity) {
                const auto aim = HardpointAimHelper::interceptPoint(
                    hardpoint->voxel()->position(), point,
                    -m_worldObject->physics().speed().directional(), gun.bulletSpeed(),
                    std::numeric_limits<float>::infinity(), std::numeric_limits<float>::infinity(),
                    gun.bulletSpawnOffset());
                gun.fireAtPoint(aim ? *aim : point, checkFriendlyFire);
            } else {
                gun.fireAtPoint(point, checkFriendlyFire);
            }
        }
    }
    if (m_weaponEnergy < energyBefore) m_fireOffset = (m_fireOffset+1) % m_hardpoints.size();
}

void WorldObjectComponents::configureWeaponEnergy(float capacity, float regeneration, float delay) {
    if (!std::isfinite(capacity) || !std::isfinite(regeneration) || !std::isfinite(delay) ||
        capacity < 0 || regeneration < 0 || delay < 0 ||
        (capacity > 0 ? regeneration <= 0 : regeneration != 0 || delay != 0))
        throw std::invalid_argument("Invalid weapon energy configuration.");
    m_weaponEnergyCapacity = capacity;
    m_weaponEnergyRegeneration = regeneration;
    m_weaponEnergyDelay = delay;
    m_fireOffset = 0;
    refillWeaponEnergy();
}

void WorldObjectComponents::setReactorMod(gear::Mod mod, std::uint32_t seed) {
    m_reactorRisk = gear::reactorModifier(mod);
    m_reactorSeed = seed;
}

void WorldObjectComponents::breakEnergyCore(std::uint32_t seed) {
    if (m_energyGenerators.empty() || !m_worldObject || !m_worldObject->world()) return;
    Voxel* core = m_energyGenerators[seed % m_energyGenerators.size()];
    m_worldObject->world()->worldLogic().queueVoxelDestruction(m_worldObject, core->cell());
}

float WorldObjectComponents::weaponEnergy() const { return m_weaponEnergy; }
float WorldObjectComponents::weaponEnergyCapacity() const {
    return m_weaponEnergyCapacity * energyGeneratorFraction();
}
float WorldObjectComponents::weaponEnergyRegeneration() const {
    return m_weaponEnergyRegeneration * m_energyRegenerationMultiplier * energyGeneratorFraction() *
        glm::mix(EnergyWithoutEngineers, 1.0f, crewFraction(CrewRole::Engineer));
}

void WorldObjectComponents::setWeaponEnergyUpgradeBonuses(float regenerationMultiplier, float shieldedDiscount) {
    if (!std::isfinite(regenerationMultiplier) || regenerationMultiplier < 1 ||
        !std::isfinite(shieldedDiscount) || shieldedDiscount < 0 || shieldedDiscount >= 1)
        throw std::invalid_argument("Invalid weapon energy upgrade bonus.");
    m_energyRegenerationMultiplier = regenerationMultiplier;
    m_shieldedEnergyDiscount = shieldedDiscount;
}

float WorldObjectComponents::effectiveGunEnergyCost(float amount) const {
    if (m_shieldedEnergyDiscount == 0) return amount;
    float hp = 0, capacity = 0;
    for (const auto& slot : m_shieldSlots) if (const auto shield = slot->shield()) {
        hp += shield->hp();
        capacity += shield->maxHP();
    }
    return capacity > 0 && hp >= 0.9f * capacity ? amount * (1 - m_shieldedEnergyDiscount) : amount;
}
float WorldObjectComponents::weaponEnergyRechargeRemaining() const { return m_weaponEnergyRechargeRemaining; }

bool WorldObjectComponents::consumeWeaponEnergy(float amount) {
    if (!std::isfinite(amount) || amount < 0)
        throw std::invalid_argument("Weapon energy cost must be finite and nonnegative.");
    if (!hasFiniteWeaponEnergy() || amount == 0) return true;
    if (amount > m_weaponEnergy + 0.00001f) return false;
    m_weaponEnergy = std::max(0.0f, m_weaponEnergy - amount);
    m_weaponEnergyRechargeRemaining = m_weaponEnergyDelay;
    return true;
}

bool WorldObjectComponents::canShuntShield() const {
    return std::any_of(m_shieldSlots.begin(), m_shieldSlots.end(), [](const std::shared_ptr<ShieldSlot>& slot) {
        return slot && slot->shield() && !slot->shield()->depleted();
    });
}

bool WorldObjectComponents::shuntShield(float energy) {
    if (!canShuntShield()) return false;
    compensateDamage(energy * gear::ShuntShieldPerEnergy);
    return true;
}

void WorldObjectComponents::drainWeaponEnergy(float amount) {
    m_weaponEnergy = std::max(0.0f, m_weaponEnergy - amount);
}

void WorldObjectComponents::scrambleEngines(float disruption) {
    if (m_scrambled > 0 || m_scrambleImmunity > 0 || disruption <= 0) return;
    m_scrambled = gear::scrambleSeconds(disruption, m_worldObject->voxelCount());
    setEngineState(EngineState());
}

std::optional<glm::ivec3> WorldObjectComponents::nearestModule(gear::Mod seeker, const glm::vec3& from) const {
    const glm::vec3 local = m_worldObject->transform().inverseApplyTo(from);
    std::optional<glm::ivec3> nearest;
    float best = 0;
    const auto consider = [&](const glm::ivec3& cell) {
        const glm::vec3 offset = glm::vec3(cell) - local;
        const float distance = glm::dot(offset, offset);
        if (nearest && (distance > best || (distance == best && !cellLess(cell, *nearest)))) return;
        nearest = cell;
        best = distance;
    };
    switch (seeker) {
    case gear::Mod::GunSeeker:
        for (const auto& hardpoint : m_hardpoints) if (hardpoint->weapon()) consider(hardpoint->voxel()->cell());
        break;
    case gear::Mod::ReactorSeeker: for (const auto* voxel : m_energyGenerators) consider(voxel->cell()); break;
    case gear::Mod::ShieldSeeker: for (const auto* voxel : m_shieldGenerators) consider(voxel->cell()); break;
    case gear::Mod::DriveSeeker: for (const auto& slot : m_engineSlots) consider(slot->voxel()->cell()); break;
    default: break;
    }
    return nearest;
}

void WorldObjectComponents::refillWeaponEnergy() {
    m_weaponEnergy = weaponEnergyCapacity();
    m_weaponEnergyRechargeRemaining = 0;
}

namespace {
    void spawnBayRocket(WorldObject& owner, const rockets::Type& base, unsigned launcherMk, gear::Mod mod,
        WorldObject* target) {
        // The launcher Mk scales damage, range and homing of every rocket it fires.
        rockets::Type type = base;
        type.damage *= gear::rocketDamage(launcherMk) * (gear::seeksModule(mod) ? gear::SeekerDamage : 1.0f);
        type.range *= gear::rocketRange(launcherMk);
        type.turnRate *= gear::rocketHoming(launcherMk);
        type.seekerCone *= gear::rocketHoming(launcherMk);
        World* world = owner.world();
        if (!world) return;
        Rocket* rocket = WorldObjectBuilder(type.projectile, *world).buildRocket();
        const glm::quat orientation = owner.transform().orientation();
        const glm::vec3 forward = orientation * glm::vec3(0, 0, -1);
        const float shipLength = owner.bounds().minimalGridAABB().extent(ZAxis) * owner.transform().scale();
        const float rocketLength = rocket->bounds().minimalGridAABB().extent(ZAxis) * rocket->transform().scale();
        rocket->transform().setOrientation(orientation);
        rocket->transform().setPosition(owner.transform().position() + forward * (shipLength * 0.5f + rocketLength));
        rocket->setCreator(&owner);
        rocket->mod = mod;
        if (gear::disrupts(mod)) rocket->disruption = gear::disruption(type.damage);
        rocket->setWarheadDamage(type.damage);
        rocket->setSplashRadius(type.blast);
        const float authoredTurn = rockets::defaults(static_cast<std::uint8_t>(&base - &rockets::type(0))).turnRate;
        if (authoredTurn > 0 && type.turnRate != authoredTurn) {
            for (const auto& slot : rocket->components().engineSlots()) {
                if (!slot->engine()) continue;
                auto power = slot->engine()->power();
                power.setAngular(power.angular() * (type.turnRate / authoredTurn));
                slot->engine()->setPower(power);
            }
        }
        rocket->setLifetime(type.range / type.speed);
        Speed launch = owner.physics().speed();
        launch.setDirectional(launch.directional() + glm::vec3(0, 0, -type.speed));
        rocket->physics().setSpeed(launch);
        if (rockets::homing(type) && target) {
            const glm::vec3 toTarget = target->transform().position() - owner.transform().position();
            const float distance = glm::length(toTarget);
            const float angle = distance > 0 ? glm::degrees(std::acos(glm::clamp(glm::dot(forward, toTarget / distance), -1.0f, 1.0f))) : 0.0f;
            if (angle <= type.seekerCone && distance <= type.range) rocket->setTarget(target);
        }
        world->god().scheduleSpawn(rocket);
    }
}

bool WorldObjectComponents::launchRocket(WorldObject* target) {
    if (!m_rocketBay.ready() || m_rocketBay.next() < 0) return false;
    const auto id = m_rocketBay.launch();
    if (id == rockets::TypeCount) return false;
    spawnBayRocket(*m_worldObject, rockets::type(id), m_rocketBay.launcherMk(), m_rocketBay.mod(), target);
    return true;
}

bool WorldObjectComponents::launchRocketAi(WorldObject* target, float accuracy) {
    if (!target || m_rocketBay.next() < 0 || !m_rocketBay.ready()) return false;
    rockets::Situation situation;
    const glm::vec3 toTarget = target->transform().position() - m_worldObject->transform().position();
    situation.distance = glm::length(toTarget);
    const glm::vec3 forward = m_worldObject->transform().orientation() * glm::vec3(0, 0, -1);
    situation.angle = situation.distance > 0 ?
        glm::degrees(std::acos(glm::clamp(glm::dot(forward, toTarget / situation.distance), -1.0f, 1.0f))) : 0.0f;
    situation.targetRadius = target->bounds().minimalGridAABB().extent(ZAxis) * target->transform().scale() * 0.5f;
    const float noise = gear::roll(m_reactorSeed + 40503u * ++m_rocketShots) * 2.0f - 1.0f;
    if (rockets::choose(m_rocketBay, situation, accuracy, noise) < 0) return false;
    return launchRocket(target);
}

void WorldObjectComponents::addShieldSlot(std::shared_ptr<ShieldSlot>& shieldSlot) {
    m_shieldSlots.push_back(shieldSlot);
    notifyObservers();
}

std::list<std::shared_ptr<ShieldSlot>>& WorldObjectComponents::shieldSlots() {
    return m_shieldSlots;
}

void WorldObjectComponents::addShieldGenerator(Voxel* voxel) {
    if (!voxel || std::find(m_shieldGenerators.begin(), m_shieldGenerators.end(), voxel) != m_shieldGenerators.end())
        throw std::invalid_argument("Invalid or duplicate shield generator.");
    m_shieldGenerators.push_back(voxel);
    ++m_totalShieldGenerators;
}

void WorldObjectComponents::removeShieldGenerator(Voxel* voxel) {
    const auto found = std::find(m_shieldGenerators.begin(), m_shieldGenerators.end(), voxel);
    if (found == m_shieldGenerators.end())
        throw std::logic_error("Shield generator is not registered.");
    m_shieldGenerators.erase(found);
    for (const auto& slot : m_shieldSlots)
        if (slot->shield()) slot->shield()->setCapacityFraction(shieldGeneratorFraction());
}

float WorldObjectComponents::shieldGeneratorFraction() const {
    return m_totalShieldGenerators ? static_cast<float>(m_shieldGenerators.size()) /
        static_cast<float>(m_totalShieldGenerators) : 1.0f;
}

const std::vector<Voxel*>& WorldObjectComponents::shieldGenerators() const {
    return m_shieldGenerators;
}

std::size_t WorldObjectComponents::cargoVoxels() const { return m_cargo.size(); }

void WorldObjectComponents::addCargo(Voxel* voxel) {
    if (voxel && std::find(m_cargo.begin(), m_cargo.end(), voxel) == m_cargo.end()) m_cargo.push_back(voxel);
}

void WorldObjectComponents::removeCargo(Voxel* voxel) {
    m_cargo.erase(std::remove(m_cargo.begin(), m_cargo.end(), voxel), m_cargo.end());
}

void WorldObjectComponents::addCrew(CrewRole role, CrewVoxel* voxel) {
    m_crew[static_cast<std::size_t>(role)].push_back(voxel);
    ++m_crewPosts[static_cast<std::size_t>(role)];
    if (role == CrewRole::Gunner) m_startedWithGunners = true;
}

void WorldObjectComponents::removeEmptyStation(CrewVoxel* station) {
    if (station->station() >= 0 && station->station() < 32) m_emptyStations |= 1u << station->station();
    m_worldObject->removeVoxel(station);
    m_startedWithGunners = crew(CrewRole::Gunner) > 0;
}

std::uint32_t WorldObjectComponents::stationBits() const {
    std::uint32_t bits = 0;
    for (const auto& stations : m_crew)
        for (const auto* station : stations)
            if (station->station() >= 0 && station->station() < 32) bits |= 1u << station->station();
    return bits;
}

void WorldObjectComponents::removeCrew(CrewRole role, CrewVoxel* voxel) {
    auto& stations = m_crew[static_cast<std::size_t>(role)];
    const auto found = std::find(stations.begin(), stations.end(), voxel);
    if (found == stations.end()) throw std::logic_error("Crew station is not registered.");
    stations.erase(found);
    if (role == CrewRole::Captain && !hasCaptain()) setEngineState(EngineState());
    if (role == CrewRole::Navigator && stations.empty()) m_handling.turnRate *= TurnWithoutNavigator;
    if (role == CrewRole::Engineer)
        for (const auto& slot : m_shieldSlots)
            if (slot->shield()) slot->shield()->setRegenerationFactor(crewFraction(CrewRole::Engineer));
}

float WorldObjectComponents::crewFraction(CrewRole role) const {
    return crewPosts(role) ? static_cast<float>(crew(role)) / static_cast<float>(crewPosts(role)) : 1.0f;
}

bool WorldObjectComponents::lostAllGuns() const {
    return m_lostGun && std::none_of(m_hardpoints.begin(), m_hardpoints.end(),
        [](const std::shared_ptr<Hardpoint>& hardpoint) { return hardpoint->weapon() != nullptr; });
}

void WorldObjectComponents::addEnergyGenerator(Voxel* voxel) {
    if (!voxel || std::find(m_energyGenerators.begin(), m_energyGenerators.end(), voxel) != m_energyGenerators.end())
        throw std::invalid_argument("Invalid or duplicate energy generator.");
    m_energyGenerators.push_back(voxel);
    ++m_totalEnergyGenerators;
}

void WorldObjectComponents::removeEnergyGenerator(Voxel* voxel) {
    const auto found = std::find(m_energyGenerators.begin(), m_energyGenerators.end(), voxel);
    if (found == m_energyGenerators.end())
        throw std::logic_error("Energy generator is not registered.");
    m_energyGenerators.erase(found);
    m_weaponEnergy = std::min(m_weaponEnergy, weaponEnergyCapacity());
}

float WorldObjectComponents::energyGeneratorFraction() const {
    return m_totalEnergyGenerators ? static_cast<float>(m_energyGenerators.size()) /
        static_cast<float>(m_totalEnergyGenerators) : 1.0f;
}

const std::vector<Voxel*>& WorldObjectComponents::energyGenerators() const {
    return m_energyGenerators;
}

float WorldObjectComponents::compensateDamage(float damage) {
    for (std::shared_ptr<ShieldSlot>& shieldSlot : m_shieldSlots) {
        std::shared_ptr<Shield>& shield = shieldSlot->shield();
        if (!shield) {
            continue;
        }

        damage = shield->compensate(damage);
        if (damage == 0) {
            break;
        }
    }

    return damage;
}

void WorldObjectComponents::noteShipHit(float tickDuration) {
    if (m_reactorRisk.hitDrain > 0)
        m_weaponEnergy = std::max(0.0f, m_weaponEnergy - m_reactorRisk.hitDrain * weaponEnergyCapacity());
    for (const auto& slot : m_shieldSlots)
        if (slot && slot->shield()) slot->shield()->noteShipHit(tickDuration);
}

void WorldObjectComponents::update(float deltaSec) {
    m_rocketBay.update(deltaSec);
    m_scrambleImmunity = std::max(0.0f, m_scrambleImmunity - deltaSec);
    if (m_scrambled > 0) {
        m_scrambled = std::max(0.0f, m_scrambled - deltaSec);
        if (m_scrambled == 0) m_scrambleImmunity = gear::ScrambleImmunity;
    }
    if (m_reactorRisk.blackoutChancePerSecond > 0) {
        if (m_blackoutRemaining > 0) {
            m_blackoutRemaining = std::max(0.0f, m_blackoutRemaining - deltaSec);
            m_weaponEnergyRechargeRemaining = std::max(m_weaponEnergyRechargeRemaining, deltaSec);
        } else if (m_weaponEnergy < weaponEnergyCapacity() * 0.999f) {
            // Only a reactor under load can fail.
            m_fightSeconds += deltaSec;
            if (gear::roll(m_reactorSeed + 7919u * ++m_reactorRolls) < m_reactorRisk.blackoutChancePerSecond * deltaSec)
                m_blackoutRemaining = m_reactorRisk.blackoutSeconds;
        }
    }
    const float blocked = std::min(deltaSec, m_weaponEnergyRechargeRemaining);
    m_weaponEnergyRechargeRemaining -= blocked;
    m_weaponEnergy = std::min(weaponEnergyCapacity(),
        m_weaponEnergy + (deltaSec-blocked)*weaponEnergyRegeneration());
    for (std::shared_ptr<Hardpoint>& hardpoint : m_hardpoints) {
        hardpoint->update(deltaSec);
    }

    for (std::shared_ptr<EngineSlot>& engineSlot : m_engineSlots) {
        engineSlot->update(deltaSec);
    }

    for (std::shared_ptr<ShieldSlot>& shieldSlot : m_shieldSlots) {
        shieldSlot->update(deltaSec);
    }
}

const ComponentsInfo& WorldObjectComponents::componentsInfo() const {
    return *m_componentsInfo;
}

void WorldObjectComponents::updateObserver() {
    notifyObservers();
}

