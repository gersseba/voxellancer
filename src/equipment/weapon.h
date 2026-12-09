#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "display/rendering/visuals.h"

#include "equipment.h"
#include "gear.h"

class Sound;
class Hardpoint;
class Projectile;
class WorldObject;
class SoundProperties;

enum class WeaponType {
    Gun,
    RocketLauncher
};

/**
 * Weapon to be mounted to a Hardpoint
 */
class Weapon: public Equipment {
public:
    Weapon(WeaponType type, const std::string& equipmentKey);

    Hardpoint* hardpoint();
    void setHardpoint(Hardpoint* hardpoint);

    float cooldownTime() const;
    void setCooldownTime(float cooldownTime);
    float energyCost() const;
    void setEnergyCost(float cost);
    // Upgrade tier damage factor and the mod that shapes every shot.
    void setGear(float damageFactor, gear::Mod mod);
    gear::Mod mod() const { return m_mod; }

    const Visuals& visuals() const;
    void setVisuals(const Visuals& visuals);

    const std::string projectileName() const;
    void setProjectileName(const std::string& name);

    WeaponType type() const;

    virtual void update(float deltaSec);

    bool canFire();
    void onFired();


protected:
    Hardpoint* m_hardpoint;
    WeaponType m_type;

    float m_cooldown;
    float m_cooldownTime;
    float m_energyCost = 0;
    float m_gearDamage = 1;
    gear::Mod m_mod = gear::Mod::None;
    // What the mod does to the shot that canFire() last approved.
    gear::ShotModifier m_shot;
    float m_age = 0, m_sinceShot = 1e9f, m_burstStart = -1;
    std::uint32_t m_shotCount = 0;
    Visuals m_visuals;
    std::string m_projectileName;

    virtual void onProjectileNameChanged();
};

