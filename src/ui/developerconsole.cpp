#include "developerconsole.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glow/Buffer.h>
#include <glow/Program.h>
#include <glow/Texture.h>
#include <glow/VertexArrayObject.h>
#include <glow/VertexAttributeBinding.h>

#include "display/rendering/screenquad.h"
#include "display/rendering/shaderloader.h"
#include "equipment/hardpoint.h"
#include "equipment/rocketcatalog.h"
#include "equipment/weapon.h"
#include "player.h"
#include "resource/ddstexture.h"
#include "resource/weaponbuilder.h"
#include "scenarios/weaponrangescenario.h"
#include "settings/settingsstore.h"
#include "ui/uifont.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxeleffect/combateffects.h"
#include "world/handler/splash.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include <glow/logging.h>

namespace {
    const glm::vec3 Accent(0.30f,0.83f,0.90f), Muted(0.48f,0.63f,0.71f);
    const glm::vec3 Panel(0.035f,0.065f,0.10f), Surface(0.055f,0.105f,0.15f);
    bool contains(glm::vec4 r, glm::vec2 p) {
        return p.x >= r.x && p.x <= r.x+r.z && p.y >= r.y && p.y <= r.y+r.w;
    }
    std::string number(float value, int precision = 0) {
        std::ostringstream stream;
        stream << std::fixed << std::setprecision(precision) << value;
        return stream.str();
    }
}

DeveloperConsole::DeveloperConsole(SettingsStore& settings, CombatEffects& effects, std::function<World&()> world):
    m_world(std::move(world)), m_settings(settings), m_combatEffects(effects), m_quad(new ScreenQuad()) {
    m_combatEffects.settings.restore(settings);
    for (std::size_t i = 0; i < WeaponRangeScenario::GunCount; ++i) {
        const auto key = WeaponRangeScenario::gunKey(i);
        if (!settings.group("weapon_" + key).empty())
            m_tunings.try_emplace(key,key).first->second.restore(settings);
    }
    for (std::uint8_t i = 0; i < rockets::TypeCount; ++i) {
        if (settings.group(std::string("rocket_") + rockets::defaults(i).key).empty()) continue;
        m_rocketTunings.try_emplace(i,i).first->second.restore(settings);
    }
}
DeveloperConsole::~DeveloperConsole() = default;

void DeveloperConsole::setDeveloper(bool enabled) {
    if (!enabled) rockets::resetTuning();
    m_rockets = false;
    m_visible = enabled;
    m_tuning = enabled;
    m_effects = false;
    m_gunMenu = false;
    m_weapon = enabled ? 1 : 0;
    m_mount = -1;
    m_slider = -1;
}

void DeveloperConsole::updateDeveloper(Ship* ship) {
    if (ship) {
        // The practice ship carries one stack of the selected rocket (Dart before one is chosen), so R fires what is being tuned.
        auto& bay = ship->components().rocketBay();
        const auto wanted = static_cast<std::uint8_t>(m_rockets ? m_weapon - 1 : 0);
        if (!bay.installed() || bay.stacks().empty() || bay.stacks().front().type != wanted || bay.total() < 5) {
            bay = rockets::Bay(rockets::MaxTier, 1000);
            bay.add(wanted, 50);
        }
    }
    m_cells.clear();
    m_mounts.clear();
    if (ship) {
        for (const auto& entry : ship->voxelMap())
            m_cells.push_back(entry.first);
        for (const auto& mount : ship->components().hardpoints()) {
            std::uint8_t id = 0;
            if (mount->weapon()) {
                for (std::size_t i = 0; i < WeaponRangeScenario::GunCount; ++i)
                    if (WeaponRangeScenario::gunKey(i) == mount->weapon()->equipmentKey())
                        id = static_cast<std::uint8_t>(i + 1);
            }
            m_mounts.push_back({mount->voxel()->cell(), id});
        }
    }
    int width, height;
    glfwGetWindowSize(glfwGetCurrentContext(), &width, &height);
    if (width > 0 && height > 0) m_aspect = static_cast<float>(width) / height;
    if (m_mount >= static_cast<int>(m_mounts.size())) m_mount = -1;
    if (m_mount < 0 && !m_mounts.empty()) m_mount = 0;
    if (!m_cells.empty()) {
        glm::vec3 lower(255), upper(0);
        for (const auto cell : m_cells) {
            lower = glm::min(lower, glm::vec3(cell));
            upper = glm::max(upper, glm::vec3(cell));
        }
        m_center = (lower + upper) * 0.5f;
        m_scale = std::min(0.32f, 0.42f/m_aspect) /
            std::max(1.0f, glm::length(upper - lower));
    }
    layout();
}

