#include "conquestmap.h"
#include "conqueststation.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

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
    constexpr float ZoomStep = 1.25f;
    constexpr float PickRadius = 0.045f, FleetPickRadius = 0.035f;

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

    // The sun is scenery; everything else shown can be sailed to.
    std::optional<NodeId> pick(const ConquestSession& session, glm::vec2 pointer) {
        const auto& world = session.world();
        const auto frame = frameOf(session);
        std::optional<NodeId> best;
        float bestDistance = 1e9f;
        for (const auto& entry : world.nodes()) {
            const auto& node = entry.second;
            if (node.kind == NodeKind::Sun || node.kind == NodeKind::Biome || !session.nodeShown(node)) continue;
            const float reach = std::max(PickRadius, node.radius * mapspace::Scale * frame.zoom);
            const auto delta = (point(node.position, frame) - pointer) * glm::vec2(aspect(), 1.0f);
            if (const float distance = glm::length(delta); distance < reach && distance < bestDistance) {
                bestDistance = distance;
                best = entry.first;
            }
        }
        return best;
    }

    bool belongsToLiveEngagement(const ConquestWorld& world, FleetId id) {
        for (const auto& engagement : world.engagements())
            for (const auto& side : engagement.sides)
                for (const auto& member : side)
                    if (member.fleet == id) return true;
        return false;
    }

    // Fleets other than the player's that can be reached or are already in an AI fight.
    std::optional<FleetId> pickFleet(const ConquestSession& session, glm::vec2 pointer) {
        const auto& world = session.world();
        const auto frame = frameOf(session);
        const auto own = session.playerFleet();
        std::optional<FleetId> best;
        float bestDistance = 1e9f;
        for (const auto& entry : world.fleets()) {
            const auto& fleet = entry.second;
            const bool inEngagement = fleet.state == FleetState::InCombat &&
                belongsToLiveEngagement(world, entry.first);
            if ((own && entry.first == *own) || fleet.docked ||
                (fleet.state != FleetState::Idle && !inEngagement) ||
                !session.fleetLabelled(entry.first)) continue;
            const auto delta = (point(fleet.position, frame) - pointer) * glm::vec2(aspect(), 1.0f);
            if (const float distance = glm::length(delta); distance < FleetPickRadius && distance < bestDistance) {
                bestDistance = distance;
                best = entry.first;
            }
        }
        return best;
    }

    const char* taskVerb(FactionId faction) {
        switch (factionRole(faction)) {
        case Role::Police: return "PATROLLING";
        case Role::Military: return "ON MANOEUVRES";
        case Role::Trader: return "TRADING";
        case Role::Miner: return "MINING";
        case Role::Raider: return "RAIDING";
        case Role::Smuggler: return "SMUGGLING";
        case Role::Enforcer: return "HUNTING";
        default: return "UNDERWAY";
        }
    }

    std::string taskOf(const ConquestWorld& world, const Fleet& fleet) {
        if (fleet.state == FleetState::InCombat) return "IN COMBAT";
        const auto* at = world.node(fleet.at);
        if (fleet.docked) return std::string("DOCKED AT ") + (at ? at->name : "BASE");
        if (fleet.dockProgress > 0)
            return std::string("DOCKING AT ") + (at ? at->name : "BASE") + " " +
                std::to_string(static_cast<int>(fleet.dockProgress * 100)) + "%";
        if (fleet.chase) return "CLOSING IN ON ANOTHER FLEET";
        if (fleet.mission != Mission::None) {
            const auto* target = world.node(fleet.missionTarget);
            return std::string(fleet.mission == Mission::Strike ? "STRIKING " : "ASSAULTING ") + (target ? target->name : "A BASE");
        }
        if (fleet.moving) {
            const auto* goal = world.node(fleet.follow);
            return std::string(taskVerb(fleet.faction)) + ", EN ROUTE TO " + (goal ? goal->name : "OPEN SPACE");
        }
        return std::string(taskVerb(fleet.faction)) + (at ? std::string(", HOLDING AT ") + at->name : ", HOLDING POSITION");
    }

    glm::vec4 contactButton(int index) { return {0.30f, 0.50f + 0.058f * index, 0.40f, 0.045f}; }
    bool inside(glm::vec4 r, glm::vec2 p) { return p.x >= r.x && p.x <= r.x + r.z && p.y >= r.y && p.y <= r.y + r.w; }

    // Header and footer strips belong to the text, not the map.
    bool onMap(glm::vec2 pointer) { return pointer.y > 0.13f && pointer.y < 0.81f; }

    void orbitLines(const ConquestSession& session, std::vector<glm::vec2>& lines) {
        constexpr int Segments = 96;
        const auto& world = session.world();
        const auto frame = frameOf(session);
        for (const auto& entry : world.nodes()) {
            const auto& orbit = entry.second.orbit;
            if (orbit.radiusX <= 0 || orbit.period <= 0 || entry.second.kind == NodeKind::Biome || !session.nodeShown(entry.second)) continue;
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
    if (session.mode() == ConquestSession::Mode::Map && m_selectedEngagement) {
        if (key == GLFW_KEY_ESCAPE) {
            m_selectedEngagement.reset();
            return true;
        }
        if (key == GLFW_KEY_1 || key == GLFW_KEY_2) {
            const bool joined = session.joinEngagement(*m_selectedEngagement, key == GLFW_KEY_1);
            if (joined) m_selectedEngagement.reset();
            return true;
        }
        return true;
    }
    if (session.mode() == ConquestSession::Mode::Map && key == GLFW_KEY_D) return session.dock();
    if (session.mode() == ConquestSession::Mode::Map && key == GLFW_KEY_S) return session.salvage();
    if (session.mode() == ConquestSession::Mode::Map && key == GLFW_KEY_T) return session.claim();
    if (session.mode() == ConquestSession::Mode::Map) {
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) { session.zoomView(ZoomStep); return true; }
        if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) { session.zoomView(1.0f / ZoomStep); return true; }
        if (key == GLFW_KEY_C) { session.recenterView(); return true; }
    }
    if (key == GLFW_KEY_F) {
        m_showStanding = !m_showStanding;
        return true;
    }
    if (session.mode() == ConquestSession::Mode::Contact) {
        const auto* contact = session.world().fleet(session.contactFleet());
        if (contact && contact->ward) {
            if (key == GLFW_KEY_1) return session.escortContact();
            if (key == GLFW_KEY_4 || key == GLFW_KEY_ESCAPE) { session.leaveContact(); return true; }
            return false;
        }
        if (key == GLFW_KEY_1) return session.attackContact();
        if (key == GLFW_KEY_2 || key == GLFW_KEY_3) return session.demandContact(key == GLFW_KEY_3);
        if (key == GLFW_KEY_4 || key == GLFW_KEY_ESCAPE) { session.leaveContact(); return true; }
        if (key == GLFW_KEY_5) return session.scanContact();
        return false;
    }
    if (session.mode() == ConquestSession::Mode::Briefing && key == GLFW_KEY_A) {
        session.autoResolve();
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
    if (button == GLFW_MOUSE_BUTTON_RIGHT) {
        m_panning = action == GLFW_PRESS && session.mode() == ConquestSession::Mode::Map &&
            !m_selectedEngagement && onMap(pointer);
        m_lastPointer = pointer;
        return true;
    }
    if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS) return true;
    if (session.mode() == ConquestSession::Mode::Map) {
        if (m_selectedEngagement) {
            const glm::vec4 panel{0.29f, 0.34f, 0.42f, 0.28f};
            const glm::vec4 choices[2]{{0.31f, 0.49f, 0.18f, 0.07f}, {0.51f, 0.49f, 0.18f, 0.07f}};
            if (inside(choices[0], pointer)) {
                if (session.joinEngagement(*m_selectedEngagement, true)) m_selectedEngagement.reset();
            } else if (inside(choices[1], pointer)) {
                if (session.joinEngagement(*m_selectedEngagement, false)) m_selectedEngagement.reset();
            } else if (!inside(panel, pointer)) {
                m_selectedEngagement.reset();
            }
        } else if (onMap(pointer)) {
            const auto selected = pickFleet(session, pointer);
            const auto* fleet = selected ? session.world().fleet(*selected) : nullptr;
            if (fleet && fleet->state == FleetState::InCombat &&
                belongsToLiveEngagement(session.world(), *selected)) {
                m_selectedEngagement = fleet->engagement;
            } else if (selected) {
                session.intercept(*selected);
            } else if (const auto node = pick(session, pointer)) {
                session.travel(*node);
            } else {
                session.travelTo(mapspace::fromScreen(pointer, aspect(), frameOf(session)));
            }
        } else {
            m_selectedEngagement.reset();
        }
    } else if (session.mode() == ConquestSession::Mode::Contact) {
        for (int i = 0; i < 5; ++i)
            if (inside(contactButton(i), pointer)) key(GLFW_KEY_1 + i, session);
    } else {
        key(GLFW_KEY_ENTER, session);
    }
    return true;
}

