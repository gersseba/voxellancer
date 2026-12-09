#include "weapon.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "utils/geometryhelper.h"

#include "voxel/specialvoxels/hardpointvoxel.h"

#include "equipment/hardpoint.h"
#include "equipment/weapons/projectile.h"
#include "world/world.h"
#include "world/worldlogic.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"


Weapon::Weapon(WeaponType type, const std::string& equipmentKey):
    Equipment(equipmentKey),
    m_type(type),
    m_cooldown(0.0f),
    m_cooldownTime(0.0f),
    m_hardpoint(nullptr)
{
}

Hardpoint* Weapon::hardpoint() {
    return m_hardpoint;
}

void Weapon::setHardpoint(Hardpoint* hardpoint) {
    m_hardpoint = hardpoint;
}

float Weapon::cooldownTime() const {
    return m_cooldownTime;
}

void Weapon::setCooldownTime(float cooldownTime) {
    m_cooldownTime = cooldownTime;
}

const Visuals& Weapon::visuals() const {
    return m_visuals;
}

void Weapon::setVisuals(const Visuals& visuals) {
    m_visuals = visuals;
}

const std::string Weapon::projectileName() const {
    return m_projectileName;
}

WeaponType Weapon::type() const {
    return m_type;
}

void Weapon::update(float deltaSec) {
    m_cooldown = std::max(m_cooldown - deltaSec, -deltaSec);
    m_age += deltaSec;
    m_sinceShot += deltaSec;
    if (m_sinceShot >= gear::ColdStartIdle) m_burstStart = -1;
}

void Weapon::setGear(float damageFactor, gear::Mod mod) {
    if (!std::isfinite(damageFactor) || damageFactor <= 0)
        throw std::invalid_argument("Weapon gear damage factor must be positive.");
    m_gearDamage = damageFactor;
    m_mod = mod;
}

bool Weapon::canFire() {
    m_shot = gear::ShotModifier();
    if (m_mod != gear::Mod::None) {
        gear::ShotState state;
        state.secondsSinceShot = m_sinceShot;
        state.burstSeconds = m_burstStart < 0 ? -1 : m_age - m_burstStart;
        if (m_hardpoint && m_hardpoint->components()) {
            const auto& components = *m_hardpoint->components();
            if (components.weaponEnergyCapacity() > 0)
                state.energyFraction = components.weaponEnergy() / components.weaponEnergyCapacity();
        }
        m_shot = gear::shotModifier(m_mod, state);
    }
    if (m_cooldown > 0) return false;
    if (!m_hardpoint || !m_hardpoint->components()) return true;
    const auto& components = *m_hardpoint->components();
    const float cost = (m_type == WeaponType::Gun ? components.effectiveGunEnergyCost(m_energyCost) : m_energyCost) *
        m_shot.energy;
    return components.weaponEnergyCapacity() == 0 ||
        components.weaponEnergy() + 0.00001f >= cost;
}

float Weapon::energyCost() const { return m_energyCost; }

void Weapon::setEnergyCost(float cost) {
    if (!std::isfinite(cost) || cost < 0)
        throw std::invalid_argument("Weapon energy cost must be finite and nonnegative.");
    m_energyCost = cost;
}

void Weapon::onFired() {
    WorldObject* owner = m_hardpoint && m_hardpoint->components()
        ? m_hardpoint->components()->worldObject()
        : nullptr;
    World* world = owner ? owner->world() : nullptr;
    if (owner) {
        auto& components = owner->components();
        const float cost = (m_type == WeaponType::Gun ? components.effectiveGunEnergyCost(m_energyCost) : m_energyCost) *
            m_shot.energy;
        if (!components.consumeWeaponEnergy(cost))
            throw std::logic_error("Weapon fired without its required energy.");
    }
    m_cooldown += cooldownTime() * m_shot.cooldown;
    m_sinceShot = 0;
    if (m_burstStart < 0) m_burstStart = m_age;
    const std::uint32_t seed = static_cast<std::uint32_t>(++m_shotCount) * 0x9e3779b9U ^
        (m_hardpoint && m_hardpoint->voxel() ? static_cast<std::uint32_t>(m_hardpoint->voxel()->cell().x * 73856093 ^
            m_hardpoint->voxel()->cell().y * 19349663 ^ m_hardpoint->voxel()->cell().z * 83492791) : 0u);
    if (m_mod == gear::Mod::Redline && owner) {
        auto& components = owner->components();
        const float capacity = components.weaponEnergyCapacity();
        if (capacity > 0 && components.weaponEnergy() <= capacity * gear::RedlineEmptyFraction &&
            gear::roll(seed) < gear::RedlineBreakChance)
            components.breakEnergyCore(seed);
    }
    if (world != nullptr && m_hardpoint->voxel() != nullptr) {
        world->worldLogic().recordWeaponFired(
            owner,
            m_hardpoint->group(),
            m_hardpoint->voxel()->cell());
    }
}

void Weapon::onProjectileNameChanged() {

}

void Weapon::setProjectileName(const std::string& name) {
    m_projectileName = name;
    onProjectileNameChanged();
}
