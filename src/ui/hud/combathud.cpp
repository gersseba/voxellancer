#include "combathud.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <iomanip>
#include <sstream>

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include "resource/clusterloader.h"
#include "resource/worldobjectbuilder.h"
#include "ui/functionalcolor.h"
#include "ui/uifont.h"
#include "voxel/voxel.h"

namespace {
    const glm::vec3 Accent(0.30f, 0.83f, 0.90f), Muted(0.48f, 0.63f, 0.71f);
    const glm::vec3 PanelColor(0.035f, 0.065f, 0.10f), Surface(0.055f, 0.105f, 0.15f);
    const glm::vec3 Hostile(1.0f, 0.32f, 0.22f), Selected(1.0f, 0.82f, 0.30f);
    const glm::vec3 Destroyed(1.0f, 0.12f, 0.12f), Energy(0.65f, 0.65f, 1.0f);
    const glm::vec3 HullColor(0.45f, 0.95f, 0.45f);

    constexpr float ListX = 0.02f, ListWidth = 0.22f, RowHeight = 0.036f, HeaderHeight = 0.034f;
    constexpr float Bottom = 0.935f;
    constexpr std::size_t MaxRows = 6;
    constexpr float PanelWidth = 0.24f, PanelHeight = 0.33f;
    constexpr float PanelX = 1.0f - 0.02f - PanelWidth;

    std::string distanceText(float distance) {
        return std::to_string(static_cast<int>(std::lround(distance))) + " U";
    }
}

CombatHud::CombatHud() = default;
CombatHud::~CombatHud() = default;

const CombatHud::Layout& CombatHud::layout(const std::string& definitionKey) {
    const auto found = m_layouts.find(definitionKey);
    if (found != m_layouts.end()) return found->second;
    Layout result;
    std::vector<Voxel*> source;
    try {
        ClusterLoader().load(WorldObjectBuilder::clusterPath(definitionKey), &source);
    } catch (const std::exception&) {
    }
    glm::ivec3 low(0), high(0);
    for (std::size_t i = 0; i < source.size(); ++i) {
        const Voxel* voxel = source[i];
        const uint32_t color = functionalVoxelColor(*voxel);
        result.voxels.push_back({voxel->cell(), glm::vec3(
            (color >> 16 & 0xFF) / 255.0f, (color >> 8 & 0xFF) / 255.0f, (color & 0xFF) / 255.0f)});
        low = i == 0 ? voxel->cell() : glm::min(low, voxel->cell());
        high = i == 0 ? voxel->cell() : glm::max(high, voxel->cell());
    }
    for (Voxel* voxel : source) delete voxel;
    result.center = glm::vec3(low + high) * 0.5f;
    result.radius = std::max(glm::length(glm::vec3(high - low) + 1.0f) * 0.5f, 1.0f);
    return m_layouts.emplace(definitionKey, std::move(result)).first->second;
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

namespace { constexpr float OwnShipOverlapRange = 40.0f; }

void CombatHud::drawMarkers(const CombatHudFrame& frame) {
    for (const auto& contact : frame.contacts) {
        const bool selected = frame.selected && *frame.selected == contact.id;
        const glm::vec3 color = selected ? Selected : Hostile;
        // Only contacts that could be hidden by the chase-camera ship are moved off it.
        const glm::vec2 position = contact.distance < OwnShipOverlapRange ? clearOfOwnShip(contact.screen) : contact.screen;
        const bool moved = position != contact.screen;
        if (contact.onScreen && !moved) {
            const float size = selected ? 0.05f : 0.022f;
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
    const Layout& shape = layout(ship.definitionKey);
    if (shape.voxels.empty()) return;
    std::unordered_map<std::uint64_t, float> alive;
    const auto key = [](glm::ivec3 c) {
        return (static_cast<std::uint64_t>(c.x & 0xFFFFF) << 40) |
            (static_cast<std::uint64_t>(c.y & 0xFFFFF) << 20) | static_cast<std::uint64_t>(c.z & 0xFFFFF);
    };
    for (const auto& voxel : *ship.voxels) {
        alive[key(voxel.cell)] = voxel.maxHP > 0 ? glm::clamp(voxel.hp / voxel.maxHP, 0.0f, 1.0f) : 1.0f;
    }

    const float yaw = static_cast<float>(glfwGetTime()) * 0.35f, tilt = 0.55f;
    const float c = std::cos(yaw), s = std::sin(yaw);
    struct Projected { glm::vec2 screen; float nearness; glm::vec3 color; float alpha; };
    std::vector<Projected> projected;
    projected.reserve(shape.voxels.size());
    for (const auto& voxel : shape.voxels) {
        const glm::vec3 p = glm::vec3(voxel.cell) - shape.center;
        const float x = p.x * c + p.z * s, z = -p.x * s + p.z * c;
        const auto it = alive.find(key(voxel.cell));
        const bool present = it != alive.end();
        // Damaged voxels dim towards the hull colour; destroyed ones glow red.
        const glm::vec3 color = present ? voxel.color * (0.45f + 0.55f * it->second) : Destroyed;
        projected.push_back({{x, p.y * std::cos(tilt) - z * std::sin(tilt)},
            z * std::cos(tilt) + p.y * std::sin(tilt), color, present ? 1.0f : 0.55f});
    }
    std::sort(projected.begin(), projected.end(),
        [](const auto& a, const auto& b) { return a.nearness < b.nearness; });

    const float unit = std::min(area.w, area.z * m_aspect) / (2.0f * shape.radius);
    const glm::vec2 middle(area.x + area.z * 0.5f, area.y + area.w * 0.5f);
    const float size = unit * 1.15f;
    for (const auto& voxel : projected) {
        const glm::vec2 p = middle + glm::vec2(voxel.screen.x * unit / m_aspect, -voxel.screen.y * unit);
        rectangle({p.x - size / m_aspect * 0.5f, p.y - size * 0.5f, size / m_aspect, size},
            voxel.color, voxel.alpha);
    }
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
        drawMarkers(frame);
        drawList(frame);
        drawPanel(frame);
        drawOwnStatus(frame.own);
    });
}
