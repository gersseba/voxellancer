#include "tuningmodel.h"

#include <GLFW/glfw3.h>
#include <glow/logging.h>

#include "equipment/rocketcatalog.h"
#include "scenarios/weaponrangescenario.h"
#include "settings/settingsstore.h"
#include "voxeleffect/combateffects.h"

TuningModel::TuningModel(SettingsStore& settings, CombatEffects& effects, conquest::MapEffectSettings& mapEffects,
    std::function<World&()> world):
    m_settings(settings), m_effects(effects), m_mapEffects(mapEffects), m_world(std::move(world)) {
    m_effects.settings.restore(settings);
    m_mapEffects.restore(settings);
    for (std::size_t i = 0; i < WeaponRangeScenario::GunCount; ++i) {
        const auto key = WeaponRangeScenario::gunKey(i);
        if (!settings.group("weapon_" + key).empty())
            m_tunings.try_emplace(key, key).first->second.restore(settings);
    }
    for (std::uint8_t i = 0; i < rockets::TypeCount; ++i) {
        if (settings.group(std::string("rocket_") + rockets::defaults(i).key).empty()) continue;
        m_rocketTunings.try_emplace(i, i).first->second.restore(settings);
    }
}

void TuningModel::setActive(bool active) {
    if (!active) rockets::resetTuning();
    m_active = active;
    m_slider = -1;
    m_field = 0;
}

void TuningModel::setSection(Section section) {
    m_section = section;
    m_item = 0;
    m_slider = -1;
    m_field = 0;
}

std::size_t TuningModel::itemCount() const {
    switch (m_section) {
    case Section::Guns: return WeaponRangeScenario::GunCount;
    case Section::Rockets: return rockets::TypeCount;
    case Section::Effects: return CombatEffectSettings::GroupCount;
    case Section::Map: return conquest::MapEffectSettings::GroupCount;
    }
    return 1;
}

void TuningModel::selectItem(std::size_t index) {
    (m_section == Section::Effects ? m_effectGroup : m_section == Section::Map ? m_mapGroup : m_item) = index % itemCount();
    m_slider = -1;
    m_field = 0;
}

void TuningModel::selectEffectGroup(std::size_t group) {
    m_effectGroup = group % CombatEffectSettings::GroupCount;
    m_slider = -1;
    m_field = 0;
}

void TuningModel::step(int direction) {
    const auto count = itemCount();
    const auto current = m_section == Section::Effects ? m_effectGroup : m_section == Section::Map ? m_mapGroup : m_item;
    selectItem((current + (direction < 0 ? count - 1 : 1)) % count);
}

std::string TuningModel::itemName() {
    switch (m_section) {
    case Section::Guns: return WeaponRangeScenario::gunName(m_item);
    case Section::Rockets: return rocketTuning().name();
    case Section::Effects: return m_effects.settings.name(m_effectGroup);
    case Section::Map: return m_mapEffects.name(m_mapGroup);
    }
    return {};
}

bool TuningModel::splash() {
    return m_section == Section::Rockets || (m_section == Section::Guns && tuning().splash());
}

WeaponTuning& TuningModel::tuning() {
    const auto key = WeaponRangeScenario::gunKey(m_item);
    auto inserted = m_tunings.try_emplace(key, key);
    if (inserted.second) inserted.first->second.restore(m_settings);
    return inserted.first->second;
}

RocketTuning& TuningModel::rocketTuning() {
    const auto rocket = static_cast<std::uint8_t>(m_item);
    auto inserted = m_rocketTunings.try_emplace(rocket, rocket);
    if (inserted.second) inserted.first->second.restore(m_settings);
    return inserted.first->second;
}

void TuningModel::changed() {
    m_saveAttempted = false;
    m_saveError.clear();
}

ConfigurationLayout TuningModel::layout() const {
    // A narrow column on the left, so the map stays visible beside it.
    if (m_section == Section::Map) return ConfigurationLayout{0.32f, 0.042f, 0.215f, 0.155f, 0.38f, 0.15f, 0.07f, 0.0125f};
    return m_section == Section::Effects ? ConfigurationLayout{0.28f, 0.04f, 0.34f, 0.15f, 0.515f, 0.24f, 0.09f, 0.013f} :
        ConfigurationLayout{0.28f, 0.042f, 0.46f, 0.29f, 0.78f, 0.35f, 0.13f, 0.014f};
}

