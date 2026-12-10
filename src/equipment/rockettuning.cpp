#include "rockettuning.h"

#include "equipment/rocketcatalog.h"
#include "settings/settingsstore.h"
#include "world/handler/splash.h"

RocketTuning::RocketTuning(std::uint8_t rocket):
    m_rocket(rocket),
    m_group(std::string("rocket_") + rockets::defaults(rocket).key)
{
    const auto& r = rockets::defaults(rocket);
    const auto add = [&](const char* label, const char* key, float minimum, float maximum, float initial, bool integer = false) {
        m_fields.push_back({label, minimum, maximum, initial, integer, key});
        m_values.push_back(initial);
    };
    add("CENTER DAMAGE", "damage", 1, 2000, r.damage / splash::normalization(r.blast, 360));
    add("RANGE U", "range", 50, 3000, r.range);
    add("VELOCITY U/S", "speed", 20, 600, r.speed);
    add("TURN RATE X", "turnRate", 0, 5, r.turnRate);
    add("SEEKER CONE DEGREES", "seekerCone", 0, 90, r.seekerCone);
    add("COOLDOWN SEC", "cooldown", 0.05f, 15, r.cooldown);
    add("PRICE", "price", 1, 10000, static_cast<float>(r.price), true);
    add("BLAST RADIUS", "blast", 0, 6, r.blast);
    m_total = r.damage;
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
    // The total is kept when only the radius changes; the centre damage follows it.
    if (index == 0) m_total = value * splash::normalization(m_values[7], 360);
    else if (index == 7) m_values[0] = m_total / splash::normalization(value, 360);
}

void RocketTuning::reset() {
    for (std::size_t i = 0; i < m_fields.size(); ++i) m_values[i] = m_fields[i].initial;
    m_total = rockets::defaults(m_rocket).damage;
    refresh();
}

void RocketTuning::refresh() const {
    auto rocket = rockets::defaults(m_rocket);
    rocket.damage = m_total;
    rocket.range = value(1);
    rocket.speed = value(2);
    rocket.turnRate = value(3);
    rocket.seekerCone = value(4);
    rocket.cooldown = value(5);
    rocket.price = static_cast<std::uint32_t>(value(6));
    rocket.blast = value(7);
    rockets::tune(m_rocket, rocket);
}

void RocketTuning::restore(const SettingsStore& settings) {
    const auto& saved = settings.group(m_group);
    // The centre damage is applied last: it depends on the blast radius.
    for (int pass = 0; pass < 2; ++pass) for (std::size_t i = 0; i < m_fields.size(); ++i) {
        if ((i == 0) != (pass == 1)) continue;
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
