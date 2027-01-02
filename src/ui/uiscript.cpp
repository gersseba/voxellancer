#include "uiscript.h"

#include <cstdlib>
#include <cstdio>
#include <sstream>
#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include "campaign/conquest/conquestsession.h"
#include "campaign/conquest/ui/conquestmapfleets.h"
#include "campaign/conquest/ui/conquestmapspace.h"
#include "gamestate/game.h"
#include "gamestate/gameplay/gameplay.h"
#include "gamestate/gameplay/gameplayscene.h"

namespace {
    int keyCode(const std::string& name) {
        if (name.size() == 1 && name[0] >= 'A' && name[0] <= 'Z') return GLFW_KEY_A + (name[0] - 'A');
        if (name.size() == 1 && name[0] >= '0' && name[0] <= '9') return GLFW_KEY_0 + (name[0] - '0');
        static const std::map<std::string, int> named{{"ENTER", GLFW_KEY_ENTER}, {"SPACE", GLFW_KEY_SPACE},
            {"TAB", GLFW_KEY_TAB}, {"UP", GLFW_KEY_UP}, {"DOWN", GLFW_KEY_DOWN}, {"ESC", GLFW_KEY_ESCAPE},
            {"F2", GLFW_KEY_F2}, {"F3", GLFW_KEY_F3}, {"LEFT", GLFW_KEY_LEFT}, {"RIGHT", GLFW_KEY_RIGHT},
            {"BACKSPACE", GLFW_KEY_BACKSPACE}, {"PAGE_DOWN", GLFW_KEY_PAGE_DOWN}};
        const auto found = named.find(name);
        return found == named.end() ? -1 : found->second;
    }

    const char* modeName(conquest::ConquestSession::Mode mode) {
        using Mode = conquest::ConquestSession::Mode;
        switch (mode) {
        case Mode::Map: return "Map";
        case Mode::Docked: return "Docked";
        case Mode::Briefing: return "Briefing";
        case Mode::Combat: return "Combat";
        case Mode::Report: return "Report";
        case Mode::Ended: return "Ended";
        case Mode::Contact: return "Contact";
        }
        return "?";
    }
}

UiScript* UiScript::fromEnvironment() {
    const char* path = std::getenv("VL_SCRIPT");
    if (!path) return nullptr;
    std::ifstream file(path);
    if (!file) {
        std::fprintf(stderr, "VL_SCRIPT: cannot read %s\n", path);
        return nullptr;
    }
    auto* script = new UiScript();
    const char* dir = std::getenv("VL_SHOT_DIR");
    script->m_dir = dir ? dir : "/tmp/vlshots";
    std::string line;
    while (std::getline(file, line)) script->m_lines.push_back(line);
    script->m_log.open(script->m_dir + "/log.txt");
    return script;
}

std::map<std::string, std::string> UiScript::state(Game& game) const {
    std::map<std::string, std::string> result;
    auto* session = game.gamePlay().conquest();
    result["conquest"] = session ? "yes" : "no";
    result["menu"] = game.mainMenuVisible() ? "visible" : "hidden";
    if (!session) return result;
    result["mode"] = modeName(session->mode());
    result["credits"] = std::to_string(session->credits());
    result["ships"] = std::to_string(session->ships().size());
    result["cargoUsed"] = std::to_string(session->cargoUsed());
    result["tab"] = std::to_string(static_cast<int>(session->tab()));
    result["canDock"] = session->canDock() ? "yes" : "no";
    result["activeJobs"] = std::to_string(session->activeJobs());
    result["message"] = session->message();
    for (std::size_t i = 0; i < session->ships().size(); ++i)
        result["ship" + std::to_string(i)] = std::to_string(session->ships()[i].hull);
    result["debt"] = std::to_string(session->wageDebt());
    result["year"] = std::to_string(session->year());
    result["reserve"] = std::to_string(session->crewReserve().size());
    result["offers"] = std::to_string(session->barOffers().size());
    result["fielded"] = std::to_string(session->fieldedShips().size());
    result["items"] = std::to_string(session->inventory().size());
    if (!session->ships().empty() && !session->ships()[0].weapons.empty())
        result["weapon0"] = std::to_string(session->ships()[0].weapons[0]);
    if (const auto fleet = session->playerFleet()) {
        const auto* ours = session->world().fleet(*fleet);
        result["fleetAt"] = std::to_string(ours->at);
        result["detailed"] = session->detailed() ? "yes" : "no";
        result["fleetMoving"] = ours->moving ? "yes" : "no";
        result["fleetX"] = std::to_string(ours->position.x);
        result["fleetY"] = std::to_string(ours->position.y);
        result["fleetState"] = std::to_string(static_cast<int>(ours->state));
    }
    return result;
}