ConfigurationMenu TuningModel::configuration() {
    if (m_section == Section::Map) {
        const auto group = m_mapGroup;
        return {m_mapEffects.fields(group),
            [this, group](std::size_t field) { return m_mapEffects.value(group, field); },
            [this, group](std::size_t field, float value) { m_mapEffects.set(group, field, value); changed(); },
            [this, group]() { m_mapEffects.reset(group); changed(); },
            [this, group]() { m_mapEffects.persist(m_settings, group); }};
    }
    if (m_section == Section::Effects) {
        const auto group = m_effectGroup;
        return {m_effects.settings.fields(group),
            [this, group](std::size_t field) { return m_effects.settings.value(group, field); },
            [this, group](std::size_t field, float value) { m_effects.settings.set(group, field, value); changed(); },
            [this, group]() { m_effects.settings.reset(group); changed(); },
            [this, group]() { m_effects.settings.persist(m_settings, group); }};
    }
    if (m_section == Section::Rockets) {
        auto& rocket = rocketTuning();
        return {rocket.fields(),
            [&rocket](std::size_t field) { return rocket.value(field); },
            [this, &rocket](std::size_t field, float value) { rocket.set(field, value); rocket.refresh(); changed(); },
            [this, &rocket]() { rocket.reset(); changed(); },
            [this, &rocket]() { rocket.persist(m_settings); }};
    }
    auto& gun = tuning();
    return {gun.fields(),
        [&gun](std::size_t field) { return gun.value(field); },
        [this, &gun](std::size_t field, float value) { gun.set(field, value); gun.refresh(m_world()); changed(); },
        [this, &gun]() { gun.reset(); gun.refresh(m_world()); changed(); },
        [this, &gun]() { gun.persist(m_settings); }};
}

void TuningModel::save() {
    changed();
    try {
        configuration().save();
        m_saveAttempted = true;
    } catch (const std::exception& error) {
        glow::warning("Could not save developer configuration: %;", error.what());
        m_saveError = "COULD NOT SAVE - SEE LOG AND RETRY";
    }
}

void TuningModel::reset() {
    changed();
    configuration().reset();
}

std::string TuningModel::status() const {
    if (!m_saveError.empty()) return m_saveError;
    if (!m_saveAttempted) return "SAVE KEEPS THIS GROUP ONLY / RESET RESTORES AUTHORED DEFAULTS";
    switch (m_settings.status()) {
    case SettingsStore::Status::Saving: return "SAVING IN THIS BROWSER...";
    case SettingsStore::Status::Failed: return "BROWSER SAVE FAILED - CHECK STORAGE AND RETRY";
    default: return "CONFIGURATION SAVED";
    }
}

bool TuningModel::key(int key) {
    if (key == GLFW_KEY_Q) { step(-1); return true; }
    if (key == GLFW_KEY_R) { step(1); return true; }
    const auto menu = configuration();
    const int count = static_cast<int>(menu.fields.size());
    if (count == 0) return false;
    if (key == GLFW_KEY_UP) m_field = (m_field + count - 1) % count;
    else if (key == GLFW_KEY_DOWN) m_field = (m_field + 1) % count;
    else if (key == GLFW_KEY_LEFT || key == GLFW_KEY_RIGHT) menu.nudge(m_field, key == GLFW_KEY_LEFT ? -1 : 1);
    else return false;
    return true;
}

void TuningModel::press(glm::vec2 pointer) {
    m_slider = configuration().rowAt(layout(), pointer);
    drag(pointer);
}

void TuningModel::drag(glm::vec2 pointer) {
    if (m_slider < 0) return;
    const auto current = layout();
    configuration().slide(m_slider, (pointer.x - current.sliderLeft) / current.sliderWidth);
    m_field = m_slider;
}

void TuningModel::refresh(World& world) {
    for (const auto& entry : m_tunings) entry.second.refresh(world);
    for (const auto& entry : m_rocketTunings) entry.second.refresh();
}
