#include "combathud.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <exception>
#include <iomanip>
#include <limits>
#include <sstream>

#include <GLFW/glfw3.h>

#include "resource/worldobjectbuilder.h"
#include "ui/contactmarker.h"
#include "ui/uifont.h"
#include "ai/doctrine.h"
#include "utils/vec3hash.h"

namespace {
    const glm::vec3 Accent(0.30f, 0.83f, 0.90f), Muted(0.48f, 0.63f, 0.71f);
    const glm::vec3 PanelColor(0.035f, 0.065f, 0.10f), Surface(0.055f, 0.105f, 0.15f);
    const glm::vec3 Hostile(1.0f, 0.32f, 0.22f), Selected(1.0f, 0.82f, 0.30f);
    const glm::vec3 Friend(0.42f, 0.88f, 0.52f);
    const glm::vec3 Energy(0.65f, 0.65f, 1.0f);
    constexpr uint32_t Destroyed = 0xFF1F1F;
    const glm::vec3 HullColor(0.45f, 0.95f, 0.45f);

    constexpr float ListX = 0.02f, ListWidth = 0.22f, RowHeight = 0.036f, HeaderHeight = 0.034f;
    constexpr float Bottom = 0.935f;
    constexpr std::size_t MaxRows = 6;
    constexpr float PanelWidth = 0.24f, PanelHeight = 0.33f;
    constexpr float PanelX = 1.0f - 0.02f - PanelWidth;
    constexpr float MarkerSize = 0.022f;

    std::string distanceText(float distance) {
        return std::to_string(static_cast<int>(std::lround(distance))) + " U";
    }
}

CombatHud::CombatHud() = default;
CombatHud::~CombatHud() = default;

const ShipModel& CombatHud::model(const std::string& definitionKey) {
    const auto found = m_models.find(definitionKey);
    if (found != m_models.end()) return found->second;
    ShipModel result;
    try {
        result = ShipModel::load(WorldObjectBuilder::clusterPath(definitionKey));
    } catch (const std::exception&) {
        // A ship without a readable model leaves its panel empty.
    }
    return m_models.emplace(definitionKey, std::move(result)).first->second;
}

std::vector<ShipPreview::Cell> CombatHud::damageCells(const ShipModel& model,
    const std::vector<voxellancer::protocol::EntityVoxelState>& voxels) {
    std::unordered_map<glm::ivec3, float> health;
    for (const auto& voxel : voxels)
        health[voxel.cell] = voxel.maxHP > 0 ? glm::clamp(voxel.hp / voxel.maxHP, 0.0f, 1.0f) : 1.0f;
    std::vector<ShipPreview::Cell> cells;
    cells.reserve(model.voxels.size());
    for (const auto& voxel : model.voxels) {
        const auto alive = health.find(voxel.cell);
        if (alive == health.end()) {
            cells.push_back({voxel.cell, Destroyed, true});
            continue;
        }
        const float brightness = 0.45f + 0.55f * alive->second;
        uint32_t color = 0;
        for (int shift : {16, 8, 0})
            color |= static_cast<uint32_t>((voxel.functional >> shift & 0xFF) * brightness) << shift;
        cells.push_back({voxel.cell, color});
    }
    return cells;
}

void CombatHud::rectangle(glm::vec4 b, glm::vec3 color, float opacity) {
    m_painter.rectangle(b, color, opacity);
}

void CombatHud::outline(glm::vec4 b, glm::vec3 color, float opacity) {
    m_painter.outline(b, color, opacity);
}

void CombatHud::bar(glm::vec4 b, float fraction, glm::vec3 color) {
    m_painter.bar(b, fraction, color);
}

void CombatHud::text(const std::string& value, glm::vec2 position, float height, glm::vec3 color,
    float width, bool right) {
    m_painter.text(value, position, height, color, width,
        right ? FontAlign::RIGHT : FontAlign::LEFT);
}

void CombatHud::brackets(glm::vec2 c, float halfHeight, glm::vec3 color) {
    m_painter.brackets(c, halfHeight, color);
}

void CombatHud::arrow(glm::vec2 position, float size, glm::vec3 color) {
    m_painter.arrow(position, size, color);
}

glm::vec2 CombatHud::clearOfOwnShip(glm::vec2 position) {
    // A third-person combat ship occupies the lower centre; keep target graphics outside it.
    const glm::vec4 safe{0.34f, 0.42f, 0.32f, 0.40f};
    if (position.x < safe.x || position.x > safe.x + safe.z ||
        position.y < safe.y || position.y > safe.y + safe.w) return position;
    const float left = position.x - safe.x, right = safe.x + safe.z - position.x;
    const float top = position.y - safe.y, bottom = safe.y + safe.w - position.y;
    const float nearest = std::min(std::min(left, right), std::min(top, bottom));
    if (nearest == left) position.x = safe.x - 0.018f;
    else if (nearest == right) position.x = safe.x + safe.z + 0.018f;
    else if (nearest == top) position.y = safe.y - 0.018f;
    else position.y = safe.y + safe.w + 0.018f;
    return position;
}

