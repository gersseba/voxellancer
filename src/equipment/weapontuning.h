#pragma once

#include <string>
#include <vector>
#include "settings/configurationfield.h"

class World;
class SettingsStore;

class WeaponTuning {
public:
    using Field = ConfigurationField;
    explicit WeaponTuning(const std::string& weapon);
    const std::vector<Field>& fields() const { return m_fields; }
    // For a splash gun the damage field reads as the damage at the impact centre (the share of the total
    // that reaches the centre voxel); the total itself is kept when the radius changes.
    float value(std::size_t index) const;
    float totalDamage() const { return m_values.at(5); }
    bool splash() const { return m_splash; }
    void set(std::size_t index, float value);
    void reset();
    void refresh(World& world) const;
    void restore(const SettingsStore& settings);
    void persist(SettingsStore& settings) const;

private:
    std::string m_weapon, m_projectile;
    bool m_splash = false;
    float centerShare() const;
    std::vector<Field> m_fields;
    std::vector<float> m_values;
};
