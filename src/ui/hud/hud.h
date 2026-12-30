#pragma once

#include <memory>
#include <string>

#include <glm/glm.hpp>

#include "property/property.h"
#include "ui/timednotice.h"
#include "utils/handle/handle.h"

class Player;
class UiPainter;
class View;
class WorldObject;

class HUD {
public:
    explicit HUD(Player* player);
    ~HUD();

    glm::vec3 crosshairPosition() const;
    void centerCrosshair();
    void setFiring(bool active) { m_firing = active; }
    void setCrossHairOffset(const glm::vec2& mousePosition);
    // The crosshair in screen coordinates, (0, 0) = top left.
    glm::vec2 crosshairScreen() const;

    void setTarget(WorldObject* target);
    WorldObject* target();
    void setView(const View* view);
    void setStatusLabels(bool visible) { m_statusLabels = visible; }

    void update(float deltaSec);
    void draw();

    void showMissionInfo(const std::string& title, const std::string& caption, float durationSec = 10.0f);
    void showMissionMessage(const std::string& message);
    void showMessage(const std::string& message);

private:
    Player* m_player;
    const View* m_view = nullptr;
    Handle<WorldObject> m_target;
    Property<bool> m_drawHud;
    bool m_statusLabels = true, m_firing = false;
    glm::vec3 m_crosshairDirection{0, 0, -1};
    std::unique_ptr<UiPainter> m_painter;
    TimedNotice m_title, m_caption, m_message;

    glm::vec4 clipPoint(const glm::vec3& worldPoint) const;
};
