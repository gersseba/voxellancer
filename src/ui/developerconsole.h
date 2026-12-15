#pragma once

#include <array>
#include <functional>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <glow/ref_ptr.h>

#include "etc/contextdependant.h"
#include "equipment/rockettuning.h"
#include "equipment/weapontuning.h"
#include "ui/configurationmenu.h"

namespace glow { class Program; class Buffer; class Texture; class VertexArrayObject; }
class ScreenQuad;
class Ship;
class CombatEffects;
class SettingsStore;
class World;

// Developer console for the weapon range: gun and rocket tuning, combat effects and mount fitting.
class DeveloperConsole : public ContextDependant {
public:
    DeveloperConsole(SettingsStore& settings, CombatEffects& effects, std::function<World&()> world);
    ~DeveloperConsole();
    void setDeveloper(bool enabled);
    bool developerVisible() const { return m_visible; }
    void updateDeveloper(Ship* ship);
    void refreshDeveloper(World& world);
    void draw();
    bool closeEquipment();
    bool key(int key);
    bool mouse(int button, int action, glm::vec2 pointer);
    bool effectsVisible() const { return developerVisible() && m_effects; }
    std::size_t effectGroup() const { return m_effectGroup; }

private:
    struct Button { glm::vec4 bounds; std::string label; int id; bool enabled; };
    struct Mount { glm::ivec3 cell; std::uint8_t weapon; };
    std::function<World&()> m_world;
    SettingsStore& m_settings;
    CombatEffects& m_combatEffects;
    std::vector<glm::ivec3> m_cells;
    std::vector<Mount> m_mounts;
    std::vector<Button> m_buttons;
    std::vector<glm::vec2> m_mountPositions;
    bool m_visible = false;
    bool m_effects = false, m_rockets = false;
    bool m_saveAttempted = false;
    std::string m_saveError;
    std::size_t m_effectGroup = 0;
    int m_tuningField = 0, m_slider = -1;
    bool m_tuning = false;
    bool m_gunMenu = false; // Gun tuning dropdown is open.
    std::map<std::string, WeaponTuning> m_tunings;
    std::map<std::uint8_t, RocketTuning> m_rocketTunings;
    WeaponTuning& tuning();
    RocketTuning& rocketTuning();
    int m_mount = -1, m_weapon = 0, m_pressed = -1, m_hover = -1;
    float m_rotation = 0.6f;
    std::unique_ptr<ScreenQuad> m_quad;
    glow::ref_ptr<glow::Program> m_panel, m_wire, m_backgroundProgram;
    glow::ref_ptr<glow::Texture> m_background;
    glow::ref_ptr<glow::Buffer> m_buffer;
    glow::ref_ptr<glow::VertexArrayObject> m_array;
    std::vector<glm::vec2> m_lines;
    glm::vec3 m_center{0};
    float m_scale = 1, m_aspect = 1.6f;
    void initialize();
    void layout();
    void activate(int id);
    void rectangle(glm::vec4 bounds, glm::vec3 color, float opacity = 1.0f);
    void background(glm::vec4 bounds);
    void text(const std::string& value, glm::vec2 position,
        float height = 0.018f, glm::vec3 color = glm::vec3(0.85f,0.93f,1),
        float width = 0.85f);
    glm::vec2 project(glm::vec3 cell, glm::vec2 anchor, float scale) const;
    void drawShip(glm::vec2 anchor, float scale);
    void drawDeveloper();
    ConfigurationMenu configuration();
    ConfigurationLayout configurationLayout() const;
    void configurationChanged();
    void drawConfiguration();
    void tuneSlider(int index, float x);
    void drawLines(glm::vec4 color);
    void beforeContextDestroy() override;
    void afterContextRebuild() override {}
};
