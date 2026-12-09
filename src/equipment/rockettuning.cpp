#include "rockettuning.h"

#include "equipment/rocketcatalog.h"
#include "settings/settingsstore.h"

RocketTuning::RocketTuning(std::uint8_t rocket):
    m_rocket(rocket),
    m_group(std::string("rocket_") + rockets::defaults(rocket).key)
{
    const auto& r = rockets::defaults(rocket);
    const auto add = [&](const char* label, const char* key, float minimum, float maximum, float initial, bool integer = false) {
        m_fields.push_back({label, minimum, maximum, initial, integer, key});
        m_values.push_back(initial);
    };
    add("WARHEAD DAMAGE", "damage", 1, 10000, r.damage);
    add("RANGE U", "range", 50, 3000, r.range);
    add("VELOCITY U/S", "speed", 20, 600, r.speed);
    add("TURN RATE X", "turnRate", 0, 5, r.turnRate);
    add("SEEKER CONE DEGREES", "seekerCone", 0, 90, r.seekerCone);
    add("COOLDOWN SEC", "cooldown", 0.05f, 15, r.cooldown);
    add("PRICE", "price", 1, 10000, static_cast<float>(r.price), true);
}

const std::string& RocketTuning::name() const {
    static std::string names[rockets::TypeCount];
    auto& name = names[m_rocket];
    if (name.empty()) name = rockets::defaults(m_rocket).name;
    return name;
}

void RocketTuning::set(std::size_t index, float value) {
    m_fields.at(index).validate(value);
    m_values[index] = value;
}

void RocketTuning::reset() {
    for (std::size_t i = 0; i < m_fields.size(); ++i) m_values[i] = m_fields[i].initial;
    refresh();
}

void RocketTuning::refresh() const {
    auto rocket = rockets::defaults(m_rocket);
    rocket.damage = value(0);
    rocket.range = value(1);
    rocket.speed = value(2);
    rocket.turnRate = value(3);
    rocket.seekerCone = value(4);
    rocket.cooldown = value(5);
    rocket.price = static_cast<std::uint32_t>(value(6));
    rockets::tune(m_rocket, rocket);
}

void RocketTuning::restore(const SettingsStore& settings) {
    const auto& saved = settings.group(m_group);
    for (std::size_t i = 0; i < m_fields.size(); ++i) {
        const auto value = saved.find(m_fields[i].property);
        if (value != saved.end()) set(i, SettingsStore::number(value->second));
    }
}

void RocketTuning::persist(SettingsStore& settings) const {
    SettingsStore::Values values;
    for (std::size_t i = 0; i < m_fields.size(); ++i)
        values[m_fields[i].property] = SettingsStore::number(value(i));
    settings.save({{m_group, std::move(values)}});
}
