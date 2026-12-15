#include "weaponbuilder.h"

#include <string>

#include <glow/logging.h>

#include "equipment/weapon.h"
#include "equipment/weapons/gun.h"

#include "property/property.h"


WeaponBuilder::WeaponBuilder(const std::string& name):
    m_name(name)
{
}

Weapon* WeaponBuilder::build() {
    return buildGun();
}

Gun* WeaponBuilder::buildGun() {
    Gun* gun = new Gun(m_name);

    std::string bulletName = Property<std::string>(m_name + ".general.bullet");

    gun->setBulletSpeed(Property<float>(bulletName + ".general.speed"));
    gun->setVisuals(Visuals::fromProperties(m_name + ".visuals"));
    gun->setFireSound(SoundProperties::fromProperties(m_name + ".sound"));
    gun->setCooldownTime(Property<float>(m_name + ".general.cooldownTime"));
    gun->setEnergyCost(Property<float>(m_name + ".general.energyCost", 0));
    gun->setProjectileName(bulletName);

    return gun;
}
