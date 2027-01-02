#include "conquestmap.h"
#include "conqueststation.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include "campaign/conquest/conquestsession.h"
#include "conquestmapfleets.h"
#include "conquestmapspace.h"
#include "ui/uifont.h"

namespace conquest {

namespace {
    const glm::vec3 Accent(0.30f, 0.83f, 0.90f), Muted(0.48f, 0.63f, 0.71f), White(0.92f);
    const glm::vec3 Panel(0.035f, 0.065f, 0.10f);
    constexpr float ZoomStep = 1.25f;
    // Stations reach this far at zoom 1.
    constexpr float StationReach = 0.018f;
    constexpr float FleetEmblem = 0.028f;
    const glm::vec4 StandingPanel{0.60f, 0.105f, 0.385f, 0.745f};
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
        const float reach = std::max(FleetPickRadius, mapfleets::shipSpan(frame.zoom) * 0.6f * mapfleets::shipFade(frame.zoom));
        const auto places = mapfleets::places(session);
        for (const auto& entry : world.fleets()) {
            const auto& fleet = entry.second;
            const bool inEngagement = fleet.state == FleetState::InCombat &&
                belongsToLiveEngagement(world, entry.first);
            if ((own && entry.first == *own) || fleet.docked ||
                (fleet.state != FleetState::Idle && !inEngagement) ||
                !session.fleetLabelled(entry.first) || !places.count(entry.first)) continue;
            const auto delta = (point(places.at(entry.first), frame) - pointer) * glm::vec2(aspect(), 1.0f);
            if (const float distance = glm::length(delta); distance < reach && distance < bestDistance) {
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
    glm::vec4 briefingButton(int index) { return {0.295f + 0.138f * index, 0.545f, 0.132f, 0.045f}; }
    glm::vec4 paceButton(int index) { return {0.845f + 0.042f * index, 0.022f, 0.038f, 0.034f}; }
    constexpr unsigned Paces[]{1, 3, ConquestSession::MaxPace};
    constexpr double MessageSeconds = 10;
    bool inside(glm::vec4 r, glm::vec2 p) { return p.x >= r.x && p.x <= r.x + r.z && p.y >= r.y && p.y <= r.y + r.w; }

    // Header and footer strips belong to the text, not the map.
    using mapspace::MapTop;
    using mapspace::MapBottom;
    bool onMap(glm::vec2 pointer) { return pointer.y > MapTop && pointer.y < MapBottom; }

    bool overlaps(glm::vec4 a, glm::vec4 b) {
        return a.x < b.x + b.z && b.x < a.x + a.z && a.y < b.y + b.w && b.y < a.y + a.w;
    }

    float textWidth(const std::string& value, float height) { return UiFont::screenTextWidth(value.size(), height) / aspect(); }

    std::string clock(float seconds) {
        const int whole = std::max(0, static_cast<int>(seconds + 0.999f));
        char text[16];
        std::snprintf(text, sizeof text, "%d:%02d", whole / 60, whole % 60);
        return text;
    }

    // Breaks a line between words so that no part is longer than the given number of characters.
    std::vector<std::string> wrapped(const std::string& value, std::size_t characters) {
        std::vector<std::string> lines;
        std::size_t start = 0;
        while (value.size() - start > characters) {
            auto end = value.rfind(' ', start + characters);
            if (end == std::string::npos || end <= start) end = start + characters;
            lines.push_back(value.substr(start, end - start));
            start = end < value.size() && value[end] == ' ' ? end + 1 : end;
        }
        lines.push_back(value.substr(start));
        return lines;
    }

    const char* jobTag(JobKind kind) {
        switch (kind) {
        case JobKind::Deliver: return "DELIVER";
        case JobKind::Collect: return "BRING GOODS";
        case JobKind::Blockade: return "BLOCKADE";
        case JobKind::Escort: return "ESCORT";
        default: return "JOB";
        }
    }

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
    m_engage(std::move(engage)) {}

ConquestMap::~ConquestMap() = default;

void ConquestMap::rectangle(glm::vec4 bounds, glm::vec3 color, float opacity) {
    m_painter.rectangle(bounds, color, opacity);
}

void ConquestMap::text(const std::string& value, glm::vec2 position, float height,
    glm::vec3 color, float width) {
    m_painter.text(value, position, height, color, width);
}

bool ConquestMap::key(int key, ConquestSession& session) {
    m_messageAt = glfwGetTime();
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
        if (key == GLFW_KEY_SPACE) {
            session.setPace(session.pace() < Paces[1] ? Paces[1] : session.pace() < Paces[2] ? Paces[2] : Paces[0]);
            return true;
        }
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
    if (action == GLFW_PRESS) m_messageAt = glfwGetTime();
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
        } else if (m_showStanding && inside(StandingPanel, pointer)) {
            // The panel covers the map.
        } else if (const auto tag = std::find_if(m_jobTags.begin(), m_jobTags.end(),
                [&](const auto& entry) { return inside(entry.first, pointer); }); tag != m_jobTags.end()) {
            session.travel(tag->second);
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
            for (int i = 0; i < 3; ++i)
                if (inside(paceButton(i), pointer)) session.setPace(Paces[i]);
        }
    } else if (session.mode() == ConquestSession::Mode::Contact) {
        for (int i = 0; i < 5; ++i)
            if (inside(contactButton(i), pointer)) key(GLFW_KEY_1 + i, session);
    } else if (session.mode() == ConquestSession::Mode::Briefing) {
        // Only the buttons act: a stray click must not start a fight.
        constexpr int keys[]{GLFW_KEY_ENTER, GLFW_KEY_A, GLFW_KEY_R};
        for (int i = 0; i < 3; ++i)
            if (inside(briefingButton(i), pointer)) { key(keys[i], session); break; }
    } else if (inside(m_reportButton, pointer)) {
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

// The owner's banner: a field in a dark shade of the faction's colour, with its emblem, that ends in a point.
void ConquestMap::drawBanner(FactionId owner, glm::vec4 b) {
    const auto color = mapColor(owner);
    const auto shape = [&](float inset) {
        const float x = inset / aspect(), tip = b.w * 0.2f;
        return std::vector<glm::vec2>{{b.x + x, b.y + inset}, {b.x + b.z - x, b.y + inset}, {b.x + b.z - x, b.y + b.w - tip - inset * 0.4f},
            {b.x + b.z * 0.5f, b.y + b.w - inset * 1.3f}, {b.x + x, b.y + b.w - tip - inset * 0.4f}};
    };
    m_painter.polygon(shape(-0.0012f), glm::vec3(0.01f, 0.02f, 0.04f), 0.8f);
    m_painter.polygon(shape(0), color, 1.0f);
    m_painter.polygon(shape(0.0022f), color * 0.36f, 1.0f);
    m_emblems.draw(m_painter, owner, {b.x + b.z * 0.5f, b.y + b.w * 0.43f}, b.z * aspect() * 0.84f);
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
            line = "CONVOY WAITS OUTSIDE " + clock(mission->timer) + "  FLY TO IT AND CHOOSE ESCORT";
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
    const auto panel = StandingPanel;
    rectangle(panel, Panel, 0.985f);
    rectangle({panel.x, panel.y, panel.z, 0.003f}, Accent);
    text("STANDING", {panel.x + 0.015f, panel.y + 0.014f}, 0.02f, White, 0.2f);
    text("F  CLOSE", {panel.x + panel.z - 0.075f, panel.y + 0.018f}, 0.013f, Muted, 0.065f);
    const float top = panel.y + 0.05f, rowHeight = (panel.w - 0.055f) / std::max<std::size_t>(majors.size(), 1);
    const float left = panel.x + 0.015f, bar = 0.065f, middle = panel.x + 0.255f;
    float y = top;
    for (const auto major : majors) {
        const float value = session.standing(major);
        const auto color = stanceColor(value);
        text(factionName(major), {left, y + 0.006f}, 0.016f, mapColor(major), 0.165f);
        std::string subs;
        // "FEDERATION POLICE" under "FEDERATION" only needs "POLICE", which keeps the line readable.
        std::string prefix = factionName(major);
        if (prefix == "ROGUES") prefix.pop_back(); // "ROGUE RAIDERS"
        prefix += " ";
        for (const auto sub : subFactions(major)) {
            std::string name = factionName(sub);
            if (name.compare(0, prefix.size(), prefix) == 0) name.erase(0, prefix.size());
            subs += (subs.empty() ? "" : " / ") + name;
        }
        text(subs, {left, y + 0.032f}, 0.0105f, Muted, 0.165f);
        // The bar runs from the middle: left for bad standing, right for good.
        text(stanceName(stanceOf(value)), {middle - bar, y + 0.006f}, 0.013f, color, 0.10f);
        text(std::to_string(static_cast<int>(std::lround(value))), {middle + bar - 0.028f, y + 0.006f}, 0.013f, color, 0.028f);
        rectangle({middle - bar, y + 0.032f, bar * 2, 0.01f}, {0.12f, 0.17f, 0.22f}, 1.0f);
        const float length = bar * std::clamp(value / MaxStanding, -1.0f, 1.0f);
        rectangle({length < 0 ? middle + length : middle, y + 0.032f, std::abs(length), 0.01f}, color, 1.0f);
        rectangle({middle - 0.0008f, y + 0.029f, 0.0016f, 0.016f}, Muted);
        m_emblems.draw(m_painter, major, {panel.x + panel.z - 0.028f, y + 0.024f}, std::min(0.044f, rowHeight * 0.7f));
        y += rowHeight;
        rectangle({left, y - 0.007f, panel.z - 0.03f, 0.001f}, Muted, 0.25f);
    }
}

// A circle on the map, drawn `width` pixels wide.
void ConquestMap::ring(glm::vec2 center, float radius, glm::vec3 color, float opacity, int width) {
    constexpr int Segments = 40;
    const float pixel = 1.0f / windowSize().y;
    m_lines.clear();
    for (int line = 0; line < width; ++line) {
        const float r = radius + float(line) * pixel;
        glm::vec2 previous(0);
        for (int i = 0; i <= Segments; ++i) {
            const float angle = 6.2831853f * float(i) / float(Segments);
            const auto at = center + glm::vec2(std::cos(angle) / aspect(), std::sin(angle)) * r;
            const glm::vec2 ndc(at.x * 2 - 1, 1 - at.y * 2);
            if (i > 0) { m_lines.push_back(previous); m_lines.push_back(ndc); }
            previous = ndc;
        }
    }
    m_painter.lines(m_lines, {color, opacity});
}

// Every fight in sight has one mark between the fleets: crossed blades in a slowly pulsing ring.
void ConquestMap::drawFights(const ConquestSession& session, const std::map<std::uint32_t, glm::vec2>& places) {
    const auto frame = frameOf(session);
    std::vector<std::vector<FleetId>> fights;
    for (const auto& combat : session.world().pendingCombats()) fights.push_back({combat.first, combat.second});
    std::map<std::uint32_t, std::vector<FleetId>> engagements;
    for (const auto& entry : session.world().fleets())
        if (entry.second.state == FleetState::InCombat && entry.second.engagement) engagements[entry.second.engagement].push_back(entry.first);
    for (const auto& entry : engagements) fights.push_back(entry.second);
    const glm::vec3 color(1.0f, 0.52f, 0.24f);
    const float pulse = 0.5f + 0.5f * std::sin(float(glfwGetTime()) * 3.0f);
    for (const auto& fight : fights) {
        glm::vec2 sum(0);
        int count = 0;
        for (const auto id : fight)
            if (const auto place = places.find(id); place != places.end() && session.fleetLabelled(id)) { sum += place->second; ++count; }
        if (!count) continue;
        const auto p = point(sum / float(count), frame);
        if (!onMap(p)) continue;
        constexpr float Size = 0.011f;
        const float pixel = 1.0f / windowSize().y;
        ring(p, Size * (1.45f + 0.35f * pulse), color, 0.9f - 0.5f * pulse, 2);
        m_lines.clear();
        for (int line = -1; line <= 1; ++line)
            for (const float side : {-1.0f, 1.0f})
                for (const float end : {-1.0f, 1.0f}) {
                    const auto at = p + glm::vec2((side * end * Size * 0.8f + float(line) * pixel) / aspect(), end * Size * 0.8f);
                    m_lines.push_back({at.x * 2 - 1, 1 - at.y * 2});
                }
        m_painter.lines(m_lines, {color, 1.0f});
    }
}

// A button of an overlay; the label names its key.
void ConquestMap::button(glm::vec4 b, const std::string& label, glm::vec3 color, glm::vec2 pointer) {
    rectangle(b, inside(b, pointer) ? color * 0.55f : Panel * 1.8f, 0.98f);
    rectangle({b.x, b.y, 0.004f, b.w}, color);
    text(label, {b.x + 0.012f, b.y + b.w * 0.5f - 0.0075f}, 0.015f, White, b.z - 0.018f);
}

// Names of planets, and closer in of stations and moons, where they fit without covering each other; then the places
// of the accepted jobs. A station that only shows from closer in has its mark at the planet it circles.
void ConquestMap::drawNodeLabels(const ConquestSession& session, glm::vec2 pointer) {
    const auto& world = session.world();
    const auto frame = frameOf(session);
    constexpr float JobSize = 0.0135f;
    const glm::vec3 jobColor(1.0f, 0.78f, 0.25f);
    auto& taken = m_taken;
    const auto reach = [&](const Node& node) {
        return (node.kind == NodeKind::Planet ? node.radius * mapspace::Scale : StationReach) * frame.zoom;
    };
    taken.clear();
    m_jobTags.clear();
    for (const auto& job : session.jobs()) {
        if (!job.accepted) continue;
        const auto* target = world.node(job.destination);
        if (!target) continue;
        const auto* shown = target;
        while (shown && !session.nodeShown(*shown)) shown = world.node(shown->orbit.parent);
        if (!shown) continue;
        const auto p = point(shown->position, frame);
        if (!onMap(p) || p.x < 0 || p.x > 1) continue;
        const float half = std::clamp(reach(*shown) + 0.014f, 0.022f, 0.20f);
        const std::string label = std::string(jobTag(job.kind)) + ": " + target->name;
        const float w = textWidth(label, JobSize) + 0.014f, h = 0.027f;
        glm::vec4 tag{p.x - w * 0.5f, p.y - half - h - 0.006f, w, h};
        while (std::any_of(taken.begin(), taken.end(), [&](const auto& other) { return overlaps(tag, other); }) && tag.y > MapTop) tag.y -= h + 0.003f;
        tag.x = std::clamp(tag.x, 0.005f, 0.995f - w);
        tag.y = std::max(tag.y, MapTop + 0.004f);
        m_painter.brackets(p, half, jobColor);
        rectangle(tag, inside(tag, pointer) ? jobColor * 0.5f : Panel, 0.95f);
        rectangle({tag.x, tag.y + tag.w - 0.003f, tag.z, 0.003f}, jobColor);
        text(label, {tag.x + 0.007f, tag.y + 0.006f}, JobSize, jobColor, tag.z);
        taken.push_back(tag);
        m_jobTags.push_back({tag, target->id});
    }

    std::vector<const Node*> order;
    for (const auto& entry : world.nodes())
        if (const auto kind = entry.second.kind; (kind == NodeKind::Planet || kind == NodeKind::Station || kind == NodeKind::Moon) &&
            session.nodeShown(entry.second)) order.push_back(&entry.second);
    const auto rank = [](const Node* node) { return node->kind == NodeKind::Planet ? 0 : node->kind == NodeKind::Station ? 1 : 2; };
    std::stable_sort(order.begin(), order.end(), [&](const Node* a, const Node* b) { return rank(a) < rank(b); });
    // No name may cover a planet or station, whether its own or another.
    for (const auto* node : order) {
        const auto p = point(node->position, frame);
        const float r = reach(*node);
        taken.push_back({p.x - r / aspect(), p.y - r, 2 * r / aspect(), 2 * r});
    }
    for (const auto* node : order) {
        const auto p = point(node->position, frame);
        if (!onMap(p) || p.x < 0 || p.x > 1) continue;
        // The name on a dark plate that runs out in a point, with the owner's banner hanging over its left end.
        const bool planet = node->kind == NodeKind::Planet, owned = FactionEmblems::tile(node->owner).has_value();
        const float size = planet ? 0.016f : 0.0135f, plate = size * 1.75f, height = owned ? size * 2.7f : plate;
        const float banner = owned ? height * 0.78f / aspect() : 0.0f, tip = plate * 0.5f / aspect(), gap = size * 0.7f / aspect();
        const float w = banner + gap + textWidth(node->name, size) + gap + tip, away = reach(*node) + 0.005f, side = away / aspect();
        const glm::vec2 places[]{{p.x - w * 0.5f, p.y + away}, {p.x + side, p.y - height * 0.5f}, {p.x - w - side, p.y - height * 0.5f},
            {p.x - w * 0.5f, p.y - away - height}, {p.x - w * 0.5f, p.y + away + height}};
        const auto free = [&](glm::vec4 bounds) {
            return bounds.y > MapTop && bounds.y + bounds.w < MapBottom &&
                std::none_of(taken.begin(), taken.end(), [&](const auto& other) { return overlaps(bounds, other); });
        };
        const auto place = std::find_if(std::begin(places), std::end(places), [&](glm::vec2 at) { return free({at, w, height}); });
        if (place != std::end(places)) {
            const float left = place->x + banner * 0.5f, top = place->y + (height - plate) * 0.4f, right = place->x + w;
            m_painter.polygon({{left, top}, {right - tip, top}, {right, top + plate * 0.5f}, {right - tip, top + plate}, {left, top + plate}},
                glm::vec3(0.12f, 0.17f, 0.24f), 0.82f);
            if (owned) drawBanner(node->owner, {*place, banner, height});
            text(node->name, {place->x + banner + gap, top + (plate - size) * 0.5f}, size, glm::vec3(0.93f, 0.91f, 0.84f), 1.0f);
            taken.push_back({*place, w, height});
        } else if (owned) {
            // No room for the name, but who owns it always shows.
            const float offset = (reach(*node) + height * 0.3f) * 0.7071f;
            const glm::vec4 bounds{p.x - offset / aspect() - banner * 0.5f, p.y - offset - height * 0.5f, banner, height};
            if (bounds.y <= MapTop || bounds.y + bounds.w >= MapBottom) continue;
            drawBanner(node->owner, bounds);
            taken.push_back(bounds);
        }
    }
}

// What the last fight brought and cost.
void ConquestMap::drawReport(const ConquestSession& session, glm::vec2 pointer) {
    using Tone = ConquestSession::Debrief::Tone;
    const bool ended = session.mode() == ConquestSession::Mode::Ended;
    const auto& report = session.debrief();
    const auto toneColor = [](Tone tone) {
        return tone == Tone::Good ? glm::vec3(0.45f, 0.92f, 0.55f) : tone == Tone::Bad ? glm::vec3(0.95f, 0.42f, 0.36f) : White;
    };
    constexpr float Left = 0.25f, Width = 0.50f, LineHeight = 0.027f, ValueSize = 0.0155f, ValueLeft = Left + 0.15f;
    const auto characters = static_cast<std::size_t>(std::max(12.0f, (Width - 0.17f) / (textWidth(std::string(100, 'X'), ValueSize) / 100.0f)));
    std::vector<std::pair<const ConquestSession::Debrief::Line*, std::vector<std::string>>> rows;
    std::size_t lines = 0;
    for (const auto& line : report.lines) {
        rows.push_back({&line, wrapped(line.value, characters)});
        lines += rows.back().second.size();
    }
    const auto closing = wrapped(session.message(), static_cast<std::size_t>(characters * 1.35f));
    const float height = 0.19f + LineHeight * (lines + closing.size()) + 0.008f * rows.size();
    float y = std::max(MapTop + 0.01f, 0.47f - height * 0.5f);
    const auto color = ended ? toneColor(Tone::Bad) : toneColor(report.outcome);
    rectangle({Left, y, Width, height}, Panel, 0.975f);
    rectangle({Left, y, Width, 0.004f}, color);
    text(ended ? "YOUR FLEET IS GONE" : report.title.empty() ? "REPORT" : report.title, {Left + 0.02f, y + 0.025f}, 0.032f, color, Width - 0.04f);
    y += 0.08f;
    for (const auto& line : closing) {
        text(line, {Left + 0.02f, y}, 0.015f, Muted, Width - 0.04f);
        y += LineHeight;
    }
    y += 0.015f;
    for (const auto& entry : rows) {
        text(entry.first->label, {Left + 0.02f, y}, 0.014f, Muted, 0.12f);
        for (const auto& line : entry.second) {
            text(line, {ValueLeft, y}, ValueSize, toneColor(entry.first->tone), Width - 0.16f);
            y += LineHeight;
        }
        y += 0.008f;
    }
    m_reportButton = {Left + 0.02f, y + 0.012f, 0.24f, 0.045f};
    button(m_reportButton, ended ? "ENTER  NEW CAMPAIGN" : "ENTER  BACK TO MAP", Accent, pointer);
}

void ConquestMap::draw(ConquestSession& session) {
    if (session.mode() != ConquestSession::Mode::Map) m_selectedEngagement.reset();
    if (session.mode() == ConquestSession::Mode::Docked) {
        station().draw(session);
        return;
    }
    m_painter.draw([&] { drawMap(session); });
}

void ConquestMap::drawMap(ConquestSession& session) {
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
    const bool mapMode = session.mode() == ConquestSession::Mode::Map;
    const bool covered = m_showStanding && inside(StandingPanel, pointer);
    rectangle({0, 0, 1, MapTop}, {0.01f, 0.025f, 0.05f}, 0.72f);
    rectangle({0, MapBottom, 1, 1 - MapBottom}, {0.01f, 0.025f, 0.05f}, 0.72f);
    text("CONQUEST", {0.07f, 0.022f}, 0.034f, Accent, 0.3f);
    char zoomText[16];
    std::snprintf(zoomText, sizeof zoomText, "ZOOM %.1fX", session.viewZoom());
    text(zoomText, {0.845f, 0.072f}, 0.0125f, Muted, 0.12f);
    if (mapMode) {
        // How fast time runs, with the running speed lit.
        text("SPACE  SPEED", {0.755f, 0.033f}, 0.0125f, Muted, 0.085f);
        for (int i = 0; i < 3; ++i) {
            const auto b = paceButton(i);
            const bool active = session.pace() == Paces[i];
            rectangle(b, active ? Accent : inside(b, pointer) ? Accent * 0.55f : glm::vec3(0.10f, 0.22f, 0.30f), 0.95f);
            text(std::to_string(Paces[i]) + "X", {b.x + 0.011f, b.y + 0.010f}, 0.015f, active ? Panel : White, b.z);
        }
    }
    // The newest news first, the older ones fading.
    const auto& news = world.news();
    for (std::size_t i = 0; i < news.size() && i < 3; ++i)
        text(news[news.size() - 1 - i].text, {0.38f, 0.016f + 0.024f * i}, 0.013f, i == 0 ? White : Muted, 0.35f);
    text(!mapMode ? "WORLD PAUSED" : session.pace() > 1 ? "FAST FORWARD " + std::to_string(session.pace()) + "X" : "LIVE",
        {0.07f, 0.072f}, 0.0125f, !mapMode ? Muted : session.pace() > 1 ? glm::vec3(1.0f, 0.78f, 0.25f) : Accent, 0.15f);

    // Orbits first, so the course and the markers sit on top.
    m_lines.clear();
    orbitLines(session, m_lines);
    m_painter.lines(m_lines, {0.35f, 0.55f, 0.68f, 0.8f});

    const auto fleet = session.playerFleet();
    if (fleet) {
        const auto* ours = world.fleet(*fleet);
        if (ours->moving) {
            const auto goal = point(ours->follow ? world.node(ours->follow)->position : ours->destination, frame);
            auto from = point(ours->position, frame);
            // The course starts at the ring around the ship, not under it.
            const auto way = (goal - from) * glm::vec2(aspect(), 1.0f);
            const float ring = mapfleets::shipSpan(frame.zoom) * 0.75f * mapfleets::shipFade(frame.zoom);
            if (glm::length(way) > ring) from += way / glm::length(way) * ring / glm::vec2(aspect(), 1.0f);
            m_lines = {{from.x * 2 - 1, 1 - from.y * 2}, {goal.x * 2 - 1, 1 - goal.y * 2}};
            m_painter.lines(m_lines, {0.30f, 0.9f, 1.0f, 0.95f});
            if (!ours->follow) rectangle({goal.x - 0.004f, goal.y - 0.006f, 0.008f, 0.012f}, Accent, 0.9f);
        }
    }

    drawNodeLabels(session, pointer);
    const auto places = mapfleets::places(session);
    drawFights(session, places);
    const auto hoveredFleet = session.mode() == ConquestSession::Mode::Map && onMap(pointer) && !covered
        ? pickFleet(session, pointer) : std::optional<FleetId>();
    const float fade = mapfleets::shipFade(frame.zoom);
    const auto ringRadius = [&](FleetId id) {
        return mapfleets::shipSpan(frame.zoom) * mapfleets::classFactor(mapfleets::leadHull(session, id).archetype) * 0.58f;
    };
    // No count may cover a ship, and the player's own takes the best spot.
    std::vector<FleetId> labelled;
    for (const auto& entry : world.fleets()) {
        const auto place = places.find(entry.first);
        if (place == places.end() || !session.fleetLabelled(entry.first)) continue;
        const auto p = point(place->second, frame);
        if (!onMap(p)) continue;
        if (fade > 0) {
            const float r = ringRadius(entry.first);
            m_taken.push_back({p.x - r / aspect(), p.y - r, 2 * r / aspect(), 2 * r});
        }
        labelled.insert(fleet && entry.first == *fleet ? labelled.begin() : labelled.end(), entry.first);
    }
    for (const auto id : labelled) {
        const auto& entry = *world.fleets().find(id);
        const auto& ship = entry.second;
        const auto p = point(places.at(id), frame);
        const bool ours = fleet && entry.first == *fleet;
        const auto color = ours ? Accent : mapColor(ship.faction);
        // A ring in the faction's colour under the ship; far out there is no ship, only the emblem.
        const float radius = ringRadius(id);
        if (fade > 0) ring(p, radius, color, (ours ? 1.0f : 0.8f) * fade * session.fleetReveal(entry.first), ours ? 4 : 2);
        if (hoveredFleet == entry.first || (session.mode() == ConquestSession::Mode::Contact && entry.first == session.contactFleet())) {
            const float r = fade > 0 ? radius + 0.006f : 0.024f;
            rectangle({p.x - r * size.y / size.x, p.y - r, 2 * r * size.y / size.x, 0.0035f}, White, 0.9f);
            rectangle({p.x - r * size.y / size.x, p.y + r, 2 * r * size.y / size.x, 0.0035f}, White, 0.9f);
            rectangle({p.x - r * size.y / size.x, p.y - r, 0.0025f, 2 * r}, White, 0.9f);
            rectangle({p.x + r * size.y / size.x, p.y - r, 0.0025f, 2 * r}, White, 0.9f);
        }
        const float emblem = FleetEmblem * size.y / size.x;
        // The count stands below the ship, or wherever around it there is room.
        const std::string count = (ours ? "YOU x" : "x") + std::to_string(ship.ships.size());
        const float labelWidth = emblem * 1.1f + textWidth(count, 0.018f);
        const float away = radius + 0.003f, side = labelWidth * 0.5f, middle = FleetEmblem * 0.5f;
        const glm::vec2 below(p.x - side, p.y + (fade > 0 ? away : -middle));
        const glm::vec2 spots[]{below, {p.x - side, p.y - away - FleetEmblem}, {p.x + away / aspect(), p.y - middle},
            {p.x - away / aspect() - labelWidth, p.y - middle}, below + glm::vec2(0, FleetEmblem),
            {p.x - side, p.y - away - FleetEmblem * 2}, below + glm::vec2(0, FleetEmblem * 2), {p.x - side, p.y - away - FleetEmblem * 3}};
        glm::vec4 label{below, labelWidth, FleetEmblem};
        for (const auto spot : spots) {
            const glm::vec4 bounds{spot, labelWidth, FleetEmblem};
            if (std::any_of(m_taken.begin(), m_taken.end(), [&](const auto& other) { return overlaps(bounds, other); })) continue;
            label = bounds;
            break;
        }
        m_taken.push_back(label);
        const bool flagged = m_emblems.draw(m_painter, ship.faction, {label.x + emblem * 0.5f, label.y + 0.014f}, FleetEmblem);
        text(count, {label.x + (flagged ? emblem * 1.1f : 0.0f), label.y + 0.005f}, 0.018f, color, 0.1f);
        if (ship.dockProgress > 0) {
            const float w = 0.06f, h = 0.008f, x = p.x - w * 0.5f, y = p.y - (fade > 0 ? radius : 0.02f) - 0.026f;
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
            const auto from = point(places.at(*hoveredFleet), frame), to = point(goal ? goal->position : target.destination, frame);
            m_lines = {{from.x * 2 - 1, 1 - from.y * 2}, {to.x * 2 - 1, 1 - to.y * 2}};
            m_painter.lines(m_lines, {mapColor(target.faction), 0.8f});
        }
        // Cargo can only be made out from close by.
        if (const auto own = session.playerFleet(); own && target.cargo && !target.player &&
            glm::length(world.fleet(*own)->position - target.position) <= ConquestSession::ScanRange)
            rows.push_back(std::string("CARGO: ABOUT ") + std::to_string(target.cargo) + " " + goodInfo(target.cargoGood).name);
        const std::size_t stanceRow = rows.size();
        if (majorFaction(target.faction) != PlayerFaction) {
            const bool joinable = target.state == FleetState::InCombat &&
                belongsToLiveEngagement(world, *hoveredFleet);
            rows.push_back(std::string(stanceName(stanceOf(session.standing(target.faction)))) +
                (target.grace > 0 ? "   REGROUPING, NO FIGHT FOR " + clock(target.grace) : joinable ? std::string("   CLICK TO JOIN THE FIGHT") :
                    target.state == FleetState::InCombat ? "   IN COMBAT" : "   CLICK TO INTERCEPT"));
        }
        const auto p = point(places.at(*hoveredFleet), frame);
        const float w = 0.30f, h = 0.03f + 0.03f * rows.size();
        const float x = p.x + 0.05f + w > 0.98f ? p.x - 0.05f - w : p.x + 0.05f, y = std::min(std::max(p.y - h * 0.5f, MapTop + 0.01f), MapBottom - 0.01f - h);
        rectangle({x, y, w, h}, Panel, 0.96f);
        rectangle({x, y, 0.003f, h}, mapColor(target.faction));
        // The emblem has the right end of the first two rows, and their text makes room for it.
        constexpr float emblem = 0.055f;
        const float side = emblem * size.y / size.x;
        const bool flagged = m_emblems.draw(m_painter, target.faction, {x + w - 0.008f - side * 0.5f, y + 0.008f + emblem * 0.5f}, emblem);
        for (std::size_t i = 0; i < rows.size(); ++i)
            text(rows[i], {x + 0.012f, y + 0.012f + 0.03f * i}, i == 0 ? 0.018f : 0.015f,
                i == 0 ? mapColor(target.faction) : i == stanceRow ? stanceColor(session.standing(target.faction)) : White,
                w - 0.02f - (flagged && i < 2 ? side + 0.006f : 0.0f));
    }

    // A message on the map has had its time after a while, or after the next key or click.
    if (session.message() != m_shownMessage) {
        m_shownMessage = session.message();
        m_messageAt = glfwGetTime();
    }
    const bool reporting = session.mode() == ConquestSession::Mode::Report || session.mode() == ConquestSession::Mode::Ended;
    if (!reporting && (!mapMode || glfwGetTime() - m_messageAt < MessageSeconds))
        text(session.message(), {0.07f, 0.868f}, 0.018f, White, 0.86f);
    const char* hint = m_selectedEngagement ? "1 / 2 JOIN A SIDE   ESC CANCEL" :
        "CLICK A PLANET, STATION OR ANY POINT TO SAIL   SPACE FAST FORWARD   WHEEL ZOOM   RIGHT DRAG PAN   C CENTER   D DOCK   S SALVAGE   T TAKE OVER   F STANDING   P MENU";
    if (mapMode && !hoveredFleet) {
        if (const auto hovered = onMap(pointer) && !covered ? pick(session, pointer) : std::optional<NodeId>()) {
            const auto* node = world.node(*hovered);
            std::string owner = node->owner ? std::string(" / ") + factionName(node->owner) : std::string();
            if (majorFaction(node->owner) && majorFaction(node->owner) != PlayerFaction)
                owner += std::string(" / ") + stanceName(stanceOf(session.standing(node->owner)));
            text(node->name + owner, {0.07f, 0.903f}, 0.016f, mapColor(node->owner), 0.7f);
        } else if (const auto seconds = session.arrivalSeconds()) {
            const auto* goal = world.node(world.fleet(*fleet)->follow);
            text("SAILING TO " + (goal ? goal->name : std::string("OPEN SPACE")) + "   ARRIVES IN " + clock(*seconds / session.pace()),
                {0.07f, 0.903f}, 0.016f, Accent, 0.7f);
        }
    }
    if (m_showStanding) drawStanding(session);
    const auto* contactFleet = session.mode() == ConquestSession::Mode::Contact ? world.fleet(session.contactFleet()) : nullptr;
    const bool escorted = contactFleet && contactFleet->ward;
    if (session.mode() == ConquestSession::Mode::Briefing) hint = "ENTER LAUNCH COMBAT   A AUTO-RESOLVE   R RETREAT";
    if (session.mode() == ConquestSession::Mode::Contact) hint = escorted ? "1 ESCORT   4 LEAVE" : "1 ATTACK   2 DEMAND CARGO   3 DEMAND RANSOM   4 LEAVE";
    if (session.mode() == ConquestSession::Mode::Report) hint = "ENTER BACK TO MAP";
    if (session.mode() == ConquestSession::Mode::Ended) hint = "ENTER NEW CAMPAIGN";
    text(hint, {0.07f, 0.945f}, 0.014f, Muted, 0.86f);
    drawEscort(session);

    if (const auto* brief = session.briefing();
        brief && session.mode() == ConquestSession::Mode::Briefing) {
        rectangle({0.28f, 0.34f, 0.44f, 0.265f}, Panel, 0.97f);
        rectangle({0.28f, 0.34f, 0.44f, 0.004f}, {0.95f, 0.32f, 0.28f});
        text("CONTACT AT " + brief->place, {0.30f, 0.37f}, 0.026f, White, 0.40f);
        text("HOSTILE: " + brief->enemy + " x" + std::to_string(brief->hostiles), {0.30f, 0.44f}, 0.02f,
            glm::vec3(0.95f, 0.45f, 0.4f), 0.40f);
        text("ESCORTS: " + std::to_string(brief->allies), {0.30f, 0.48f}, 0.02f, Accent, 0.40f);
        text("AUTO-RESOLVE ODDS: " + std::to_string(static_cast<int>(brief->odds * 100 + 0.5f)) + "%",
            {0.30f, 0.51f}, 0.018f, White, 0.40f);
        button(briefingButton(0), "ENTER  ENGAGE", {0.95f, 0.32f, 0.28f}, pointer);
        button(briefingButton(1), "A  AUTO-RESOLVE", Accent, pointer);
        button(briefingButton(2), "R  RETREAT", Accent, pointer);
    }
    if (reporting) drawReport(session, pointer);

    if (session.mode() == ConquestSession::Mode::Contact) {
        const auto* target = world.fleet(session.contactFleet());
        const auto color = target ? mapColor(target->faction) : White;
        rectangle({0.28f, 0.30f, 0.44f, 0.50f}, Panel, 0.97f);
        rectangle({0.28f, 0.30f, 0.44f, 0.004f}, color);
        text(target ? std::string(factionName(target->faction)) + " x" + std::to_string(target->ships.size()) : "FLEET",
            {0.30f, 0.33f}, 0.026f, White, 0.33f);
        if (target) m_emblems.draw(m_painter, target->faction, {0.675f, 0.365f}, 0.095f);
        if (target && target->ward) {
            text("A CONVOY UNDER YOUR CONTRACT. FOLLOW IT TO ITS DESTINATION.", {0.30f, 0.385f}, 0.016f, Muted, 0.33f);
        } else if (target) {
            text(taskOf(world, *target), {0.30f, 0.385f}, 0.016f, Muted, 0.33f);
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
}

}