WeaponTuning& DeveloperConsole::tuning() {
    const auto key = WeaponRangeScenario::gunKey(m_weapon - 1);
    auto inserted = m_tunings.try_emplace(key,key);
    if (inserted.second) inserted.first->second.restore(m_settings);
    return inserted.first->second;
}

RocketTuning& DeveloperConsole::rocketTuning() {
    const auto rocket = static_cast<std::uint8_t>(m_weapon - 1);
    auto inserted = m_rocketTunings.try_emplace(rocket,rocket);
    if (inserted.second) inserted.first->second.restore(m_settings);
    return inserted.first->second;
}

void DeveloperConsole::refreshDeveloper(World& world) {
    for (const auto& entry : m_tunings) entry.second.refresh(world);
    for (const auto& entry : m_rocketTunings) entry.second.refresh();
}

void DeveloperConsole::tuneSlider(int index, float x) {
    const auto layout = configurationLayout();
    configuration().slide(index,(x-layout.sliderLeft)/layout.sliderWidth);
    m_tuningField = index;
}

void DeveloperConsole::configurationChanged() {
    m_saveAttempted = false;
    m_saveError.clear();
}

ConfigurationLayout DeveloperConsole::configurationLayout() const {
    return m_effects ? ConfigurationLayout{0.29f,0.04f,0.34f,0.15f,0.515f,0.24f,0.09f,0.013f} :
        ConfigurationLayout{0.28f,0.042f,0.46f,0.29f,0.78f,0.35f,0.13f,0.014f};
}

ConfigurationMenu DeveloperConsole::configuration() {
    if (m_effects) {
        const auto group = m_effectGroup;
        return {m_combatEffects.settings.fields(group),
            [this,group](std::size_t field) { return m_combatEffects.settings.value(group,field); },
            [this,group](std::size_t field,float value) {
                m_combatEffects.settings.set(group,field,value); configurationChanged();
            },
            [this,group]() { m_combatEffects.settings.reset(group); configurationChanged(); },
            [this,group]() { m_combatEffects.settings.persist(m_settings,group); }};
    }
    if (m_rockets) {
        auto& rocket = rocketTuning();
        return {rocket.fields(),
            [&rocket](std::size_t field) { return rocket.value(field); },
            [this,&rocket](std::size_t field,float value) {
                rocket.set(field,value); rocket.refresh(); configurationChanged();
            },
            [this,&rocket]() { rocket.reset(); configurationChanged(); },
            [this,&rocket]() { rocket.persist(m_settings); }};
    }
    auto& gun = tuning();
    return {gun.fields(),
        [&gun](std::size_t field) { return gun.value(field); },
        [this,&gun](std::size_t field,float value) {
            gun.set(field,value); gun.refresh(m_world()); configurationChanged();
        },
        [this,&gun]() { gun.reset(); gun.refresh(m_world()); configurationChanged(); },
        [this,&gun]() { gun.persist(m_settings); }};
}

