#include "hud.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>

#include <glm/gtc/quaternion.hpp>

#include "ai/character.h"
#include "camera/camerahead.h"
#include "display/view.h"
#include "equipment/hardpoint.h"
#include "equipment/weapon.h"
#include "factions/factionmatrix.h"
#include "factions/factionrelation.h"
#include "geometry/ray.h"
#include "geometry/sphere.h"
#include "physics/physics.h"
#include "player.h"
#include "ui/uipainter.h"
#include "utils/safenormalize.h"
#include "voxel/voxelclusterbounds.h"
#include "world/world.h"
#include "worldobject/helper/hardpointaimhelper.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/worldobjectinfo.h"
#include "worldtree/worldtreescanner.h"

namespace {
    constexpr float AimDistance = 5.0f;
    const glm::vec3 Accent(0.30f, 0.83f, 0.90f);

    glm::vec3 relationColor(FactionRelationType type) {
        switch (type) {
        case FactionRelationType::Enemy: return {1.0f, 0.32f, 0.22f};
        case FactionRelationType::NegativeNeutral: return {0.8f, 0.4f, 0.0f};
        case FactionRelationType::PositiveNeutral: return {0.2f, 0.67f, 0.0f};
        case FactionRelationType::Friend: return {0.07f, 0.8f, 0.0f};
        default: return {0.4f, 0.67f, 1.0f};
        }
    }
}

HUD::HUD(Player* player):
    m_player(player),
    m_drawHud("vfx.drawhud"),
    m_scanner(new WorldTreeScanner()),
    m_painter(new UiPainter())
{
    m_scanner->setScanRadius(500.0f);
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

float HUD::markerSize(WorldObject& object) const {
    const float distance = glm::distance(m_player->cameraHead().position(), object.transform().position());
    const float angle = std::max(std::atan2(object.bounds().sphere().radius(), distance) * 0.95f, 0.04f);
    return glm::clamp(std::tan(angle) / (2 * std::tan(m_view->fovy() / 2)), 0.02f, 0.25f);
}

void HUD::selectAtCrosshair() {
    if (!m_view || !m_player->ship() || !m_drawHud) return;
    const glm::vec4 clip = clipPoint(crosshairPosition());
    const glm::vec2 pointer = glm::vec2(0.5f) + glm::vec2(clip.x, -clip.y) / (2 * clip.w);
    WorldObject* selected = nullptr;
    float smallest = std::numeric_limits<float>::infinity();
    for (auto& handle : m_contacts) {
        WorldObject* object = handle.get();
        if (!object || !object->info().canLockOn()) continue;
        const auto marker = projectContactMarker(clipPoint(object->transform().position()));
        const float size = marker.onScreen ? markerSize(*object) : 0.025f;
        if (contactMarkerContains(marker, pointer, size, m_view->aspectRatio()) && size < smallest) {
            selected = object;
            smallest = size;
        }
    }
    if (selected) m_player->setTarget(selected);
}

void HUD::updateLead() {
    m_leadPoint.reset();
    m_leadTarget = Handle<WorldObject>();
    Ship* ship = m_player->ship();
    WorldObject* target = ship ? ship->targetObject() : nullptr;
    if (!target) return;
    for (const auto& hardpoint : ship->components().hardpoints()) {
        if (!hardpoint->weapon() || hardpoint->weapon()->type() != WeaponType::Gun) continue;
        HardpointAimHelper helper(hardpoint.get(), target, true, true);
        if (helper.isHittable() && hardpoint->inFieldOfAim(helper.point())) {
            m_leadPoint = helper.point();
            m_leadTarget = makeHandle(target);
            return;
        }
    }
}

bool HUD::leadIsLinedUp(const Ray& ray, const WorldObject& target) const {
    if (!m_leadPoint || m_leadTarget.get() != &target) return false;
    const glm::vec3 origin = m_player->cameraHead().position();
    const glm::vec3 direction = safeNormalize(*m_leadPoint - origin,
        m_player->cameraHead().orientation() * glm::vec3(0, 0, -1));
    return ray.intersects(Sphere(origin + direction * AimDistance, 0.25f));
}

void HUD::update(float deltaSec) {
    m_title.update(deltaSec);
    m_caption.update(deltaSec);
    m_message.update(deltaSec);
    if (!m_player->ship()) {
        m_contacts.clear();
    } else if (deltaSec > 0) {
        m_scanner->update(deltaSec, m_player->ship());
        m_contacts.clear();
        for (WorldObject* object : m_scanner->worldObjects()) {
            if (object->info().showOnHud()) m_contacts.push_back(makeHandle(object));
        }
    }
    updateLead();
}

void HUD::draw() {
    if (!m_drawHud || !m_view) return;
    m_painter->draw([&]() {
        const glm::vec4 clip = clipPoint(crosshairPosition());
        const glm::vec2 crosshair = glm::vec2(0.5f) + glm::vec2(clip.x, -clip.y) / (2 * clip.w);
        m_painter->crosshair(crosshair, 0.012f, m_firing ? glm::vec3(1) : Accent);
        for (auto& handle : m_contacts) {
            if (m_combatMarkers) break;
            WorldObject* object = handle.get();
            if (!object) continue;
            const auto marker = projectContactMarker(clipPoint(object->transform().position()));
            const bool selected = object == m_target.get();
            auto color = relationColor(FactionRelationType::Neutral);
            if (auto* ship = dynamic_cast<Ship*>(object)) {
                color = relationColor(ship->world()->factionMatrix().getRelationToPlayer(
                    ship->character()->faction()).type());
            }
            const float size = marker.onScreen ? markerSize(*object) : 0.025f;
            if (marker.onScreen) {
                m_painter->brackets(marker.position, size, color);
                if (selected) m_painter->outline({marker.position.x - size / m_painter->aspect(),
                    marker.position.y - size, size * 2 / m_painter->aspect(), size * 2}, color);
            } else {
                m_painter->arrow(marker.position, selected ? 0.03f : 0.018f, color);
            }
            const float y = glm::clamp(marker.position.y + size + 0.01f, 0.02f, 0.86f);
            m_painter->text(object->info().shieldStatus(), {marker.position.x, y},
                0.014f, color, 0.2f, FontAlign::CENTER);
        }
        if (m_leadPoint && !m_combatMarkers) {
            const auto marker = projectContactMarker(clipPoint(*m_leadPoint));
            if (marker.onScreen) {
                const bool aligned = m_leadTarget.valid() &&
                    leadIsLinedUp(Ray::fromTo(m_player->cameraHead().position(), crosshairPosition()),
                        *m_leadTarget.get());
                m_painter->crosshair(marker.position, 0.009f, Accent);
                if (aligned) m_painter->brackets(marker.position, 0.018f, Accent);
            }
        }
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
