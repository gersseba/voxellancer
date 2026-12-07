#include "conquestmap.h"
#include "conqueststation.h"

#include <algorithm>
#include <cmath>

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glow/Buffer.h>
#include <glow/Program.h>
#include <glow/VertexArrayObject.h>
#include <glow/VertexAttributeBinding.h>

#include "campaign/conquest/conquestsession.h"
#include "display/rendering/screenquad.h"
#include "display/rendering/shaderloader.h"
#include "conquestmapspace.h"
#include "ui/uifont.h"

namespace conquest {

namespace {
    const glm::vec3 Accent(0.30f, 0.83f, 0.90f), Muted(0.48f, 0.63f, 0.71f), White(0.92f);
    const glm::vec3 Panel(0.035f, 0.065f, 0.10f);
    constexpr float PickRadius = 0.045f;

    glm::vec3 mapColor(FactionId faction) {
        return faction == PlayerFaction ? Accent : factionColor(faction);
    }

    glm::vec3 stanceColor(float standing) {
        const auto stance = stanceOf(standing);
        return stance == Stance::Hostile ? glm::vec3(0.95f, 0.32f, 0.28f)
            : stance == Stance::Unfriendly ? glm::vec3(0.98f, 0.66f, 0.25f)
            : stance == Stance::Neutral ? glm::vec3(0.7f) : glm::vec3(0.4f, 0.9f, 0.55f);
    }

    glm::vec2 windowSize() {
        int w = 0, h = 0;
        if (GLFWwindow* window = glfwGetCurrentContext()) glfwGetWindowSize(window, &w, &h);
        return {std::max(w, 1), std::max(h, 1)};
    }

    float aspect() {
        const auto size = windowSize();
        return size.x / size.y;
    }

    mapspace::Frame frameOf(const ConquestSession& session) { return {session.viewCenter(), session.viewZoom()}; }

    glm::vec2 point(glm::vec2 position, const mapspace::Frame& frame) { return mapspace::toScreen(position, aspect(), frame); }

    // Stations, yards and moons only exist on screen while their planet is in focus.
    bool shown(const ConquestWorld& world, const Node& node, NodeId focus) {
        const auto* parent = world.node(node.orbit.parent);
        return !parent || parent->kind != NodeKind::Planet || focus == parent->id;
    }

    // The sun is scenery; everything else shown can be sailed to.
    std::optional<NodeId> pick(const ConquestSession& session, glm::vec2 pointer) {
        const auto& world = session.world();
        const auto frame = frameOf(session);
        std::optional<NodeId> best;
        float bestDistance = 1e9f;
        for (const auto& entry : world.nodes()) {
            const auto& node = entry.second;
            if (node.kind == NodeKind::Sun || !shown(world, node, session.focus())) continue;
            const float reach = std::max(PickRadius, node.radius * mapspace::Scale * frame.zoom);
            const auto delta = (point(node.position, frame) - pointer) * glm::vec2(aspect(), 1.0f);
            if (const float distance = glm::length(delta); distance < reach && distance < bestDistance) {
                bestDistance = distance;
                best = entry.first;
            }
        }
        return best;
    }

    // Header and footer strips belong to the text, not the map.
    bool onMap(glm::vec2 pointer) { return pointer.y > 0.13f && pointer.y < 0.81f; }

    const glm::vec4 LeaveButton(0.76f, 0.035f, 0.20f, 0.05f);

    bool overLeave(glm::vec2 pointer) {
        return pointer.x >= LeaveButton.x && pointer.x <= LeaveButton.x + LeaveButton.z &&
            pointer.y >= LeaveButton.y && pointer.y <= LeaveButton.y + LeaveButton.w;
    }

