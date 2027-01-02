#pragma once

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>
#include "protocol/serverprotocol.h"
#include "ui/shipmodel.h"
#include "ui/shippreview.h"
#include "ui/uipainter.h"

struct CombatHudContact {
    voxellancer::protocol::EntityId id;
    std::string name;
    float distance = 0;
    glm::vec2 screen{0.5f}; // Clamped to the screen edge when off screen.
    bool onScreen = false;
    float hull = 1, shield = 0;
    float halfSize = 0; // Of the ship itself, as a share of the screen height.
    unsigned pilotMarks = 0; // Rank of its pilot, 1 (Rookie) to 4 (Ace); 0 shows nothing.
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
    unsigned pilotMarks = 0;
    std::uint32_t emptyStations = 0; // See EntityContentSnapshot.
};

// A ship that fights on the player's side.
struct CombatHudAlly {
    std::string name;
    float distance = 0;
    glm::vec2 screen{0.5f};
    bool onScreen = false;
    float hull = 1;
};

struct CombatHudFrame {
    std::vector<CombatHudContact> contacts; // Nearest first.
    std::vector<CombatHudAlly> allies;
    std::optional<voxellancer::protocol::EntityId> selected;
    CombatHudShip own;
    std::optional<CombatHudShip> target;
    std::vector<glm::vec2> ghost; // Lines in clip space: the target's outline where shots will meet it.
    float ghostOpacity = 1.0f;
    std::optional<glm::vec2> aimed; // Crosshair position while the guns lead what is under it.
};

// Unified combat HUD: target brackets and edge arrows, enemy list, ship status panel and own
// shield/hull/energy bars. Pure presentation; selection state lives with the caller.
class CombatHud {
public:
    CombatHud();
    ~CombatHud();

    void draw(const CombatHudFrame& frame);

    void toggleList() { m_listMinimized = !m_listMinimized; }
    void togglePanel() { m_panelMinimized = !m_panelMinimized; }
    void toggleOwnShip() { m_showOwn = !m_showOwn; }
    static glm::vec2 clearOfOwnShip(glm::vec2 position);
    // The contact whose marker or ship is under the pointer; the smallest one if they overlap.
    static std::optional<voxellancer::protocol::EntityId> contactAt(
        const std::vector<CombatHudContact>& contacts, glm::vec2 pointer, float aspect);
    // The model in its role colours: damaged voxels are dimmed, missing ones are red ghosts.
    static std::vector<ShipPreview::Cell> damageCells(const ShipModel& model,
        const std::vector<voxellancer::protocol::EntityVoxelState>& voxels);

    // What the ship can no longer do because of the crew it has lost, empty if everybody lives. `emptyStations` has a
    // bit per station that was never manned.
    static std::string crewLosses(const ShipModel& model,
        const std::vector<voxellancer::protocol::EntityVoxelState>& voxels, std::uint32_t emptyStations = 0);

private:
    bool m_listMinimized = false, m_panelMinimized = false, m_showOwn = false;
    float m_aspect = 1.6f;
    UiPainter m_painter;
    std::unordered_map<std::string, ShipModel> m_models;
    ShipPreview m_preview;

    const ShipModel& model(const std::string& definitionKey);
    void rectangle(glm::vec4 bounds, glm::vec3 color, float opacity = 1.0f);
    void outline(glm::vec4 bounds, glm::vec3 color, float opacity = 1.0f);
    void bar(glm::vec4 bounds, float fraction, glm::vec3 color);
    void text(const std::string& value, glm::vec2 position, float height, glm::vec3 color,
        float width, bool right = false);
    void brackets(glm::vec2 center, float halfHeight, glm::vec3 color);
    // One to four small bars, right-aligned at `position`.
    void rankMarks(unsigned marks, glm::vec2 position, float height, glm::vec3 color);
    void arrow(glm::vec2 position, float size, glm::vec3 color);
    void drawAim(const CombatHudFrame& frame);
    void drawMarkers(const CombatHudFrame& frame);
    void drawList(const CombatHudFrame& frame);
    void drawPanel(const CombatHudFrame& frame);
    void drawShip(const CombatHudShip& ship, glm::vec4 area);
    void drawOwnStatus(const CombatHudShip& own);
};
