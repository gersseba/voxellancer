#pragma once

#include <string>


class Gun;
class Weapon;

/**
 * Loads a Gun from the property-prefix of its equipment key
 */
class WeaponBuilder {
public:
    WeaponBuilder(const std::string& name);

    Weapon* build();

    Gun* buildGun();


protected:
    const std::string& m_name;
};