std::optional<voxellancer::protocol::EntityId> CombatHud::contactAt(
    const std::vector<CombatHudContact>& contacts, glm::vec2 pointer, float aspect) {
    std::optional<voxellancer::protocol::EntityId> result;
    float smallest = std::numeric_limits<float>::infinity();
    const auto consider = [&](const CombatHudContact& contact, glm::vec2 position, float size) {
        const ContactMarker marker{position, contact.onScreen, false};
        if (contactMarkerContains(marker, pointer, size, aspect) && size < smallest) {
            result = contact.id;
            smallest = size;
        }
    };
    for (const auto& contact : contacts) {
        consider(contact, clearOfOwnShip(contact.screen), MarkerSize);
        if (contact.onScreen) consider(contact, contact.screen, std::max(contact.halfSize, MarkerSize));
    }
    return result;
}
namespace { constexpr float OwnShipOverlapRange = 40.0f; }

void CombatHud::drawAim(const CombatHudFrame& frame) {
    const glm::vec3 color(0.56f, 0.95f, 1.0f);
    // Single lines are too thin to see, more so with supersampling.
    constexpr float Step = 0.0013f; // Of the clip space height.
    std::vector<glm::vec2> shifted(frame.ghost.size());
    for (const glm::vec2 offset : {glm::vec2(0, 0), glm::vec2(1, 0), glm::vec2(-1, 0), glm::vec2(0, 1), glm::vec2(0, -1)}) {
        std::transform(frame.ghost.begin(), frame.ghost.end(), shifted.begin(), [&](const glm::vec2& point) {
            return point + offset * glm::vec2(Step / m_aspect, Step);
        });
        m_painter.lines(shifted, glm::vec4(color, frame.ghostOpacity));
    }
    if (frame.aimed) m_painter.brackets(*frame.aimed, 0.018f, color);
}

std::string CombatHud::crewLosses(const ShipModel& model,
        const std::vector<voxellancer::protocol::EntityVoxelState>& voxels, std::uint32_t emptyStations) {
    std::array<unsigned, CrewRoleCount> posts{}, alive{};
    for (const auto& voxel : model.voxels) {
        if (voxel.part != ShipModel::Part::Crew) continue;
        if (voxel.station >= 0 && voxel.station < 32 && (emptyStations >> voxel.station & 1u)) continue;
        const auto role = static_cast<std::size_t>(voxel.role);
        ++posts[role];
        alive[role] += std::any_of(voxels.begin(), voxels.end(),
            [&](const auto& state) { return state.cell == voxel.cell; });
    }
    std::string losses;
    for (std::size_t role = 0; role < CrewRoleCount; ++role) {
        if (alive[role] == posts[role]) continue;
        losses += (losses.empty() ? "" : "  ") + std::string(CrewRoleNames[role]);
        if (posts[role] > 1) losses += " " + std::to_string(alive[role]) + "/" + std::to_string(posts[role]);
    }
    return losses.empty() ? losses : "LOST: " + losses;
}

void CombatHud::rankMarks(unsigned marks, glm::vec2 position, float height, glm::vec3 color) {
    const float width = 0.3f * height / m_aspect;
    for (unsigned i = 0; i < marks; ++i)
        rectangle({position.x - width * (1.0f + 1.8f * static_cast<float>(i)), position.y, width, height}, color);
}

void CombatHud::drawMarkers(const CombatHudFrame& frame) {
    // Friends are marked small and green, under everything that says something about the enemy.
    for (const auto& ally : frame.allies) {
        const glm::vec2 p = ally.screen;
        if (!ally.onScreen) {
            arrow(p, 0.012f, Friend);
            continue;
        }
        const float half = 0.017f / m_aspect;
        rectangle({p.x - half, p.y - 0.036f, half * 2, 0.003f}, Friend * 0.35f, 0.8f);
        rectangle({p.x - half, p.y - 0.036f, half * 2 * glm::clamp(ally.hull, 0.0f, 1.0f), 0.003f}, Friend, 0.95f);
        text(ally.name + " " + distanceText(ally.distance), {p.x - half, p.y - 0.054f}, 0.0115f, Friend, 0.16f);
    }
    for (const auto& contact : frame.contacts) {
        const bool selected = frame.selected && *frame.selected == contact.id;
        const glm::vec3 color = selected ? Selected : Hostile;
        // Only contacts that could be hidden by the chase-camera ship are moved off it.
        const glm::vec2 position = contact.distance < OwnShipOverlapRange ? clearOfOwnShip(contact.screen) : contact.screen;
        const bool moved = position != contact.screen;
        if (contact.onScreen && !moved) {
            const float size = selected ? 0.05f : MarkerSize;
            brackets(position, size, color);
            if (selected) {
                text(contact.name + "  " + distanceText(contact.distance),
                    {position.x - 0.12f, position.y + size + 0.012f}, 0.017f, color, 0.24f);
            }
        } else {
            arrow(position, selected ? 0.034f : 0.018f, color);
            if (selected && moved) {
                text(contact.name + "  " + distanceText(contact.distance),
                    {position.x - 0.1f, position.y - 0.035f}, 0.015f, color, 0.2f);
            }
        }
    }
}