void DeveloperConsole::layout() {
    m_buttons.clear();
    m_buttons.push_back({{0.79f,0.12f,0.14f,0.04f},"CLOSE / F2",1,true});
    m_buttons.push_back({{0.065f,0.855f,0.20f,0.06f},
        m_tuning ? "ARMORY / T" : "TUNE GUN / T",50,true});
    m_buttons.push_back({{0.275f,0.855f,0.20f,0.06f},
        m_effects ? "ARMORY / E" : "EFFECTS / E",52,true});
    m_buttons.push_back({{0.485f,0.855f,0.20f,0.06f},
        m_rockets ? "GUNS / K" : "ROCKETS / K",59,true});
    if (m_rockets) {
        m_buttons.push_back({{0.065f,0.23f,0.08f,0.04f},"Q PREV",53,true});
        m_buttons.push_back({{0.53f,0.23f,0.08f,0.04f},"NEXT R",54,true});
    }
    // Gun tuning picks its gun from a dropdown; the open list is a popup over the fields.
    if (m_tuning && !m_rockets && !m_effects) {
        m_buttons.push_back({{0.065f,0.195f,0.42f,0.04f},
            "GUN: "+WeaponRangeScenario::gunName(m_weapon-1)+(m_gunMenu ? "  / CLOSE" : "  / CHOOSE"),130,true});
        if (m_gunMenu) for (std::size_t i = 0; i < WeaponRangeScenario::GunCount; ++i)
            m_buttons.push_back({{0.065f,0.24f+i*0.03f,0.42f,0.028f},
                WeaponRangeScenario::gunName(i),100+static_cast<int>(i),true});
    }
    if (m_tuning || m_effects)
        m_buttons.push_back({{0.69f,0.18f,0.24f,0.045f},
            m_effects ? "SAVE EFFECT" : m_rockets ? "SAVE ROCKET" : "SAVE GUN",58,
            m_settings.status() != SettingsStore::Status::Saving});
    if (m_effects) {
        m_buttons.push_back({{0.69f,0.855f,0.24f,0.06f},"RESET EFFECT",51,true});
        m_buttons.push_back({{0.065f,0.23f,0.08f,0.04f},"Q PREV",53,true});
        m_buttons.push_back({{0.53f,0.23f,0.08f,0.04f},"NEXT R",54,true});
        m_buttons.push_back({{0.65f,0.70f,0.27f,0.04f},"HULL SHIELD",55,true});
        m_buttons.push_back({{0.65f,0.75f,0.27f,0.04f},"SPHERICAL SHIELD",56,true});
        m_buttons.push_back({{0.65f,0.80f,0.27f,0.04f},"GLOBAL / BUDGET",57,true});
    } else if (m_tuning) {
        m_buttons.push_back({{0.69f,0.855f,0.24f,0.06f},m_rockets ? "RESET ROCKET" : "RESET GUN",51,true});
    } else {
        for (std::size_t i = 0; i < WeaponRangeScenario::GunCount; ++i)
            m_buttons.push_back({{0.63f,0.28f+i*0.036f,0.29f,0.032f},
                WeaponRangeScenario::gunName(i),100+static_cast<int>(i),true});
        m_buttons.push_back({{0.69f,0.855f,0.24f,0.06f},"FIT WEAPON / ENTER",8,m_mount >= 0});
    }
    m_mountPositions.clear();
    for (const auto& mount : m_mounts)
        m_mountPositions.push_back(project(glm::vec3(mount.cell),{0.33f,0.51f},m_scale));
}

void DeveloperConsole::activate(int id) {
    const auto button = std::find_if(m_buttons.begin(), m_buttons.end(),
        [id](const auto& b) { return b.id == id; });
    if (button == m_buttons.end() || !button->enabled) return;
    m_saveAttempted = false;
    m_saveError.clear();
    if (id == 58) {
        try {
            configuration().save();
            m_saveAttempted = true;
        } catch (const std::exception& error) {
            glow::warning("Could not save developer configuration: %;",error.what());
            m_saveError = "COULD NOT SAVE - SEE LOG AND RETRY";
        }
    }
    if (id == 1) m_visible = false;
    if (id == 50) { m_tuning = !m_tuning; m_effects = false; m_rockets = false; m_gunMenu = false; m_slider = -1; m_tuningField = 0; m_weapon = std::min(m_weapon, static_cast<int>(WeaponRangeScenario::GunCount)); }
    if (id == 59) {
        m_rockets = !m_rockets; m_tuning = true; m_effects = false;
        m_weapon = 1; m_slider = -1; m_tuningField = 0;
    }
    if (id == 51) configuration().reset();
    if (id == 52) {
        m_effects = !m_effects; m_tuning = false; m_rockets = false;
        if (m_effects) m_effectGroup = m_weapon-1;
        m_slider = -1; m_tuningField = 0;
    }
    if ((m_rockets || (m_tuning && !m_effects)) && (id == 53 || id == 54)) {
        const int count = m_rockets ? rockets::TypeCount : static_cast<int>(WeaponRangeScenario::GunCount);
        m_weapon = (m_weapon - 1 + (id == 53 ? count - 1 : 1)) % count + 1;
        m_slider = -1; m_tuningField = 0;
    } else if (id >= 53 && id <= 57) {
        if (id == 53) m_effectGroup = (m_effectGroup+CombatEffectSettings::GroupCount-1) %
            CombatEffectSettings::GroupCount;
        if (id == 54) m_effectGroup = (m_effectGroup+1) % CombatEffectSettings::GroupCount;
        if (id == 55) m_effectGroup = CombatEffectSettings::HullShield;
        if (id == 56) m_effectGroup = CombatEffectSettings::SphereShield;
        if (id == 57) m_effectGroup = CombatEffectSettings::Global;
        m_slider = -1; m_tuningField = 0;
    }
    if (id == 130) m_gunMenu = !m_gunMenu;
    if (id >= 100 && id < 100 + static_cast<int>(WeaponRangeScenario::GunCount)) {
        m_weapon = id - 99; m_tuningField = 0; m_gunMenu = false;
    }
    if (id == 8) {
        auto* ship = m_world().player().ship();
        if (!ship) throw std::logic_error("Developer armory ship is unavailable.");
        const auto key = WeaponRangeScenario::gunKey(m_weapon - 1);
        const auto cell = m_mounts.at(m_mount).cell;
        const auto& mounts = ship->components().hardpoints();
        const auto mount = std::find_if(mounts.begin(), mounts.end(),
            [&](const auto& entry) { return entry->voxel()->cell() == cell; });
        if (mount == mounts.end()) throw std::logic_error("Developer armory mount no longer exists.");
        (*mount)->setMountable(key, true);
        (*mount)->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder(key).build()));
        refreshDeveloper(m_world());
    }
    layout();
}

