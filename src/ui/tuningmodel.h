#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>

#include "equipment/rockettuning.h"
#include "equipment/weapontuning.h"
#include "ui/configurationmenu.h"

class CombatEffects;
class SettingsStore;
class World;

// The gun, rocket and combat effect settings of the virtual base. It holds what is being tuned and edits it live;
// the station of the campaign draws it (see ConquestStation) so the game has one equipment screen.
class TuningModel {
public:
    enum class Section { Guns, Rockets, Effects };

    TuningModel(SettingsStore& settings, CombatEffects& effects, std::function<World&()> world);

    // Leaving the base restores the authored rocket values.
    void setActive(bool active);
    bool active() const { return m_active; }
    bool effectsVisible() const { return m_active && m_section == Section::Effects; }
    std::size_t effectGroup() const { return m_effectGroup; }

    Section section() const { return m_section; }
    void setSection(Section section);
    // Moves to the next (+1) or previous (-1) gun, rocket or effect group.
    void step(int direction);
    void selectItem(std::size_t index);
    void selectEffectGroup(std::size_t group);
    std::size_t itemCount() const;
    std::string itemName();
    bool splash();

    ConfigurationMenu configuration();
    ConfigurationLayout layout() const;
    int field() const { return m_field; }
    void setField(int field) { m_field = field; }
    void save();
    void reset();
    // A message for the last save, or empty while there is none.
    std::string status() const;

    // Arrow keys and Q/R: returns true when the key was used.
    bool key(int key);
    void press(glm::vec2 pointer);
    void drag(glm::vec2 pointer);
    void release() { m_slider = -1; }

    void refresh(World& world);

private:
    SettingsStore& m_settings;
    CombatEffects& m_effects;
    std::function<World&()> m_world;
    bool m_active = false, m_saveAttempted = false;
    std::string m_saveError;
    Section m_section = Section::Guns;
    std::size_t m_item = 0, m_effectGroup = 0;
    int m_field = 0, m_slider = -1;
    std::map<std::string, WeaponTuning> m_tunings;
    std::map<std::uint8_t, RocketTuning> m_rocketTunings;

    WeaponTuning& tuning();
    RocketTuning& rocketTuning();
    void changed();
};
