#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "property/property.h"
#include "ui/contactmarker.h"
#include "ui/timednotice.h"
#include "utils/handle/handle.h"

class Player;
class Ray;
class UiPainter;
class View;
class WorldObject;
class WorldTreeScanner;

class HUD {
public:
    explicit HUD(Player* player);
    ~HUD();

    glm::vec3 crosshairPosition() const;
    void centerCrosshair();
    void setFiring(bool active) { m_firing = active; }
    void setCrossHairOffset(const glm::vec2& mousePosition);
    bool leadIsLinedUp(const Ray& ray, const WorldObject& target) const;
    const std::optional<glm::vec3>& leadPoint() const { return m_leadPoint; }
    void selectAtCrosshair();

    void setTarget(WorldObject* target);
    WorldObject* target();
    void setView(const View* view);
    void setStatusLabels(bool visible) { m_statusLabels = visible; }
    // When the combat HUD draws contact markers and the lead cue, these are skipped here so each appears once.
    void setCombatMarkers(bool drawn) { m_combatMarkers = drawn; }

    void update(float deltaSec);
    void draw();

    void showMissionInfo(const std::string& title, const std::string& caption, float durationSec = 10.0f);
    void showMissionMessage(const std::string& message);
    void showMessage(const std::string& message);

private:
    Player* m_player;
    const View* m_view = nullptr;
    Handle<WorldObject> m_target, m_leadTarget;
    Property<bool> m_drawHud;
    bool m_statusLabels = true, m_firing = false, m_combatMarkers = false;
    glm::vec3 m_crosshairDirection{0, 0, -1};
    std::optional<glm::vec3> m_leadPoint;
    std::unique_ptr<WorldTreeScanner> m_scanner;
    std::unique_ptr<UiPainter> m_painter;
    std::vector<Handle<WorldObject>> m_contacts;
    TimedNotice m_title, m_caption, m_message;

    glm::vec4 clipPoint(const glm::vec3& worldPoint) const;
    float markerSize(WorldObject& object) const;
    void updateLead();
};