void CombatHud::drawList(const CombatHudFrame& frame) {
    const std::size_t rows = m_listMinimized ? 0 : std::min(frame.contacts.size(), MaxRows);
    const float height = HeaderHeight + rows * RowHeight + (rows ? 0.008f : 0.0f);
    const float top = Bottom - height;
    rectangle({ListX, top, ListWidth, height}, PanelColor, 0.78f);
    rectangle({ListX, top, 0.004f / m_aspect * 2, height}, Hostile);
    text("HOSTILES " + std::to_string(frame.contacts.size()),
        {ListX + 0.012f, top + 0.009f}, 0.015f, Hostile, 0.12f);
    text(m_listMinimized ? "L SHOW" : "L HIDE", {ListX + ListWidth - 0.01f, top + 0.011f},
        0.012f, Muted, 0.09f, true);
    for (std::size_t i = 0; i < rows; ++i) {
        const auto& contact = frame.contacts[i];
        const bool selected = frame.selected && *frame.selected == contact.id;
        const float y = top + HeaderHeight + i * RowHeight;
        const glm::vec3 color = selected ? Selected : glm::vec3(0.9f);
        if (selected) {
            rectangle({ListX + 0.004f, y, ListWidth - 0.004f, RowHeight - 0.003f}, Selected * 0.3f, 0.8f);
        }
        text(std::to_string(i + 1) + " " + contact.name, {ListX + 0.014f, y + 0.007f}, 0.015f, color, 0.13f);
        text(distanceText(contact.distance), {ListX + ListWidth - 0.01f, y + 0.007f}, 0.013f,
            selected ? Selected : Muted, 0.07f, true);
        rankMarks(contact.pilotMarks, {ListX + ListWidth - 0.062f, y + 0.008f}, 0.011f, color);
        const float barWidth = ListWidth - 0.024f;
        bar({ListX + 0.014f, y + RowHeight - 0.011f, barWidth, 0.004f}, contact.hull, Hostile);
    }
    if (frame.contacts.size() > rows && rows) {
        text("+" + std::to_string(frame.contacts.size() - rows) + " MORE",
            {ListX + 0.014f, top - 0.022f}, 0.012f, Muted, 0.1f);
    }
}

void CombatHud::drawShip(const CombatHudShip& ship, glm::vec4 area) {
    if (ship.definitionKey.empty() || !ship.voxels) return;
    m_preview.show(damageCells(model(ship.definitionKey), *ship.voxels));
    m_preview.view.area = area;
    m_preview.view.aspect = m_aspect;
    m_preview.view.orientation = ShipView::turned(static_cast<float>(glfwGetTime()) * 0.35f, 0.55f);
    m_preview.draw();
}