bool DeveloperConsole::closeEquipment() {
    if (!developerVisible()) return false;
    if (m_tuning || m_effects) { m_tuning = false; m_effects = false; m_rockets = false; m_slider = -1; layout(); }
    else m_visible = false;
    return true;
}

bool DeveloperConsole::key(int key) {
    if (!developerVisible()) return false;
    if (key == GLFW_KEY_T) activate(50);
    if (key == GLFW_KEY_K) { activate(59); return true; }
    if (key == GLFW_KEY_E) { activate(52); return true; }
    if (m_effects || m_tuning) {
        if (key == GLFW_KEY_Q) activate(53);
        if (key == GLFW_KEY_R) activate(54);
        const auto menu = configuration();
        const int count = static_cast<int>(menu.fields.size());
        if (key == GLFW_KEY_UP) m_tuningField = (m_tuningField + count - 1) % count;
        if (key == GLFW_KEY_DOWN) m_tuningField = (m_tuningField + 1) % count;
        if (key == GLFW_KEY_LEFT || key == GLFW_KEY_RIGHT) {
            menu.nudge(m_tuningField,key == GLFW_KEY_LEFT ? -1 : 1);
        }
    } else {
        const int mounts = static_cast<int>(m_mounts.size());
        if (mounts && (key == GLFW_KEY_LEFT || key == GLFW_KEY_RIGHT))
            m_mount = (m_mount + (key == GLFW_KEY_LEFT ? mounts-1 : 1) + mounts) % mounts;
        if (key == GLFW_KEY_UP || key == GLFW_KEY_DOWN)
            m_weapon = (m_weapon - 1 + (key == GLFW_KEY_UP
                ? static_cast<int>(WeaponRangeScenario::GunCount) - 1 : 1)) %
                    static_cast<int>(WeaponRangeScenario::GunCount) + 1;
        if (key == GLFW_KEY_Q) m_rotation -= 0.4f;
        if (key == GLFW_KEY_R) m_rotation += 0.4f;
        if (key == GLFW_KEY_ENTER) activate(8);
    }
    layout();
    return true;
}

bool DeveloperConsole::mouse(int button, int action, glm::vec2 pointer) {
    if (!developerVisible()) return false;
    if (m_tuning || m_effects) {
        if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE) m_slider = -1;
        if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
            m_slider = configuration().rowAt(configurationLayout(),pointer);
        }
        if (m_slider >= 0) tuneSlider(m_slider, pointer.x);
    }
    m_hover = -1;
    for (const auto& b : m_buttons)
        if (contains(b.bounds,pointer)) m_hover = b.id;
    if (button != GLFW_MOUSE_BUTTON_LEFT) return true;
    int hit = m_hover;
    if (!m_tuning && !m_effects) {
        float nearest = 0.025f;
        for (std::size_t i = 0; i < m_mountPositions.size(); ++i) {
            const float distance = glm::length(pointer-m_mountPositions[i]);
            if (distance < nearest) { hit = 200+static_cast<int>(i); nearest = distance; }
        }
    }
    if (action == GLFW_PRESS) m_pressed = hit;
    if (action == GLFW_RELEASE) {
        const int pressed = m_pressed;
        m_pressed = -1;
        if (hit == pressed && hit >= 0) {
            if (hit >= 200 && hit < 300) m_mount = hit-200;
            else activate(hit);
        }
    }
    return true;
}