void UiScript::capture(const std::string& name) {
    GLFWwindow* window = glfwGetCurrentContext();
    int w = 0, h = 0;
    glfwGetFramebufferSize(window, &w, &h);
    std::vector<unsigned char> pixels(static_cast<std::size_t>(w) * h * 3);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    // glReadPixels is bottom-up; write the rows top-down.
    std::ofstream out(m_dir + "/" + name + ".ppm", std::ios::binary);
    out << "P6\n" << w << " " << h << "\n255\n";
    for (int y = h - 1; y >= 0; --y)
        out.write(reinterpret_cast<const char*>(&pixels[static_cast<std::size_t>(y) * w * 3]), w * 3);
    m_log << "shot " << name << " " << w << "x" << h << "\n";
}

void UiScript::click(GamePlay& gamePlay, float x, float y, bool right) {
    GLFWwindow* window = glfwGetCurrentContext();
    int w = 1, h = 1;
    glfwGetWindowSize(window, &w, &h);
    glfwSetCursorPos(window, x * w, y * h);
    gamePlay.scene().stationMouse(right ? GLFW_MOUSE_BUTTON_RIGHT : GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS, {x, y});
}

bool UiScript::findFleet(Game& game, bool docking) {
    const auto* session = game.gamePlay().conquest();
    if (!session) return false;
    const auto own = session->playerFleet();
    for (const auto& entry : session->world().fleets()) {
        const auto& fleet = entry.second;
        if ((own && entry.first == *own) || fleet.docked || fleet.state != conquest::FleetState::Idle ||
            !session->fleetLabelled(entry.first)) continue;
        if (docking && fleet.dockProgress <= 0) continue;
        m_fleet = entry.first;
        float x = 0, y = 0;
        // Only fleets that are visible on the map, away from the text strips.
        if (fleetPoint(game, x, y) && x > 0.1f && x < 0.85f && y > 0.2f && y < 0.75f) return true;
    }
    return false;
}

bool UiScript::fleetPoint(Game& game, float& x, float& y) const {
    const auto* session = game.gamePlay().conquest();
    const auto* fleet = session ? session->world().fleet(m_fleet) : nullptr;
    if (!fleet) return false;
    const auto places = conquest::mapfleets::places(*session);
    const auto found = places.find(m_fleet);
    if (found == places.end()) return false;
    GLFWwindow* window = glfwGetCurrentContext();
    int w = 1, h = 1;
    glfwGetWindowSize(window, &w, &h);
    const auto at = conquest::mapspace::toScreen(found->second, float(w) / float(h),
        {session->viewCenter(), session->viewZoom()});
    x = at.x;
    y = at.y;
    return true;
}