ConquestStation& ConquestMap::station() {
    if (!m_station) m_station = std::make_unique<ConquestStation>();
    return *m_station;
}

void ConquestMap::scroll(double offset, ConquestSession& session) {
    if (session.mode() != ConquestSession::Mode::Docked)
        session.zoomView(std::pow(ZoomStep, static_cast<float>(offset)));
    else if (m_station)
        m_station->scroll(offset);
}

// Your standing with every major faction (and which sub factions belong to it), -100..100.
// Escort mission: the waiting timer, the warning when the player falls behind, and the popups.
void ConquestMap::drawEscort(const ConquestSession& session) {
    const auto& world = session.world();
    if (const auto* mission = session.escortMission()) {
        const auto* ward = world.fleet(mission->ward);
        const auto* node = world.node(mission->to);
        const std::string place = node ? node->name : "THE DESTINATION";
        std::string line;
        glm::vec3 color = Accent;
        if (mission->state == EscortState::Waiting) {
            const int left = std::max(0, static_cast<int>(mission->timer + 0.999f));
            char clock[16];
            std::snprintf(clock, sizeof clock, "%d:%02d", left / 60, left % 60);
            line = std::string("CONVOY WAITS OUTSIDE ") + clock + "  FLY TO IT AND CHOOSE ESCORT";
        } else {
            line = "ESCORTING TO " + place;
            if (mission->outside > 1.0f) {
                line = "FALLING BEHIND THE CONVOY " + std::to_string(std::max(0, static_cast<int>(EscortSlackSeconds - mission->outside))) + "S";
                color = glm::vec3(0.95f, 0.45f, 0.35f);
            }
        }
        (void)ward;
        rectangle({0.28f, 0.145f, 0.44f, 0.04f}, Panel, 0.95f);
        rectangle({0.28f, 0.145f, 0.004f, 0.04f}, color);
        text(line, {0.295f, 0.156f}, 0.016f, color, 0.41f);
    }
    const auto& notice = session.notice();
    if (notice.remaining > 0 && !notice.text.empty()) {
        const glm::vec3 color = notice.kind == 1 ? glm::vec3(0.45f, 0.9f, 0.5f) : notice.kind == 2 ? glm::vec3(0.95f, 0.45f, 0.35f) : Accent;
        rectangle({0.25f, 0.20f, 0.50f, 0.06f}, Panel, 0.97f);
        rectangle({0.25f, 0.20f, 0.50f, 0.004f}, color);
        text(notice.text, {0.265f, 0.222f}, 0.017f, White, 0.47f);
    }
}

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
    if (session.mode() != ConquestSession::Mode::Map) m_selectedEngagement.reset();
    if (session.mode() == ConquestSession::Mode::Docked) {
        station().draw(session);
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

    if (m_panning && session.mode() == ConquestSession::Mode::Map) {
        const glm::vec2 moved = (pointer - m_lastPointer) * glm::vec2(aspect(), 1.0f) / (mapspace::Scale * session.viewZoom());
        session.panView(-moved);
    }
    m_lastPointer = pointer;

    // The voxel map is rendered behind this overlay; only the text strips get a backing.
    rectangle({0, 0, 1, 0.13f}, {0.01f, 0.025f, 0.05f}, 0.72f);
    rectangle({0, 0.81f, 1, 0.19f}, {0.01f, 0.025f, 0.05f}, 0.72f);
    text("CONQUEST", {0.07f, 0.06f}, 0.04f, Accent, 0.5f);
    char zoomText[16];
    std::snprintf(zoomText, sizeof zoomText, "ZOOM %.1fX", session.viewZoom());
    text(zoomText, {0.84f, 0.095f}, 0.014f, Muted, 0.12f);
    // The newest news first, the older ones fading.
    const auto& news = world.news();
    for (std::size_t i = 0; i < news.size() && i < 3; ++i)
        text(news[news.size() - 1 - i].text, {0.40f, 0.01f + 0.02f * i}, 0.013f, i == 0 ? White : Muted, 0.34f);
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

    const auto hoveredFleet = session.mode() == ConquestSession::Mode::Map && onMap(pointer)
        ? pickFleet(session, pointer) : std::optional<FleetId>();
    for (const auto& entry : world.fleets()) {
        const auto& ship = entry.second;
        const auto p = point(ship.position, frame);
        if (ship.docked || !onMap(p) || !session.fleetLabelled(entry.first)) continue;
        const bool ours = fleet && entry.first == *fleet;
        const float rx = 0.02f * size.y / size.x;
        const auto color = ours ? Accent : mapColor(ship.faction);
        if (hoveredFleet == entry.first || (session.mode() == ConquestSession::Mode::Contact && entry.first == session.contactFleet())) {
            const float r = 0.032f;
            rectangle({p.x - r * size.y / size.x, p.y - r, 2 * r * size.y / size.x, 0.0035f}, White, 0.9f);
            rectangle({p.x - r * size.y / size.x, p.y + r, 2 * r * size.y / size.x, 0.0035f}, White, 0.9f);
            rectangle({p.x - r * size.y / size.x, p.y - r, 0.0025f, 2 * r}, White, 0.9f);
            rectangle({p.x + r * size.y / size.x, p.y - r, 0.0025f, 2 * r}, White, 0.9f);
        }
        text((ours ? "YOU x" : "x") + std::to_string(ship.ships.size()),
            {p.x + rx, p.y - 0.012f}, 0.018f, color, 0.1f);
        if (ship.dockProgress > 0) {
            const float w = 0.06f, h = 0.008f, x = p.x - w * 0.5f, y = p.y + 0.03f;
            rectangle({x, y, w, h}, Panel, 0.95f);
            rectangle({x, y, w * ship.dockProgress, h}, Accent, 0.95f);
            text("DOCKING", {x, y + 0.012f}, 0.012f, Muted, 0.08f);
        }
    }

    if (hoveredFleet) {
        const auto& target = *world.fleet(*hoveredFleet);
        // Closer in, the composition and course are known; further out only the faction and a size class.
        const bool known = session.fleetKnown(*hoveredFleet);
        std::vector<std::string> rows;
        rows.push_back(std::string(factionName(target.faction)) + " / " + std::to_string(target.ships.size()) +
            (target.ships.size() == 1 ? " SHIP" : " SHIPS"));
        std::vector<std::pair<std::string, int>> kinds;
        for (const auto& s : target.ships) {
            const std::string name = hullInfo(s.hull).name;
            const auto found = std::find_if(kinds.begin(), kinds.end(), [&](const auto& k) { return k.first == name; });
            if (found == kinds.end()) kinds.push_back({name, 1}); else ++found->second;
        }
        std::string line;
        for (const auto& k : kinds) line += (line.empty() ? "" : ", ") + std::to_string(k.second) + " " + k.first;
        rows.push_back(known ? line : std::string(target.ships.size() > 5 ? "LARGE" : target.ships.size() > 2 ? "MEDIUM" : "SMALL") + " SIGNATURE");
        rows.push_back(known ? taskOf(world, target) : "MOVE CLOSER FOR DETAILS");
        if (known && target.moving) {
            const auto* goal = world.node(target.follow);
            const auto from = point(target.position, frame), to = point(goal ? goal->position : target.destination, frame);
            m_lines = {{from.x * 2 - 1, 1 - from.y * 2}, {to.x * 2 - 1, 1 - to.y * 2}};
            drawLines({mapColor(target.faction), 0.8f});
        }
        // Cargo can only be made out from close by.
        if (const auto own = session.playerFleet(); own && target.cargo && !target.player &&
            glm::length(world.fleet(*own)->position - target.position) <= ConquestSession::ScanRange)
            rows.push_back(std::string("CARGO: ~") + std::to_string(target.cargo) + " " + goodInfo(target.cargoGood).name);
        const std::size_t stanceRow = rows.size();
        if (majorFaction(target.faction) != PlayerFaction) {
            const bool joinable = target.state == FleetState::InCombat &&
                belongsToLiveEngagement(world, *hoveredFleet);
            rows.push_back(std::string(stanceName(stanceOf(session.standing(target.faction)))) +
                (joinable ? "   CLICK TO JOIN THE FIGHT" :
                    target.state == FleetState::InCombat ? "   IN COMBAT" : "   CLICK TO INTERCEPT"));
        }
        const auto p = point(target.position, frame);
        const float w = 0.30f, h = 0.03f + 0.03f * rows.size();
        const float x = p.x + 0.05f + w > 0.98f ? p.x - 0.05f - w : p.x + 0.05f, y = std::min(std::max(p.y - h * 0.5f, 0.14f), 0.80f - h);
        rectangle({x, y, w, h}, Panel, 0.96f);
        rectangle({x, y, 0.003f, h}, mapColor(target.faction));
        for (std::size_t i = 0; i < rows.size(); ++i)
            text(rows[i], {x + 0.012f, y + 0.012f + 0.03f * i}, i == 0 ? 0.018f : 0.015f,
                i == 0 ? mapColor(target.faction) : i == stanceRow ? stanceColor(session.standing(target.faction)) : White, w - 0.02f);
    }

    text(session.message(), {0.07f, 0.84f}, 0.018f, session.mode() == ConquestSession::Mode::Ended
        ? glm::vec3(1, 0.5f, 0.4f) : White, 0.86f);
    const char* hint = m_selectedEngagement ? "1 / 2 JOIN A SIDE   ESC CANCEL" :
        "CLICK A PLANET, STATION OR ANY POINT TO SAIL   WHEEL / + - ZOOM   RIGHT DRAG PAN   C CENTER   D DOCK   S SALVAGE   T TAKE OVER   F STANDING   P MENU";
    if (session.mode() == ConquestSession::Mode::Map && !hoveredFleet)
        if (const auto hovered = pick(session, pointer)) {
            const auto* node = world.node(*hovered);
            std::string owner = node->owner ? std::string(" / ") + factionName(node->owner) : std::string();
            if (majorFaction(node->owner) && majorFaction(node->owner) != PlayerFaction)
                owner += std::string(" / ") + stanceName(stanceOf(session.standing(node->owner)));
            text(node->name + owner, {0.07f, 0.875f}, 0.016f, mapColor(node->owner), 0.7f);
        }
    if (m_showStanding) drawStanding(session);
    const auto* contactFleet = session.mode() == ConquestSession::Mode::Contact ? world.fleet(session.contactFleet()) : nullptr;
    const bool escorted = contactFleet && contactFleet->ward;
    if (session.mode() == ConquestSession::Mode::Briefing) hint = "ENTER / CLICK  LAUNCH COMBAT   A AUTO-RESOLVE   R RETREAT";
    if (session.mode() == ConquestSession::Mode::Contact) hint = escorted ? "1 ESCORT   4 LEAVE" : "1 ATTACK   2 DEMAND CARGO   3 DEMAND RANSOM   4 LEAVE";
    if (session.mode() == ConquestSession::Mode::Report) hint = "ENTER / CLICK  BACK TO MAP";
    if (session.mode() == ConquestSession::Mode::Ended) hint = "ENTER / CLICK  NEW CAMPAIGN";
    text(hint, {0.07f, 0.92f}, 0.014f, Muted, 0.86f);
    drawEscort(session);

    if (const auto* brief = session.briefing();
        brief && session.mode() == ConquestSession::Mode::Briefing) {
        rectangle({0.28f, 0.34f, 0.44f, 0.26f}, Panel, 0.97f);
        rectangle({0.28f, 0.34f, 0.44f, 0.004f}, {0.95f, 0.32f, 0.28f});
        text("CONTACT AT " + brief->place, {0.30f, 0.37f}, 0.026f, White, 0.40f);
        text("HOSTILE: " + brief->enemy + " x" + std::to_string(brief->hostiles), {0.30f, 0.44f}, 0.02f,
            glm::vec3(0.95f, 0.45f, 0.4f), 0.40f);
        text("ESCORTS: " + std::to_string(brief->allies), {0.30f, 0.48f}, 0.02f, Accent, 0.40f);
        text("AUTO-RESOLVE ODDS: " + std::to_string(static_cast<int>(brief->odds * 100 + 0.5f)) + "%",
            {0.30f, 0.51f}, 0.018f, White, 0.40f);
        text("ENTER ENGAGE   A AUTO-RESOLVE   R RETREAT", {0.30f, 0.55f}, 0.018f, Muted, 0.40f);
    }

    if (session.mode() == ConquestSession::Mode::Contact) {
        const auto* target = world.fleet(session.contactFleet());
        const auto color = target ? mapColor(target->faction) : White;
        rectangle({0.28f, 0.30f, 0.44f, 0.50f}, Panel, 0.97f);
        rectangle({0.28f, 0.30f, 0.44f, 0.004f}, color);
        text(target ? std::string(factionName(target->faction)) + " x" + std::to_string(target->ships.size()) : "FLEET",
            {0.30f, 0.33f}, 0.026f, White, 0.40f);
        if (target && target->ward) {
            text("A CONVOY UNDER YOUR CONTRACT. FOLLOW IT TO ITS DESTINATION.", {0.30f, 0.385f}, 0.016f, Muted, 0.40f);
        } else if (target) {
            text(taskOf(world, *target), {0.30f, 0.385f}, 0.016f, Muted, 0.40f);
            text(std::string("STANDING: ") + stanceName(stanceOf(session.standing(target->faction))),
                {0.30f, 0.415f}, 0.016f, stanceColor(session.standing(target->faction)), 0.40f);
        }

        const auto demand = target ? session.demandOf(session.contactFleet()) : ConquestSession::Demand();
        if (demand.possible) {
            text("CARGO: " + std::string(demand.cargo ? "SCAN TO SEE" : "NOTHING WORTH TAKING") + "   RANSOM " + std::to_string(demand.ransom) + " CR",
                {0.30f, 0.445f}, 0.016f, White, 0.40f);
            text("CHANCE THEY GIVE IN " + std::to_string(static_cast<int>(demand.chance * 100 + 0.5f)) + "%  OTHERWISE THEY FIGHT",
                {0.30f, 0.475f}, 0.016f, Muted, 0.40f);
        }
        const char* labels[5] = {escorted ? "1  ESCORT" : "1  ATTACK", "2  DEMAND CARGO", "3  DEMAND RANSOM", "4  LEAVE", "5  SCAN CARGO"};
        for (int i = 0; i < 5; ++i) {
            const auto b = contactButton(i);
            if (escorted && (i == 1 || i == 2 || i == 4)) continue;
            const bool disabled = (i == 1 || i == 2 || i == 4) && !demand.possible, over = !disabled && inside(b, pointer);
            rectangle(b, i == 0 && over ? glm::vec3(0.6f, 0.18f, 0.16f) : over ? Accent * 0.55f : Panel * 1.6f, disabled ? 0.5f : 0.98f);
            rectangle({b.x, b.y, 0.004f, b.w}, i == 0 ? glm::vec3(0.95f, 0.32f, 0.28f) : disabled ? Muted * 0.5f : Accent);
            text(labels[i], {b.x + 0.02f, b.y + 0.013f}, 0.019f, disabled ? Muted * 0.7f : White, b.z - 0.03f);
        }
    }

    if (session.mode() == ConquestSession::Mode::Map && m_selectedEngagement) {
        const auto found = std::find_if(world.engagements().begin(), world.engagements().end(),
            [&](const Engagement& engagement) { return engagement.id == *m_selectedEngagement; });
        if (found == world.engagements().end()) {
            m_selectedEngagement.reset();
        } else {
            const auto sideLabel = [&](int side) {
                unsigned ships = 0;
                for (const auto& member : found->sides[side])
                    if (const auto* fleet = world.fleet(member.fleet)) ships += static_cast<unsigned>(fleet->ships.size());
                return std::string("SIDE ") + std::to_string(side + 1) + ": " +
                    factionName(found->leads[side].faction) + " / " + std::to_string(ships) + " SHIPS";
            };
            rectangle({0.29f, 0.34f, 0.42f, 0.28f}, Panel, 0.98f);
            rectangle({0.29f, 0.34f, 0.42f, 0.004f}, Accent);
            text("AI FLEET BATTLE", {0.31f, 0.37f}, 0.024f, White, 0.38f);
            text("CHOOSE A SIDE TO JOIN", {0.31f, 0.42f}, 0.015f, Muted, 0.38f);
            for (int side = 0; side < 2; ++side) {
                const glm::vec4 choice{0.31f + side * 0.20f, 0.49f, 0.18f, 0.07f};
                rectangle(choice, side == 0 ? Accent * 0.45f : glm::vec3(0.75f, 0.24f, 0.2f), 0.95f);
                text("JOIN SIDE " + std::to_string(side + 1), {choice.x + 0.01f, choice.y + 0.012f}, 0.015f, White, 0.16f);
                text(sideLabel(side), {choice.x + 0.01f, choice.y + 0.039f}, 0.0105f, White, 0.16f);
            }
            text("1 / 2 JOIN   ESC CANCEL", {0.31f, 0.58f}, 0.013f, Muted, 0.38f);
        }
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