    void orbitLines(const ConquestSession& session, std::vector<glm::vec2>& lines) {
        constexpr int Segments = 96;
        const auto& world = session.world();
        const auto frame = frameOf(session);
        for (const auto& entry : world.nodes()) {
            const auto& orbit = entry.second.orbit;
            if (orbit.radiusX <= 0 || !shown(world, entry.second, session.focus())) continue;
            const glm::vec2 center = orbit.parent ? world.node(orbit.parent)->position : glm::vec2(0);
            glm::vec2 previous;
            for (int i = 0; i <= Segments; ++i) {
                const float angle = 6.2831853f * float(i) / float(Segments);
                const auto screen = point(center + glm::vec2(std::cos(angle) * orbit.radiusX, std::sin(angle) * orbit.radiusY), frame);
                const glm::vec2 ndc(screen.x * 2 - 1, 1 - screen.y * 2);
                if (i > 0) {
                    lines.push_back(previous);
                    lines.push_back(ndc);
                }
                previous = ndc;
            }
        }
    }
}

ConquestMap::ConquestMap(std::function<void()> engage):
    m_engage(std::move(engage)), m_quad(new ScreenQuad()) {}

ConquestMap::~ConquestMap() = default;

void ConquestMap::beforeContextDestroy() {
    m_panel = nullptr; m_wire = nullptr; m_buffer = nullptr; m_array = nullptr;
}

void ConquestMap::initialize() {
    m_panel = new glow::Program();
    m_panel->attach(createShaderFromFile(GL_VERTEX_SHADER, "data/shader/hud/hudoverlay.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER, "data/shader/hud/hudoverlay.frag"));
    m_wire = new glow::Program();
    m_wire->attach(createShaderFromFile(GL_VERTEX_SHADER, "data/shader/ui/wire.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER, "data/shader/ui/wire.frag"));
    m_buffer = new glow::Buffer(GL_ARRAY_BUFFER);
    m_array = new glow::VertexArrayObject();
    auto* binding = m_array->binding(0);
    binding->setAttribute(0);
    binding->setBuffer(m_buffer, 0, sizeof(glm::vec2));
    binding->setFormat(2, GL_FLOAT, GL_FALSE, 0);
    m_array->enable(0);
}

void ConquestMap::rectangle(glm::vec4 b, glm::vec3 color, float opacity) {
    m_panel->use();
    m_panel->setUniform("panelBounds", glm::vec4(b.x * 2 - 1, 1 - (b.y + b.w) * 2, b.z * 2, b.w * 2));
    m_panel->setUniform("panelColor", color);
    m_panel->setUniform("panelOpacity", opacity);
    m_quad->draw();
}

void ConquestMap::text(const std::string& value, glm::vec2 position, float height,
    glm::vec3 color, float width) {
    UiFont::instance()->drawScreen(value, position, height, glm::vec4(color, 1), FontAlign::LEFT, width);
}

void ConquestMap::drawLines(glm::vec4 color) {
    m_wire->use();
    m_wire->setUniform("lineColor", color);
    m_buffer->setData(m_lines.size() * sizeof(glm::vec2), m_lines.data(), GL_DYNAMIC_DRAW);
    m_array->drawArrays(GL_LINES, 0, static_cast<GLsizei>(m_lines.size()));
}

bool ConquestMap::key(int key, ConquestSession& session) {
    if (session.mode() == ConquestSession::Mode::Docked)
        return m_station && m_station->key(key, session);
    if (session.mode() == ConquestSession::Mode::Map && key == GLFW_KEY_D) return session.dock();
    if (session.mode() == ConquestSession::Mode::Map && key == GLFW_KEY_L) return session.leaveFocus();
    if (key == GLFW_KEY_F) {
        m_showStanding = !m_showStanding;
        return true;
    }
    if (session.mode() == ConquestSession::Mode::Briefing && key == GLFW_KEY_R) {
        session.retreat();
        return true;
    }
    if (key != GLFW_KEY_ENTER && key != GLFW_KEY_SPACE) return false;
    switch (session.mode()) {
    case ConquestSession::Mode::Briefing: m_engage(); return true;
    case ConquestSession::Mode::Report:
    case ConquestSession::Mode::Ended: session.acknowledge(); return true;
    default: return false;
    }
}

bool ConquestMap::mouse(int button, int action, glm::vec2 pointer, ConquestSession& session) {
    if (session.mode() == ConquestSession::Mode::Docked)
        return !m_station || m_station->mouse(button, action, pointer, session);
    if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS) return true;
    if (session.mode() == ConquestSession::Mode::Map) {
        if (session.focus() && overLeave(pointer)) session.leaveFocus();
        else if (const auto node = pick(session, pointer)) session.travel(*node);
        else if (onMap(pointer)) session.travelTo(mapspace::fromScreen(pointer, aspect(), frameOf(session)));
    } else {
        key(GLFW_KEY_ENTER, session);
    }
    return true;
}

// Your standing with every major faction (and which sub factions belong to it), -100..100.
void ConquestMap::drawStanding(const ConquestSession& session) {
    const auto majors = majorFactions();
    const float top = 0.17f, rowHeight = 0.105f;
    rectangle({0.66f, top - 0.03f, 0.32f, 0.04f + rowHeight * majors.size()}, Panel, 0.94f);
    text("STANDING", {0.68f, top - 0.012f}, 0.02f, White, 0.2f);
    float y = top + 0.03f;
    for (const auto major : majors) {
        const float value = session.standing(major);
        const auto color = stanceColor(value);
        text(factionName(major), {0.68f, y}, 0.016f, mapColor(major), 0.28f);
        text(stanceName(stanceOf(value)), {0.68f, y + 0.026f}, 0.013f, color, 0.14f);
        // The bar runs from the middle: left for bad standing, right for good.
        const float bar = 0.12f, middle = 0.88f;
        rectangle({middle - bar, y + 0.028f, bar * 2, 0.01f}, {0.12f, 0.17f, 0.22f}, 1.0f);
        const float length = bar * value / MaxStanding;
        rectangle({length < 0 ? middle + length : middle, y + 0.028f, std::abs(length), 0.01f}, color, 1.0f);
        std::string subs;
        for (const auto sub : subFactions(major)) subs += (subs.empty() ? "" : "  /  ") + std::string(factionName(sub));
        text(subs, {0.68f, y + 0.05f}, 0.0105f, Muted, 0.29f);
        y += rowHeight;
    }
}

void ConquestMap::draw(ConquestSession& session) {
    if (session.mode() == ConquestSession::Mode::Docked) {
        if (!m_station) m_station = std::make_unique<ConquestStation>();
        m_station->draw(session);
        return;
    }
    GLint program, array, buffer, sourceRgb, destinationRgb, sourceAlpha, destinationAlpha;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &array);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &buffer);
    glGetIntegerv(GL_BLEND_SRC_RGB, &sourceRgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &destinationRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &sourceAlpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &destinationAlpha);
    if (!m_panel) initialize();
    const bool depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND),
        cull = glIsEnabled(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    const auto& world = session.world();
    const auto frame = frameOf(session);
    double cursorX = 0, cursorY = 0;
    glfwGetCursorPos(glfwGetCurrentContext(), &cursorX, &cursorY);
    const auto size = windowSize();
    const glm::vec2 pointer(cursorX / size.x, cursorY / size.y);

    // The voxel map is rendered behind this overlay; only the text strips get a backing.
    rectangle({0, 0, 1, 0.13f}, {0.01f, 0.025f, 0.05f}, 0.72f);
    rectangle({0, 0.81f, 1, 0.19f}, {0.01f, 0.025f, 0.05f}, 0.72f);
    text("CONQUEST", {0.07f, 0.06f}, 0.04f, Accent, 0.5f);
    if (session.focus()) {
        text(world.node(session.focus())->name, {0.40f, 0.075f}, 0.026f, White, 0.30f);
        const bool over = overLeave(pointer) && session.mode() == ConquestSession::Mode::Map;
        rectangle(LeaveButton, over ? Accent * 0.55f : Panel, 0.95f);
        rectangle({LeaveButton.x, LeaveButton.y, LeaveButton.z, 0.003f}, Accent);
        text("L  SOLAR SYSTEM", {LeaveButton.x + 0.02f, LeaveButton.y + 0.014f}, 0.018f, over ? White : Accent, 0.17f);
    }
    text(session.mode() == ConquestSession::Mode::Map ? "LIVE" : "WORLD PAUSED",
        {0.07f, 0.115f}, 0.014f, session.mode() == ConquestSession::Mode::Map ? Accent : Muted, 0.15f);

    // Orbits first, so the course and the markers sit on top.
    m_lines.clear();
    orbitLines(session, m_lines);
    drawLines({0.35f, 0.55f, 0.68f, 0.8f});

    const auto fleet = session.playerFleet();
    if (fleet) {
        const auto* ours = world.fleet(*fleet);
        if (ours->moving) {
            const auto goal = point(ours->follow ? world.node(ours->follow)->position : ours->destination, frame);
            const auto from = point(ours->position, frame);
            m_lines = {{from.x * 2 - 1, 1 - from.y * 2}, {goal.x * 2 - 1, 1 - goal.y * 2}};
            drawLines({0.30f, 0.9f, 1.0f, 0.95f});
            if (!ours->follow) rectangle({goal.x - 0.004f, goal.y - 0.006f, 0.008f, 0.012f}, Accent, 0.9f);
        }
    }

    for (const auto& entry : world.fleets()) {
        const auto& ship = entry.second;
        const auto p = point(ship.position, frame);
        const bool ours = fleet && entry.first == *fleet;
        const float rx = 0.02f * size.y / size.x;
        text((ours ? "YOU x" : "x") + std::to_string(static_cast<int>(std::lround(ship.strength))),
            {p.x + rx, p.y - 0.012f}, 0.018f, ours ? Accent : mapColor(ship.faction), 0.1f);
    }

    text(session.message(), {0.07f, 0.84f}, 0.018f, session.mode() == ConquestSession::Mode::Ended
        ? glm::vec3(1, 0.5f, 0.4f) : White, 0.86f);
    const char* hint = session.focus() ? "CLICK A STATION, MOON OR PLANET TO SAIL   D DOCK   L SOLAR SYSTEM   F STANDING   P MENU"
        : "CLICK A PLANET OR ANY POINT TO SAIL   D DOCK   F STANDING   P MENU";
    if (session.mode() == ConquestSession::Mode::Map)
        if (const auto hovered = pick(session, pointer)) {
            const auto* node = world.node(*hovered);
            std::string owner = node->owner ? std::string(" / ") + factionName(node->owner) : std::string();
            if (majorFaction(node->owner) && majorFaction(node->owner) != PlayerFaction)
                owner += std::string(" / ") + stanceName(stanceOf(session.standing(node->owner)));
            text(node->name + owner, {0.07f, 0.875f}, 0.016f, mapColor(node->owner), 0.7f);
        }
    if (m_showStanding) drawStanding(session);
    if (session.mode() == ConquestSession::Mode::Briefing) hint = "ENTER / CLICK  LAUNCH COMBAT   R RETREAT";
    if (session.mode() == ConquestSession::Mode::Report) hint = "ENTER / CLICK  BACK TO MAP";
    if (session.mode() == ConquestSession::Mode::Ended) hint = "ENTER / CLICK  NEW CAMPAIGN";
    text(hint, {0.07f, 0.92f}, 0.014f, Muted, 0.86f);

    if (const auto* brief = session.briefing();
        brief && session.mode() == ConquestSession::Mode::Briefing) {
        rectangle({0.28f, 0.34f, 0.44f, 0.26f}, Panel, 0.97f);
        rectangle({0.28f, 0.34f, 0.44f, 0.004f}, {0.95f, 0.32f, 0.28f});
        text("CONTACT AT " + brief->place, {0.30f, 0.37f}, 0.026f, White, 0.40f);
        text("HOSTILE: " + brief->enemy + " x" + std::to_string(brief->hostiles), {0.30f, 0.44f}, 0.02f,
            glm::vec3(0.95f, 0.45f, 0.4f), 0.40f);
        text("ESCORTS: " + std::to_string(brief->allies), {0.30f, 0.48f}, 0.02f, Accent, 0.40f);
        text("ENTER ENGAGE   R RETREAT", {0.30f, 0.54f}, 0.018f, Muted, 0.40f);
    }

    glUseProgram(program);
    glBindVertexArray(array);
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    glBlendFuncSeparate(sourceRgb, destinationRgb, sourceAlpha, destinationAlpha);
    if (depth) glEnable(GL_DEPTH_TEST);
    if (!blend) glDisable(GL_BLEND);
    if (cull) glEnable(GL_CULL_FACE);
}

}