void UiScript::run(Game& game, const std::string& line) {
    std::istringstream in(line);
    std::string command;
    in >> command;
    m_log << "> " << line << "\n";
    auto* gamePlay = &game.gamePlay();
    if (command == "conquest") {
        game.startConquestFromMenu();
    } else if (command == "retreat") {
        // Patrols are live, so a contact may or may not have happened; this keeps scripts steady.
        auto* session = gamePlay->conquest();
        if (session && session->mode() == conquest::ConquestSession::Mode::Briefing) session->retreat();
    } else if (command == "endcombat") {
        // Testing shortcut: needs VL_CONQUEST_DEBUG in the environment of the Conquest server.
        std::string result;
        in >> result;
        auto* session = gamePlay->conquest();
        if (session) session->debugEndCombat(result != "lose");
    } else if (command == "zoom") {
        float zoom = 1;
        in >> zoom;
        if (auto* session = gamePlay->conquest()) session->setZoom(zoom);
    } else if (command == "credits") {
        unsigned amount = 0;
        in >> amount;
        if (auto* session = gamePlay->conquest()) session->debugGrant(amount);
    } else if (command == "wait") {
        double seconds = 0;
        in >> seconds;
        m_resumeAt = glfwGetTime() + seconds;
    } else if (command == "key") {
        std::string name;
        in >> name;
        const int code = keyCode(name);
        if (code < 0) { m_log << "FAIL unknown key " << name << "\n"; ++m_failures; }
        else if (!gamePlay->scene().stationKey(code)) gamePlay->scene().combatKey(code, 0);
    } else if (command == "click") {
        float x = 0, y = 0;
        std::string button;
        in >> x >> y >> button;
        click(*gamePlay, x, y, button == "right");
    } else if (command == "clicknode") {
        // Clicks where the named node is right now; nodes orbit, so fixed coordinates would miss.
        std::string name;
        std::getline(in >> std::ws, name);
        bool found = false;
        if (const auto* session = gamePlay->conquest()) {
            GLFWwindow* window = glfwGetCurrentContext();
            int w = 1, h = 1;
            glfwGetWindowSize(window, &w, &h);
            for (const auto& entry : session->world().nodes()) {
                if (entry.second.name != name) continue;
                const auto at = conquest::mapspace::toScreen(entry.second.position, float(w) / float(h),
                    {session->viewCenter(), session->viewZoom()});
                click(*gamePlay, at.x, at.y, false);
                found = true;
            }
        }
        if (!found) { m_log << "FAIL no node " << name << "\n"; ++m_failures; }
    } else if (command == "waitfleet") {
        double seconds = 0;
        in >> m_waitFleet >> seconds;
        m_waitUntil = glfwGetTime() + seconds;
    } else if (command == "hoverfleet" || command == "clickfleet") {
        float x = 0, y = 0;
        if (!fleetPoint(game, x, y)) { m_log << "FAIL no fleet picked\n"; ++m_failures; }
        else if (command == "clickfleet") click(*gamePlay, x, y, false);
        else {
            GLFWwindow* window = glfwGetCurrentContext();
            int w = 1, h = 1;
            glfwGetWindowSize(window, &w, &h);
            glfwSetCursorPos(window, x * w, y * h);
        }
    } else if (command == "expect") {
        std::string field, value;
        in >> field;
        std::getline(in >> std::ws, value);
        const auto current = state(game);
        const auto found = current.find(field);
        const bool ok = found != current.end() && found->second == value;
        m_log << (ok ? "PASS " : "FAIL ") << field << " == " << value;
        if (!ok) { m_log << " (was " << (found == current.end() ? "<missing>" : found->second) << ")"; ++m_failures; }
        m_log << "\n";
    } else if (command == "shot") {
        std::string name;
        in >> name;
        capture(name);
    } else if (command == "dump") {
        for (const auto& entry : state(game)) m_log << "  " << entry.first << " = " << entry.second << "\n";
    } else if (command == "quit") {
        m_finished = true;
    } else if (!command.empty() && command[0] != '#') {
        m_log << "FAIL unknown command " << command << "\n";
        ++m_failures;
    }
    m_log.flush();
}

void UiScript::step(Game& game) {
    if (m_finished) return;
    // Let the first frames render before driving anything.
    if (m_warmupFrames < 120) { ++m_warmupFrames; return; }
    if (!m_waitFleet.empty()) {
        if (findFleet(game, m_waitFleet == "docking")) m_log << "fleet " << m_fleet << " picked\n";
        else if (glfwGetTime() < m_waitUntil) return;
        else { m_log << "FAIL no " << m_waitFleet << " fleet in time\n"; ++m_failures; }
        m_waitFleet.clear();
        m_log.flush();
    }
    while (m_next < m_lines.size() && glfwGetTime() >= m_resumeAt) {
        const auto line = m_lines[m_next++];
        run(game, line);
        // A shot reads the frame that is drawn after the previous command took effect.
        if (line.rfind("shot", 0) == 0 || m_finished) break;
        if (line.rfind("wait", 0) == 0) break;
    }
    if (m_next >= m_lines.size() && glfwGetTime() >= m_resumeAt) {
        m_log << (m_failures ? "RESULT FAIL " : "RESULT PASS ") << m_failures << " failure(s)\n";
        m_log.flush();
        m_finished = true;
    }
}
