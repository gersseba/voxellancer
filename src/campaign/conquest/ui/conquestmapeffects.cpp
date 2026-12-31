#include "conquestmapeffects.h"

#include <stdexcept>

#include "settings/settingsstore.h"

namespace conquest {

MapEffectSettings::MapEffectSettings() {
    m_names = {{"Sun flares", "Sun sparks"}};
    m_fields[SunFlares] = {
        {"FLARES AT ONCE", 0, 12, 5, true, "flareCount"},
        {"WAIT MIN SECONDS", 0.05f, 10, 0.4f, false, "flareIntervalMin"},
        {"WAIT MAX SECONDS", 0.05f, 20, 1.6f, false, "flareIntervalMax"},
        {"DURATION SECONDS", 0.5f, 8, 2.6f, false, "flareDuration"},
        {"ARC SPAN DEGREES", 5, 180, 30, false, "flareSpan"},
        {"REACH % OF CORONA", 5, 100, 55, false, "flareReach"},
        {"PARTICLE SIZE", 0.3f, 10, 3.4f, false, "flareSize"},
        {"TRAIL % OF ARC", 10, 100, 55, false, "flareTrail"},
        {"ARC DETAIL", 8, 96, 48, true, "flareDetail"}
    };
    m_fields[SunSparks] = {
        {"SPARKS PER SECOND", 0, 60, 20, false, "sparkRate"},
        {"PARTICLE SIZE", 0.3f, 10, 2.4f, false, "sparkSize"},
        {"SPEED", 5, 200, 75, false, "sparkSpeed"},
        {"LIFETIME SECONDS", 0.2f, 5, 1.4f, false, "sparkLife"}
    };
    for (std::size_t group = 0; group < GroupCount; ++group)
        for (const auto& field : m_fields[group]) m_values[group].push_back(field.initial);
}

const std::string& MapEffectSettings::name(std::size_t group) const { return m_names.at(group); }

const std::vector<MapEffectSettings::Field>& MapEffectSettings::fields(std::size_t group) const {
    return m_fields.at(group);
}

float MapEffectSettings::value(std::size_t group, std::size_t field) const {
    return m_values.at(group).at(field);
}

void MapEffectSettings::set(std::size_t group, std::size_t index, float value) {
    m_fields.at(group).at(index).validate(value);
    m_values.at(group).at(index) = value;
}

void MapEffectSettings::reset(std::size_t group) {
    for (std::size_t i = 0; i < fields(group).size(); ++i) set(group, i, fields(group)[i].initial);
}

std::string MapEffectSettings::key(std::size_t group) {
    if (group == SunFlares) return "sunflares";
    if (group == SunSparks) return "sunsparks";
    throw std::out_of_range("Unknown map effect group.");
}

void MapEffectSettings::restore(const SettingsStore& settings) {
    auto restored = *this;
    for (std::size_t group = 0; group < GroupCount; ++group) {
        const auto& saved = settings.group("mapeffects_" + key(group));
        for (std::size_t field = 0; field < fields(group).size(); ++field) {
            const auto value = saved.find(fields(group)[field].property);
            if (value != saved.end()) restored.set(group, field, SettingsStore::number(value->second));
        }
    }
    m_values = std::move(restored.m_values);
}

void MapEffectSettings::persist(SettingsStore& settings, std::size_t group) const {
    SettingsStore::Values values;
    for (std::size_t field = 0; field < fields(group).size(); ++field)
        values[fields(group)[field].property] = SettingsStore::number(value(group, field));
    settings.save({{"mapeffects_" + key(group), std::move(values)}});
}

}