void CombatHud::drawPanel(const CombatHudFrame& frame) {
    const bool own = m_showOwn || !frame.target;
    const CombatHudShip& ship = own ? frame.own : *frame.target;
    const glm::vec3 accent = own ? Accent : Hostile;
    const float height = m_panelMinimized ? HeaderHeight : PanelHeight;
    const float top = Bottom - height;
    rectangle({PanelX, top, PanelWidth, height}, PanelColor, 0.78f);
    rectangle({PanelX + PanelWidth - 0.004f / m_aspect * 2, top, 0.004f / m_aspect * 2, height}, accent);
    text((own ? "YOUR SHIP" : "TARGET") + std::string(own && ship.title.empty() ? "" : " - ") + ship.title,
        {PanelX + 0.012f, top + 0.009f}, 0.015f, accent, 0.15f);
    text(m_panelMinimized ? "V SHOW" : "V HIDE", {PanelX + PanelWidth - 0.014f, top + 0.011f},
        0.012f, Muted, 0.08f, true);
    if (m_panelMinimized) return;

    const glm::vec4 area{PanelX + 0.01f, top + HeaderHeight + 0.004f, PanelWidth - 0.02f, 0.19f};
    outline(area, Surface * 2.0f);
    drawShip(ship, area);
    if (ship.pilotMarks > 0 && ship.pilotMarks <= PilotRankCount) {
        std::string rank = PilotRankNames[ship.pilotMarks - 1];
        std::transform(rank.begin(), rank.end(), rank.begin(), [](unsigned char c) { return std::toupper(c); });
        text(rank + " PILOT", {area.x + 0.008f, area.y + 0.008f}, 0.013f, accent, 0.15f);
        rankMarks(ship.pilotMarks, {area.x + area.z - 0.008f, area.y + 0.008f}, 0.013f, accent);
    }
    if (ship.voxels && !ship.definitionKey.empty()) {
        const auto losses = crewLosses(model(ship.definitionKey), *ship.voxels, ship.emptyStations);
        if (!losses.empty()) text(losses, {area.x + 0.008f, area.y + area.w - 0.046f}, 0.012f, glm::vec3(1, 0.72f, 0.3f), area.z - 0.016f);
    }
    if (!frame.target && !own) return;
    text(frame.target ? "B  " + std::string(own ? "SHOW TARGET" : "SHOW OWN SHIP") : "NO TARGET",
        {area.x + 0.008f, area.y + area.w - 0.026f}, 0.012f, Muted, 0.2f);

    float y = area.y + area.w + 0.012f;
    const auto row = [&](const char* label, float value, glm::vec3 color) {
        text(label, {PanelX + 0.012f, y}, 0.013f, Muted, 0.06f);
        bar({PanelX + 0.075f, y + 0.003f, PanelWidth - 0.075f - 0.14f, 0.012f}, value, color);
        text(std::to_string(static_cast<int>(std::lround(glm::clamp(value, 0.0f, 1.0f) * 100))) + "%",
            {PanelX + PanelWidth - 0.012f, y}, 0.013f, glm::vec3(1), 0.05f, true);
        y += 0.026f;
    };
    row("HULL", ship.hull, HullColor);
    row("SHIELD", ship.shield, Accent);
    if (ship.hasEnergy) row("ENERGY", ship.energy, Energy);
}

void CombatHud::drawOwnStatus(const CombatHudShip& own) {
    const float width = 0.28f, x = 0.5f - width / 2, rows = (own.hasEnergy ? 3.0f : 2.0f) + (own.rocketRounds ? 1.0f : 0.0f);
    const float height = 0.012f + rows * 0.026f;
    const float top = Bottom - height;
    rectangle({x, top, width, height}, PanelColor, 0.78f);
    float y = top + 0.008f;
    const auto row = [&](const char* label, float value, glm::vec3 color) {
        text(label, {x + 0.012f, y}, 0.013f, Muted, 0.06f);
        bar({x + 0.075f, y + 0.003f, width - 0.075f - 0.06f, 0.012f}, value, color);
        text(std::to_string(static_cast<int>(std::lround(glm::clamp(value, 0.0f, 1.0f) * 100))) + "%",
            {x + width - 0.012f, y}, 0.013f, glm::vec3(1), 0.05f, true);
        y += 0.026f;
    };
    row("SHIELD", own.shield, Accent);
    row("HULL", own.hull, HullColor);
    if (own.hasEnergy) row("ENERGY", own.energy, own.energy < 0.25f ? glm::vec3(1, 0.72f, 0.3f) : Energy);
    if (own.voxels && !own.definitionKey.empty()) {
        const auto losses = crewLosses(model(own.definitionKey), *own.voxels, own.emptyStations);
        if (!losses.empty()) text(losses, {x + 0.012f, top - 0.022f}, 0.014f, glm::vec3(1, 0.72f, 0.3f), width);
    }
    if (own.rocketRounds) {
        const bool ready = own.rocketReady >= 1.0f;
        text("ROCKETS", {x + 0.012f, y}, 0.013f, Muted, 0.06f);
        bar({x + 0.075f, y + 0.003f, width - 0.075f - 0.06f, 0.012f}, own.rocketReady, ready ? Accent : glm::vec3(1, 0.72f, 0.3f));
        text(std::to_string(own.rocketRounds), {x + width - 0.012f, y}, 0.013f, glm::vec3(1), 0.05f, true);
    }
}

void CombatHud::draw(const CombatHudFrame& frame) {
    m_painter.draw([&]() {
        m_aspect = m_painter.aspect();
        drawAim(frame);
        drawMarkers(frame);
        drawList(frame);
        drawPanel(frame);
        drawOwnStatus(frame.own);
    });
}
