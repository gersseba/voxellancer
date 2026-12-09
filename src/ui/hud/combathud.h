#pragma once

#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>
#include <glow/ref_ptr.h>

#include "etc/contextdependant.h"
#include "protocol/serverprotocol.h"

namespace glow { class Program; class Buffer; class VertexArrayObject; }
class ScreenQuad;

struct CombatHudContact {
    voxellancer::protocol::EntityId id;
    std::string name;
    float distance = 0;
    glm::vec2 screen{0.5f}; // Clamped to the screen edge when off screen.
    bool onScreen = false;
    float hull = 1, shield = 0;
};

struct CombatHudShip {
    std::string title;
    std::string definitionKey;
    const std::vector<voxellancer::protocol::EntityVoxelState>* voxels = nullptr;
    float hull = 1, shield = 0, energy = 0;
    bool hasEnergy = false;
    // Rockets aboard and how far the launcher has recovered (1 = ready); shown while there are rockets.
    unsigned rocketRounds = 0;
    float rocketReady = 1.0f;
};

struct CombatHudFrame {
    std::vector<CombatHudContact> contacts; // Nearest first.
    std::optional<voxellancer::protocol::EntityId> selected;
    CombatHudShip own;
    std::optional<CombatHudShip> target;
};

// Unified combat HUD: target brackets and edge arrows, enemy list, ship status panel and own
// shield/hull/energy bars. Pure presentation; selection state lives with the caller.
class CombatHud : public ContextDependant {
public:
    CombatHud();
    ~CombatHud();

    void draw(const CombatHudFrame& frame);

    void toggleList() { m_listMinimized = !m_listMinimized; }
    void togglePanel() { m_panelMinimized = !m_panelMinimized; }
    void toggleOwnShip() { m_showOwn = !m_showOwn; }

private:
    struct LayoutVoxel { glm::ivec3 cell; glm::vec3 color; };
    struct Layout { std::vector<LayoutVoxel> voxels; glm::vec3 center{0}; float radius = 1; };

    bool m_listMinimized = false, m_panelMinimized = false, m_showOwn = false;
    float m_aspect = 1.6f;
    std::unique_ptr<ScreenQuad> m_quad;
    glow::ref_ptr<glow::Program> m_panel, m_wire;
    glow::ref_ptr<glow::Buffer> m_buffer;
    glow::ref_ptr<glow::VertexArrayObject> m_array;
    std::unordered_map<std::string, Layout> m_layouts;

    void initialize();
    const Layout& layout(const std::string& definitionKey);
    void rectangle(glm::vec4 bounds, glm::vec3 color, float opacity = 1.0f);
    void outline(glm::vec4 bounds, glm::vec3 color, float opacity = 1.0f);
    void bar(glm::vec4 bounds, float fraction, glm::vec3 color);
    void text(const std::string& value, glm::vec2 position, float height, glm::vec3 color,
        float width, bool right = false);
    void brackets(glm::vec2 center, float halfHeight, glm::vec3 color);
    void arrow(glm::vec2 position, float size, glm::vec3 color);
    void drawMarkers(const CombatHudFrame& frame);
    void drawList(const CombatHudFrame& frame);
    void drawPanel(const CombatHudFrame& frame);
    void drawShip(const CombatHudShip& ship, glm::vec4 area);
    void drawOwnStatus(const CombatHudShip& own);

    void beforeContextDestroy() override;
    void afterContextRebuild() override {}
};
