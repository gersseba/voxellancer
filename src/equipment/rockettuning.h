#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "settings/configurationfield.h"

class SettingsStore;

// The developer tuning of one rocket type, like WeaponTuning is for a gun: live values for the
// warhead, flight, homing, cooldown and price. refresh() applies them to the rocket catalog, so the next
// launch (and the conquest price lists) use them; rockets::resetTuning() drops them again.
class RocketTuning {
public:
    using Field = ConfigurationField;
    explicit RocketTuning(std::uint8_t rocket);
    const std::vector<Field>& fields() const { return m_fields; }
    const std::string& name() const;
    float value(std::size_t index) const { return m_values.at(index); }
    void set(std::size_t index, float value);
    void reset();
    void refresh() const;
    void restore(const SettingsStore& settings);
    void persist(SettingsStore& settings) const;

private:
    std::uint8_t m_rocket;
    std::string m_group;
    std::vector<Field> m_fields;
    std::vector<float> m_values;
};
