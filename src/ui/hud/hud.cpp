#include "hud.h"

#include <algorithm>
#include <cassert>
#include <cmath>

#include <glm/gtc/quaternion.hpp>

#include "camera/camerahead.h"
#include "display/view.h"
#include "physics/physics.h"
#include "player.h"
#include "ui/uipainter.h"
#include "utils/safenormalize.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectinfo.h"

namespace {
    constexpr float AimDistance = 5.0f;
    const glm::vec3 Accent(0.30f, 0.83f, 0.90f);
}

HUD::HUD(Player* player):
    m_player(player),
    m_drawHud("vfx.drawhud"),
    m_painter(new UiPainter())
{
}

HUD::~HUD() = default;

glm::vec3 HUD::crosshairPosition() const {
    return m_player->cameraHead().position() +
        m_player->cameraHead().orientation() * (m_crosshairDirection * AimDistance);
}

void HUD::centerCrosshair() {
    m_crosshairDirection = {0, 0, -1};
}

void HUD::setCrossHairOffset(const glm::vec2& mousePosition) {
    assert(m_view);
    const float height = 2 * std::tan(m_view->fovy() / 2.0f);
    m_crosshairDirection = safeNormalize(glm::vec3(
        mousePosition.x * height * m_view->aspectRatio() / 2.0f,
        mousePosition.y * height / 2.0f, -m_view->zNear()), glm::vec3(0, 0, -1));
}

glm::vec4 HUD::clipPoint(const glm::vec3& point) const {
    const glm::vec3 local = glm::inverse(m_player->cameraHead().orientation()) *
        (point - m_player->cameraHead().position());
    const float tangent = std::tan(m_view->fovy() / 2.0f);
    return {local.x / (tangent * m_view->aspectRatio()), local.y / tangent, 0, -local.z};
}

glm::vec2 HUD::crosshairScreen() const {
    const glm::vec4 clip = clipPoint(crosshairPosition());
    return glm::vec2(0.5f) + glm::vec2(clip.x, -clip.y) / (2 * clip.w);
}

void HUD::update(float deltaSec) {
    m_title.update(deltaSec);
    m_caption.update(deltaSec);
    m_message.update(deltaSec);
}

void HUD::draw() {
    if (!m_drawHud || !m_view) return;
    m_painter->draw([&]() {
        m_painter->crosshair(crosshairScreen(), 0.012f, m_firing ? glm::vec3(1) : Accent);
        if (m_statusLabels) {
            Ship* ship = m_player->ship();
            m_painter->text(m_target.valid() ? m_target->info().name() : "NO TARGET",
                {0.5f, 0.90f}, 0.018f, Accent, 0.35f, FontAlign::CENTER);
            m_painter->text("SPEED " + (ship ? std::to_string(static_cast<int>(
                glm::length(ship->physics().speed().directional()))) : "-"),
                {0.96f, 0.94f}, 0.018f, Accent, 0.25f, FontAlign::RIGHT);
            m_painter->text("SHIELD " + (ship ? ship->info().shieldStatus() : "-"),
                {0.04f, 0.94f}, 0.018f, Accent, 0.25f);
        }
        if (m_title.visible()) m_painter->text(m_title.text(), {0.5f, 0.15f},
            0.025f, glm::vec3(1), 0.8f, FontAlign::CENTER);
        if (m_caption.visible()) m_painter->text(m_caption.text(), {0.5f, 0.19f},
            0.018f, Accent, 0.8f, FontAlign::CENTER);
        if (m_message.visible()) m_painter->text(m_message.text(), {0.5f, 0.80f},
            0.018f, glm::vec3(1), 0.8f, FontAlign::CENTER);
    });
}

void HUD::setTarget(WorldObject* target) {
    m_target = target ? makeHandle(target) : Handle<WorldObject>();
}

WorldObject* HUD::target() {
    return m_target.get();
}

void HUD::setView(const View* view) {
    m_view = view;
}

void HUD::showMissionInfo(const std::string& title, const std::string& caption, float durationSec) {
    m_title.show(title, durationSec);
    m_caption.show(caption, std::max(0.0f, durationSec - 0.5f));
}

void HUD::showMissionMessage(const std::string& message) {
    m_message.show(message, 8.0f);
}

void HUD::showMessage(const std::string& message) {
    showMissionMessage(message);
}
