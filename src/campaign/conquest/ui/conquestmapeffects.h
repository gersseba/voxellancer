#pragma once

#include <array>
#include <string>
#include <vector>

#include "settings/configurationfield.h"

class SettingsStore;

namespace conquest {

/**
 * The tunable variables of the campaign map's cosmetic effects, edited live in the developer menu (F3, MAP).
 * Like CombatEffectSettings each group is a list of slider fields with a default, a range and a saved value.
 */
class MapEffectSettings {
public:
    static constexpr std::size_t SunFlares = 0, SunSparks = 1, Lightning = 2, GroupCount = 3;
    enum FlareField { FlareCount, FlareIntervalMin, FlareIntervalMax, FlareDuration, FlareSpan, FlareReach,
        FlareSize, FlareTrail, FlareDetail };
    enum SparkField { SparkRate, SparkSize, SparkSpeed, SparkLife };
    enum LightningField { LightningRate, LightningBrightness, LightningSize };
    using Field = ConfigurationField;

    MapEffectSettings();
    const std::string& name(std::size_t group) const;
    const std::vector<Field>& fields(std::size_t group) const;
    float value(std::size_t group, std::size_t field) const;
    void set(std::size_t group, std::size_t field, float value);
    void reset(std::size_t group);
    // Reads every saved group; nothing changes if a saved value is invalid.
    void restore(const SettingsStore& settings);
    void persist(SettingsStore& settings, std::size_t group) const;
    static std::string key(std::size_t group);

private:
    std::array<std::string, GroupCount> m_names;
    std::array<std::vector<Field>, GroupCount> m_fields;
    std::array<std::vector<float>, GroupCount> m_values;
};

}