glm::vec2 DeveloperConsole::project(glm::vec3 cell, glm::vec2 anchor, float scale) const {
    const auto p = cell - m_center;
    const float x = p.x*std::cos(m_rotation) + p.z*std::sin(m_rotation);
    const float z = -p.x*std::sin(m_rotation) + p.z*std::cos(m_rotation);
    return {anchor.x+x*scale, anchor.y+(-p.y*0.85f+z*0.55f)*scale*m_aspect};
}

void DeveloperConsole::initialize() {
    m_panel = new glow::Program();
    m_panel->attach(createShaderFromFile(GL_VERTEX_SHADER,"data/shader/hud/hudoverlay.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER,"data/shader/hud/hudoverlay.frag"));
    m_wire = new glow::Program();
    m_wire->attach(createShaderFromFile(GL_VERTEX_SHADER,"data/shader/ui/wire.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER,"data/shader/ui/wire.frag"));
    m_backgroundProgram = new glow::Program();
    m_backgroundProgram->attach(
        createShaderFromFile(GL_VERTEX_SHADER,"data/shader/ui/stationbackground.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER,"data/shader/ui/stationbackground.frag"));
    const std::string path = "data/ui/station/armory.dds";
    m_background = new glow::Texture(GL_TEXTURE_2D);
    if (!DdsTexture::loadImage2d(m_background, path))
        throw std::runtime_error("Could not load armory background: " + path);
    m_background->setParameter(GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    m_background->setParameter(GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    m_background->setParameter(GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_background->setParameter(GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    m_buffer = new glow::Buffer(GL_ARRAY_BUFFER);
    m_array = new glow::VertexArrayObject();
    auto* binding = m_array->binding(0);
    binding->setAttribute(0);
    binding->setBuffer(m_buffer,0,sizeof(glm::vec2));
    binding->setFormat(2,GL_FLOAT,GL_FALSE,0);
    m_array->enable(0);
}

void DeveloperConsole::rectangle(glm::vec4 b, glm::vec3 color, float opacity) {
    m_panel->use();
    m_panel->setUniform("panelBounds",glm::vec4(b.x*2-1,1-(b.y+b.w)*2,b.z*2,b.w*2));
    m_panel->setUniform("panelColor",color);
    m_panel->setUniform("panelOpacity",opacity);
    m_quad->draw();
}

void DeveloperConsole::background(glm::vec4 b) {
    m_backgroundProgram->use();
    m_backgroundProgram->setUniform("panelBounds",glm::vec4(b.x*2-1,1-(b.y+b.w)*2,b.z*2,b.w*2));
    m_backgroundProgram->setUniform("background",0);
    // Crop to cover the panel instead of stretching, so voxel blocks stay square.
    GLFWwindow* window = glfwGetCurrentContext();
    int w = 0, h = 0;
    glfwGetWindowSize(window,&w,&h);
    glm::vec2 scale(1.0f);
    if (w > 0 && h > 0 && b.z > 0 && b.w > 0) {
        const float panelAspect = (b.z*w)/(b.w*h), imageAspect = 688.0f/384.0f;
        if (panelAspect < imageAspect) scale.x = panelAspect/imageAspect;
        else scale.y = imageAspect/panelAspect;
    }
    m_backgroundProgram->setUniform("uvScale",scale);
    m_backgroundProgram->setUniform("uvCenter",glm::vec2(0.5f));
    glActiveTexture(GL_TEXTURE0);
    m_background->bind();
    m_quad->draw();
}

void DeveloperConsole::text(const std::string& value, glm::vec2 position,
    float height, glm::vec3 color, float width) {
    UiFont::instance()->drawScreen(value,position,height,glm::vec4(color,1),FontAlign::LEFT,width);
}

void DeveloperConsole::drawShip(glm::vec2 anchor, float scale) {
    m_lines.clear();
    for (const auto cell : m_cells) {
        for (int axis = 0; axis < 3; ++axis) for (int first : {-1,1}) for (int second : {-1,1}) {
            glm::vec3 a(cell), b(cell);
            a[axis] -= 0.5f; b[axis] += 0.5f;
            a[(axis+1)%3] += first*0.5f; b[(axis+1)%3] += first*0.5f;
            a[(axis+2)%3] += second*0.5f; b[(axis+2)%3] += second*0.5f;
            for (auto p : {project(a,anchor,scale),project(b,anchor,scale)}) m_lines.push_back({p.x*2-1,1-p.y*2});
        }
    }
    drawLines({0.19f,0.44f,0.52f,0.34f});
    for (std::size_t i = 0; i < m_mounts.size(); ++i) {
        const auto p = project(glm::vec3(m_mounts[i].cell),anchor,scale);
        const bool selected = static_cast<int>(i) == m_mount;
        rectangle({p.x-0.012f,p.y-0.018f,0.024f,0.036f},selected ? Accent : glm::vec3(0.9f,0.62f,0.26f));
        rectangle({p.x-0.009f,p.y-0.014f,0.018f,0.028f},Panel);
        text(std::to_string(i+1),p-glm::vec2(0.004f,0.010f),0.018f,selected ? Accent : glm::vec3(1),0.016f);
    }
}

void DeveloperConsole::drawLines(glm::vec4 color) {
    m_wire->use();
    m_wire->setUniform("lineColor",color);
    m_buffer->setData(m_lines.size()*sizeof(glm::vec2),m_lines.data(),GL_DYNAMIC_DRAW);
    m_array->drawArrays(GL_LINES,0,static_cast<GLsizei>(m_lines.size()));
}

void DeveloperConsole::drawConfiguration() {
    const auto menu = configuration();
    const auto layout = configurationLayout();
    for (std::size_t i = 0; i < menu.fields.size(); ++i) {
        const auto& field = menu.fields[i];
        const float value = menu.value(i);
        const float y = layout.top+i*layout.step;
        text(field.label,{0.085f,y+0.01f},layout.fontHeight,
            static_cast<int>(i) == m_tuningField ? Accent : Muted,layout.labelWidth);
        rectangle({layout.sliderLeft,y+0.012f,layout.sliderWidth,0.016f},Surface);
        const float fraction = glm::clamp((value-field.minimum)/(field.maximum-field.minimum),0.0f,1.0f);
        rectangle({layout.sliderLeft,y+0.012f,layout.sliderWidth*fraction,0.016f},Accent*0.55f);
        rectangle({layout.sliderLeft+(layout.sliderWidth-0.004f)*fraction,y+0.007f,0.004f,0.026f},Accent);
        text(number(value,field.integer ? 0 : 2),{layout.valueLeft,y+0.01f},
            layout.fontHeight+0.002f,glm::vec3(1),layout.valueWidth);
    }
}

void DeveloperConsole::drawDeveloper() {
    rectangle({0.035f,0.085f,0.93f,0.87f},Panel);
    text(m_effects ? "DEVELOPER / COMBAT EFFECTS" :
        m_rockets ? "DEVELOPER / ROCKET TUNING" : m_tuning ? "DEVELOPER / GUN TUNING" : "DEVELOPER / ARMORY",
        {0.065f,0.12f},0.028f,Accent,0.65f);
    text("LIVE CHANGES / EXPLICIT SAVE",
        {0.065f,0.19f},0.013f,Muted,0.56f);
    if (m_tuning || m_effects) {
        const auto status = m_settings.status();
        const std::string message = !m_saveError.empty() ? m_saveError :
            !m_saveAttempted ? "SAVE KEEPS THIS GROUP ONLY / RESET RESTORES AUTHORED DEFAULTS" :
            status == SettingsStore::Status::Saving ? "SAVING IN THIS BROWSER..." :
            status == SettingsStore::Status::Failed ? "BROWSER SAVE FAILED - CHECK STORAGE AND RETRY" :
            "CONFIGURATION SAVED";
        text(message,{0.065f,0.925f},0.012f,Muted,0.87f);
    }
    if (m_effects) {
        auto& settings = m_combatEffects.settings;
        text(settings.name(m_effectGroup),{0.16f,0.24f},0.021f,Accent,0.35f);
        drawConfiguration();
        rectangle({0.64f,0.30f,0.28f,0.39f},Surface*0.55f);
        text("LIVE PREVIEW",{0.66f,0.31f},0.016f,Accent,0.24f);
        text("SHIELDS: IDLE / HIT / BREAK / RECHARGE",{0.65f,0.67f},0.009f,Muted,0.27f);
        text("Q-R GROUP / ARROWS FINE ADJUST / DRAG SLIDERS",
            {0.085f,0.81f},0.012f,Muted,0.53f);
    } else if (m_tuning) {
        if (m_rockets) text(rocketTuning().name(),{0.16f,0.24f},0.021f,Accent,0.35f);
        drawConfiguration();
        if (m_rockets || tuning().splash()) {
            const auto menu = configuration();
            const auto find = [&](const char* label, float fallback) {
                for (std::size_t i = 0; i < menu.fields.size(); ++i)
                    if (menu.fields[i].label == label) return menu.value(i);
                return fallback;
            };
            const float radius = find(m_rockets ? "BLAST RADIUS" : "SPLASH RADIUS", 0);
            const float cone = find("PROPAGATION DEGREES", 360);
            const float carry = find("PENETRATION", 1);
            const float center = find("CENTER DAMAGE", 0);
            const float total = center * splash::normalization(radius, cone);
            const float depth = splash::estimateDepth(total, radius, cone, carry);
            text("TOTAL "+number(total,0)+" HP OVER THE BLAST / DEPTH "+number(depth,1)+" VOXELS OF 50 HP",
                {0.085f,0.78f},0.012f,Accent,0.83f);
        }
        text(m_rockets ? "Q-R ROCKET / DRAG SLIDERS / UP-DOWN SELECT / LEFT-RIGHT FINE ADJUST" :
            "Q-R GUN / DRAG SLIDERS / UP-DOWN SELECT / LEFT-RIGHT FINE ADJUST",
            {0.085f,0.81f},0.013f,Muted,0.83f);
    } else {
        background({0.065f,0.26f,0.53f,0.55f});
        rectangle({0.065f,0.26f,0.53f,0.55f},Panel,0.30f);
        drawShip({0.33f,0.51f},m_scale);
        text(m_mount >= 0 ? "MOUNT "+std::to_string(m_mount+1)+" SELECTED" : "NO WEAPON MOUNTS",
            {0.085f,0.76f},0.017f,Accent,0.49f);
        if (m_mount >= 0) {
            const auto id = m_mounts[m_mount].weapon;
            text(id ? "FITTED: "+WeaponRangeScenario::gunName(id-1) : "FITTED: EMPTY",
                {0.085f,0.79f},0.015f,Muted,0.49f);
        }
        text("ARROWS SELECT / ENTER FIT / Q-R ROTATE",{0.085f,0.82f},0.012f,Muted,0.49f);
    }
    // The open gun list covers the tuning fields, so it gets an opaque backing.
    if (m_tuning && m_gunMenu)
        rectangle({0.055f,0.235f,0.44f,0.47f},Surface*0.6f);
    for (const auto& button : m_buttons) {
        const bool selected = button.id == m_hover || button.id == m_weapon+99;
        rectangle(button.bounds,selected ? Accent*0.45f : Surface);
        text(button.label,{button.bounds.x+0.012f,button.bounds.y+0.012f},
            0.014f,button.enabled ? glm::vec3(1) : Muted,button.bounds.z-0.024f);
    }
}

void DeveloperConsole::draw() {
    if (!developerVisible()) return;
    GLint program, array, buffer, sourceRgb, destinationRgb, sourceAlpha, destinationAlpha;
    GLint activeTexture, texture;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &array);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
    glGetIntegerv(GL_BLEND_SRC_RGB, &sourceRgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &destinationRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &sourceAlpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &destinationAlpha);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &activeTexture);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    if (!m_panel) initialize();
    const bool depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND), cull = glIsEnabled(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    double x,y; int w,h;
    glfwGetCursorPos(glfwGetCurrentContext(),&x,&y);
    glfwGetWindowSize(glfwGetCurrentContext(),&w,&h);
    if (w>0 && h>0) mouse(-1,-1,{x/w,y/h});
    drawDeveloper();
    glUseProgram(program);
    glBindVertexArray(array);
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    glBindTexture(GL_TEXTURE_2D, texture);
    glActiveTexture(activeTexture);
    glBlendFuncSeparate(sourceRgb, destinationRgb, sourceAlpha, destinationAlpha);
    if (depth) glEnable(GL_DEPTH_TEST);
    if (!blend) glDisable(GL_BLEND);
    if (cull) glEnable(GL_CULL_FACE);
}

void DeveloperConsole::beforeContextDestroy() {
    m_panel = nullptr; m_wire = nullptr; m_backgroundProgram = nullptr; m_background = nullptr;
    m_buffer = nullptr; m_array = nullptr;
}
