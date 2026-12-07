#include "conqueststation.h"

#include <algorithm>
#include <cmath>

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glow/Program.h>
#include <glow/Texture.h>

#include "campaign/conquest/conquestsession.h"
#include "display/rendering/screenquad.h"
#include "display/rendering/shaderloader.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"
#include "resource/ddstexture.h"
#include "ui/uifont.h"

namespace conquest {

namespace {
    const glm::vec3 Accent(0.30f, 0.83f, 0.90f), Muted(0.48f, 0.63f, 0.71f), White(0.92f);
    const glm::vec3 Panel(0.035f, 0.065f, 0.10f), Positive(0.45f, 0.92f, 0.55f), Warn(0.98f, 0.66f, 0.25f),
        Bad(0.95f, 0.38f, 0.33f);
    constexpr float RowHeight = 0.058f, ListTop = 0.235f;

    using Tab = ConquestSession::Tab;
    constexpr std::array<const char*, 4> TabNames{"MARKET", "JOBS", "SHIPYARD", "HANGAR"};

    std::string credits(std::uint32_t value) { return std::to_string(value) + " CR"; }

    std::string jobText(const ConquestSession& session, const Job& job) {
        if (job.kind == JobKind::Deliver)
            return "DELIVER " + std::to_string(job.amount) + " " + goodInfo(job.good).name + " TO " +
                session.world().node(job.destination)->name;
        return "DESTROY " + std::to_string(job.amount) + " " + ConquestSession::factionName(job.faction) + " SHIPS";
    }

    std::string weaponName(std::uint8_t id) { return id ? catalogWeapon(id).name : "EMPTY"; }
    std::uint32_t weaponPrice(std::uint8_t id) { return id ? catalogWeapon(id).price : 0; }

    std::string shipName(const OwnedShip& ship) { return hullInfo(ship.hull).name; }
}

ConquestStation::ConquestStation(): m_quad(new ScreenQuad()) {}
ConquestStation::~ConquestStation() = default;

void ConquestStation::beforeContextDestroy() {
    m_panel = nullptr;
    m_backgroundProgram = nullptr;
    for (auto& texture : m_backgrounds) texture = nullptr;
}

void ConquestStation::initialize() {
    m_panel = new glow::Program();
    m_panel->attach(createShaderFromFile(GL_VERTEX_SHADER, "data/shader/hud/hudoverlay.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER, "data/shader/hud/hudoverlay.frag"));
    m_backgroundProgram = new glow::Program();
    m_backgroundProgram->attach(createShaderFromFile(GL_VERTEX_SHADER, "data/shader/ui/stationbackground.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER, "data/shader/ui/stationbackground.frag"));
    // Tab order: market, jobs (the bar), shipyard (the hangar), hangar (the armory).
    const char* names[]{"market", "bar", "hangar", "armory"};
    for (std::size_t i = 0; i < m_backgrounds.size(); ++i) {
        const std::string path = std::string("data/ui/station/") + names[i] + ".dds";
        m_backgrounds[i] = new glow::Texture(GL_TEXTURE_2D);
        if (!DdsTexture::loadImage2d(m_backgrounds[i], path))
            throw std::runtime_error("Could not load station background: " + path);
        m_backgrounds[i]->setParameter(GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        m_backgrounds[i]->setParameter(GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        m_backgrounds[i]->setParameter(GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        m_backgrounds[i]->setParameter(GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
}

void ConquestStation::rectangle(glm::vec4 b, glm::vec3 color, float opacity) {
    m_panel->use();
    m_panel->setUniform("panelBounds", glm::vec4(b.x * 2 - 1, 1 - (b.y + b.w) * 2, b.z * 2, b.w * 2));
    m_panel->setUniform("panelColor", color);
    m_panel->setUniform("panelOpacity", opacity);
    m_quad->draw();
}

void ConquestStation::background(std::size_t index) {
    m_backgroundProgram->use();
    m_backgroundProgram->setUniform("panelBounds", glm::vec4(-1, -1, 2, 2));
    m_backgroundProgram->setUniform("background", 0);
    // Crop to cover the screen so voxel blocks stay square.
    int w = 0, h = 0;
    glfwGetWindowSize(glfwGetCurrentContext(), &w, &h);
    glm::vec2 scale(1.0f);
    if (w > 0 && h > 0) {
        const float screenAspect = float(w) / float(h), imageAspect = 688.0f / 384.0f;
        if (screenAspect < imageAspect) scale.x = screenAspect / imageAspect;
        else scale.y = imageAspect / screenAspect;
    }
    m_backgroundProgram->setUniform("uvScale", scale);
    m_backgroundProgram->setUniform("uvCenter", glm::vec2(0.5f));
    glActiveTexture(GL_TEXTURE0);
    m_backgrounds.at(index)->bind();
    m_quad->draw();
}

void ConquestStation::text(const std::string& value, glm::vec2 position, float height, glm::vec3 color, float width) {
    UiFont::instance()->drawScreen(value, position, height, glm::vec4(color, 1), FontAlign::LEFT, width);
}

void ConquestStation::button(glm::vec4 b, const std::string& label, bool enabled, Action action, Action secondary) {
    const bool hover = enabled && m_pointer.x >= b.x && m_pointer.x <= b.x + b.z &&
        m_pointer.y >= b.y && m_pointer.y <= b.y + b.w;
    rectangle(b, hover ? Accent : enabled ? glm::vec3(0.10f, 0.22f, 0.30f) : glm::vec3(0.07f, 0.09f, 0.11f),
        hover ? 0.9f : 0.9f);
    text(label, {b.x + 0.008f, b.y + b.w * 0.5f - 0.009f}, 0.018f, hover ? Panel : enabled ? White : Muted, b.z);
    if (enabled) m_hits.push_back({b, std::move(action), std::move(secondary)});
}

void ConquestStation::row(glm::vec4 b, bool selected, Action primary) {
    const bool hover = m_pointer.x >= b.x && m_pointer.x <= b.x + b.z && m_pointer.y >= b.y && m_pointer.y <= b.y + b.w;
    rectangle(b, selected ? glm::vec3(0.12f, 0.30f, 0.40f) : Panel, selected ? 0.85f : hover ? 0.7f : 0.5f);
    // Rows go first so the buttons on top of them win the click.
    m_hits.insert(m_hits.begin(), {b, std::move(primary), {}});
}

std::size_t ConquestStation::rowCount(const ConquestSession& session) const {
    switch (session.tab()) {
    case Tab::Market: return GoodCount;
    case Tab::Jobs: {
        std::size_t offers = 0;
        for (const auto& job : session.jobs()) offers += job.offeredAt == session.dockedAt() && !job.accepted;
        return offers;
    }
    case Tab::Shipyard: return HullCount;
    case Tab::Hangar: return session.ships().size();
    }
    return 0;
}

void ConquestStation::drawMarket(ConquestSession& session) {
    const auto* market = session.market();
    if (!market) return;
    text("GOOD", {0.06f, 0.20f}, 0.014f, Muted, 0.2f);
    text("BUY", {0.28f, 0.20f}, 0.014f, Muted, 0.1f);
    text("SELL", {0.40f, 0.20f}, 0.014f, Muted, 0.1f);
    text("STOCK", {0.52f, 0.20f}, 0.014f, Muted, 0.1f);
    text("HELD", {0.62f, 0.20f}, 0.014f, Muted, 0.1f);
    for (std::size_t i = 0; i < GoodCount; ++i) {
        const auto good = static_cast<Good>(i);
        const float y = ListTop + i * RowHeight;
        row({0.04f, y, 0.92f, RowHeight - 0.006f}, m_row == i, [i, this](ConquestSession&) { m_row = i; });
        const auto buy = session.buyPrice(good), sell = session.sellPrice(good);
        const auto base = goodInfo(good).basePrice;
        const bool cheap = buy * 10 < base * 9, dear = buy * 10 > base * 11;
        text(goodInfo(good).name, {0.06f, y + 0.016f}, 0.02f, White, 0.2f);
        text(credits(buy) + (cheap ? " LOW" : dear ? " HIGH" : ""), {0.28f, y + 0.016f}, 0.018f,
            cheap ? Positive : dear ? Warn : White, 0.12f);
        text(credits(sell), {0.40f, y + 0.016f}, 0.018f, White, 0.1f);
        text(std::to_string(market->available(good)), {0.52f, y + 0.016f}, 0.018f, White, 0.1f);
        text(std::to_string(session.cargo(good)), {0.62f, y + 0.016f}, 0.018f, session.cargo(good) ? Accent : Muted, 0.1f);
        const float by = y + 0.007f, bh = RowHeight - 0.02f;
        button({0.70f, by, 0.06f, bh}, "BUY", true, [good](ConquestSession& s) { s.buy(good, 1); });
        button({0.77f, by, 0.06f, bh}, "BUY 5", true, [good](ConquestSession& s) { s.buy(good, 5); });
        button({0.84f, by, 0.05f, bh}, "SELL", session.cargo(good) > 0, [good](ConquestSession& s) { s.sell(good, 1); });
        button({0.895f, by, 0.06f, bh}, "ALL", session.cargo(good) > 0,
            [good](ConquestSession& s) { s.sell(good, s.cargo(good)); });
    }
    text("PRICES MOVE AS YOU TRADE, AND WITH THE OWNER'S STANDING TOWARDS YOU. CARRY CHEAP GOODS TO WHERE THEY ARE SCARCE.",
        {0.06f, ListTop + GoodCount * RowHeight + 0.02f}, 0.015f, Muted, 0.88f);
}

void ConquestStation::drawJobs(ConquestSession& session) {
    text("OFFERED HERE", {0.06f, 0.20f}, 0.014f, Muted, 0.3f);
    std::size_t index = 0;
    float y = ListTop;
    for (const auto& job : session.jobs()) {
        if (job.offeredAt != session.dockedAt() || job.accepted) continue;
        const auto id = job.id;
        const auto i = index++;
        row({0.04f, y, 0.92f, RowHeight - 0.006f}, m_row == i, [i, this](ConquestSession&) { m_row = i; });
        text(jobText(session, job), {0.06f, y + 0.016f}, 0.018f, White, 0.6f);
        text("+" + credits(job.reward), {0.66f, y + 0.016f}, 0.018f, Positive, 0.12f);
        button({0.82f, y + 0.007f, 0.12f, RowHeight - 0.02f}, "ACCEPT", true,
            [id](ConquestSession& s) { s.acceptJob(id); });
        y += RowHeight;
    }
    if (index == 0) text("NO JOBS RIGHT NOW. CHECK BACK AFTER SOME TIME.", {0.06f, y + 0.016f}, 0.018f, Muted, 0.8f);
    y = std::max(y, ListTop + 3 * RowHeight) + 0.03f;
    text("ACTIVE JOBS " + std::to_string(session.activeJobs()) + "/" + std::to_string(ConquestSession::MaxActiveJobs),
        {0.06f, y}, 0.014f, Muted, 0.4f);
    y += 0.03f;
    for (const auto& job : session.jobs()) {
        if (!job.accepted) continue;
        rectangle({0.04f, y, 0.92f, RowHeight - 0.006f}, Panel, 0.5f);
        std::string detail = job.kind == JobKind::Bounty
            ? "  " + std::to_string(job.progress) + "/" + std::to_string(job.amount) : "";
        text(jobText(session, job) + detail, {0.06f, y + 0.016f}, 0.018f, Accent, 0.7f);
        text("+" + credits(job.reward), {0.80f, y + 0.016f}, 0.018f, Positive, 0.12f);
        y += RowHeight;
    }
}

void ConquestStation::drawShipyard(ConquestSession& session) {
    text("FOR SALE", {0.06f, 0.20f}, 0.014f, Muted, 0.3f);
    text("YOUR FLEET " + std::to_string(session.ships().size()) + "/" + std::to_string(ConquestSession::MaxShips) +
        "   HOLD " + std::to_string(session.cargoCapacity()), {0.52f, 0.20f}, 0.014f, Muted, 0.4f);
    for (std::uint8_t hull = 0; hull < HullCount; ++hull) {
        const float y = ListTop + hull * RowHeight * 1.15f;
        const auto& info = hullInfo(hull);
        const bool affordable = session.credits() >= info.price && session.ships().size() < ConquestSession::MaxShips;
        row({0.04f, y, 0.46f, RowHeight * 1.15f - 0.006f}, m_row == hull, [hull, this](ConquestSession&) { m_row = hull; });
        text(info.name, {0.055f, y + 0.012f}, 0.019f, White, 0.3f);
        text("GUNS " + std::to_string(info.hardpoints) + "  CARGO " + std::to_string(info.cargo),
            {0.055f, y + 0.038f}, 0.014f, Muted, 0.3f);
        button({0.32f, y + 0.014f, 0.16f, RowHeight - 0.014f}, info.price ? credits(info.price) : "FREE", affordable,
            [hull](ConquestSession& s) { s.buyShip(hull); });
    }
    for (std::size_t i = 0; i < session.ships().size(); ++i) {
        const float y = ListTop + i * RowHeight * 1.15f;
        const auto& ship = session.ships()[i];
        rectangle({0.52f, y, 0.44f, RowHeight * 1.15f - 0.006f}, Panel, 0.6f);
        text((i == 0 ? "FLAGSHIP  " : "") + shipName(ship), {0.535f, y + 0.012f}, 0.019f, i == 0 ? Accent : White, 0.3f);
        text("VALUE " + credits(shipValue(ship)), {0.535f, y + 0.038f}, 0.014f, Muted, 0.3f);
        button({0.80f, y + 0.014f, 0.14f, RowHeight - 0.014f}, "SELL " + credits(shipValue(ship) / 2),
            session.ships().size() > 1, [i](ConquestSession& s) { s.sellShip(i); });
    }
}

void ConquestStation::drawHangar(ConquestSession& session) {
    m_ship = std::min(m_ship, session.ships().size() - 1);
    text("FLEET", {0.06f, 0.20f}, 0.014f, Muted, 0.2f);
    for (std::size_t i = 0; i < session.ships().size(); ++i) {
        const float y = ListTop + i * RowHeight;
        row({0.04f, y, 0.26f, RowHeight - 0.006f}, m_ship == i, [i, this](ConquestSession&) { m_ship = i; });
        text((i == 0 ? "* " : "") + shipName(session.ships()[i]), {0.055f, y + 0.016f}, 0.018f,
            m_ship == i ? White : Muted, 0.24f);
    }
    const auto& ship = session.ships()[m_ship];
    text(shipName(ship) + "   CARGO " + std::to_string(hullInfo(ship.hull).cargo),
        {0.34f, 0.20f}, 0.014f, Muted, 0.6f);
    const auto ship_ = m_ship;
    for (std::size_t slot = 0; slot < ship.weapons.size(); ++slot) {
        const float y = ListTop + slot * RowHeight * 0.85f, h = RowHeight * 0.85f - 0.006f;
        rectangle({0.34f, y, 0.62f, h}, Panel, 0.6f);
        const auto current = ship.weapons[slot];
        const auto next = static_cast<std::uint8_t>((current + 1) % (WeaponCatalogSize + 1));
        const auto previous = static_cast<std::uint8_t>((current + WeaponCatalogSize) % (WeaponCatalogSize + 1));
        text("GUN " + std::to_string(slot + 1), {0.35f, y + 0.012f}, 0.016f, Muted, 0.08f);
        text(weaponName(current), {0.43f, y + 0.012f}, 0.016f, White, 0.24f);
        button({0.69f, y + 0.005f, 0.04f, h - 0.01f}, "-", true,
            [=](ConquestSession& s) { s.setWeapon(ship_, slot, previous); });
        button({0.74f, y + 0.005f, 0.04f, h - 0.01f}, "+", true,
            [=](ConquestSession& s) { s.setWeapon(ship_, slot, next); },
            [=](ConquestSession& s) { s.setWeapon(ship_, slot, previous); });
        const auto price = weaponPrice(next), refund = weaponPrice(current) / 2;
        text("NEXT " + weaponName(next) + (price > refund ? "  -" + credits(price - refund) :
            refund > price ? "  +" + credits(refund - price) : ""),
            {0.80f, y + 0.012f}, 0.012f, price > refund ? Warn : Positive, 0.16f);
    }
    const float y = ListTop + ship.weapons.size() * RowHeight * 0.85f + 0.01f;
    const auto shieldNext = static_cast<std::uint8_t>((ship.shield + 1) % (ShieldCatalogSize + 1));
    rectangle({0.34f, y, 0.62f, RowHeight - 0.006f}, Panel, 0.6f);
    text("SHIELD", {0.35f, y + 0.016f}, 0.016f, Muted, 0.08f);
    text(catalogShield(ship.shield).name, {0.43f, y + 0.016f}, 0.016f, White, 0.24f);
    button({0.74f, y + 0.007f, 0.04f, RowHeight - 0.02f}, "+", true,
        [=](ConquestSession& s) { s.setShield(ship_, shieldNext); });
    text("NEXT " + catalogShield(shieldNext).name, {0.80f, y + 0.016f}, 0.012f, Muted, 0.16f);
}

void ConquestStation::draw(ConquestSession& session) {
    GLint program, sourceRgb, destinationRgb, sourceAlpha, destinationAlpha;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_BLEND_SRC_RGB, &sourceRgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &destinationRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &sourceAlpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &destinationAlpha);
    if (!m_panel) initialize();
    const bool depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND), cull = glIsEnabled(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    double cursorX = 0, cursorY = 0;
    int w = 1, h = 1;
    glfwGetCursorPos(glfwGetCurrentContext(), &cursorX, &cursorY);
    glfwGetWindowSize(glfwGetCurrentContext(), &w, &h);
    m_pointer = {cursorX / std::max(w, 1), cursorY / std::max(h, 1)};
    m_hits.clear();
    m_row = std::min(m_row, std::max<std::size_t>(rowCount(session), 1) - 1);

    const auto tab = static_cast<std::size_t>(session.tab());
    background(tab);
    // Tinted panels keep the text readable on the busy art.
    rectangle({0, 0, 1, 1}, {0.01f, 0.025f, 0.05f}, 0.55f);
    rectangle({0, 0, 1, 0.19f}, {0.01f, 0.025f, 0.05f}, 0.8f);
    rectangle({0.02f, 0.19f, 0.96f, 0.69f}, {0.01f, 0.025f, 0.05f}, 0.72f);
    rectangle({0, 0.89f, 1, 0.11f}, {0.01f, 0.025f, 0.05f}, 0.8f);

    text(session.world().node(session.dockedAt())->name, {0.04f, 0.03f}, 0.042f, Accent, 0.5f);
    text("CREDITS " + credits(session.credits()), {0.56f, 0.03f}, 0.022f, White, 0.4f);
    text("HOLD " + std::to_string(session.cargoUsed()) + "/" + std::to_string(session.cargoCapacity()) +
        "   SHIPS " + std::to_string(session.ships().size()), {0.56f, 0.065f}, 0.016f, Muted, 0.4f);
    for (std::size_t i = 0; i < TabNames.size(); ++i) {
        const auto target = static_cast<Tab>(i);
        const bool active = i == tab;
        const glm::vec4 bounds(0.04f + i * 0.145f, 0.115f, 0.135f, 0.05f);
        rectangle(bounds, active ? Accent : glm::vec3(0.10f, 0.22f, 0.30f), active ? 0.95f : 0.85f);
        text(std::to_string(i + 1) + " " + TabNames[i], {bounds.x + 0.008f, bounds.y + 0.016f}, 0.018f,
            active ? Panel : White, 0.13f);
        m_hits.push_back({bounds, [target, this](ConquestSession& s) { s.setTab(target); m_row = 0; }, {}});
    }
    button({0.82f, 0.115f, 0.14f, 0.05f}, "U UNDOCK", true, [](ConquestSession& s) { s.undock(); });

    switch (session.tab()) {
    case Tab::Market: drawMarket(session); break;
    case Tab::Jobs: drawJobs(session); break;
    case Tab::Shipyard: drawShipyard(session); break;
    case Tab::Hangar: drawHangar(session); break;
    }

    text(session.message(), {0.04f, 0.905f}, 0.018f, White, 0.92f);
    text("1-4 TABS   UP/DOWN SELECT   ENTER BUY / ACCEPT   S SELL   U UNDOCK   RIGHT CLICK + = PREVIOUS GUN",
        {0.04f, 0.945f}, 0.013f, Muted, 0.92f);

    glUseProgram(program);
    glBlendFuncSeparate(sourceRgb, destinationRgb, sourceAlpha, destinationAlpha);
    if (depth) glEnable(GL_DEPTH_TEST);
    if (!blend) glDisable(GL_BLEND);
    if (cull) glEnable(GL_CULL_FACE);
}

bool ConquestStation::key(int key, ConquestSession& session) {
    const auto tabs = static_cast<int>(TabNames.size());
    if (key >= GLFW_KEY_1 && key < GLFW_KEY_1 + tabs) {
        session.setTab(static_cast<Tab>(key - GLFW_KEY_1));
        m_row = 0;
        return true;
    }
    const auto count = rowCount(session);
    auto& selected = session.tab() == Tab::Hangar ? m_ship : m_row;
    switch (key) {
    case GLFW_KEY_TAB:
        session.setTab(static_cast<Tab>((static_cast<int>(session.tab()) + 1) % tabs));
        m_row = 0;
        return true;
    case GLFW_KEY_UP: if (selected > 0) --selected; return true;
    case GLFW_KEY_DOWN: if (selected + 1 < count) ++selected; return true;
    case GLFW_KEY_U: session.undock(); return true;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_SPACE:
        if (session.tab() == Tab::Market) session.buy(static_cast<Good>(m_row), 1);
        else if (session.tab() == Tab::Shipyard) session.buyShip(static_cast<std::uint8_t>(m_row));
        else if (session.tab() == Tab::Jobs) {
            std::size_t index = 0;
            for (const auto& job : session.jobs()) {
                if (job.offeredAt != session.dockedAt() || job.accepted) continue;
                if (index++ == m_row) { session.acceptJob(job.id); break; }
            }
        }
        return true;
    case GLFW_KEY_S:
        if (session.tab() == Tab::Market) session.sell(static_cast<Good>(m_row), 1);
        else if (session.tab() == Tab::Hangar || session.tab() == Tab::Shipyard)
            session.sellShip(session.tab() == Tab::Hangar ? m_ship : std::min(m_row, session.ships().size() - 1));
        return true;
    default: return false;
    }
}

bool ConquestStation::mouse(int button, int action, glm::vec2 pointer, ConquestSession& session) {
    if (action != GLFW_PRESS) return true;
    const bool secondary = button == GLFW_MOUSE_BUTTON_RIGHT;
    if (button != GLFW_MOUSE_BUTTON_LEFT && !secondary) return true;
    // Later hits sit on top of earlier ones.
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it) {
        const auto& b = it->bounds;
        if (pointer.x < b.x || pointer.x > b.x + b.z || pointer.y < b.y || pointer.y > b.y + b.w) continue;
        if (secondary ? it->secondary : it->primary) (secondary ? it->secondary : it->primary)(session);
        return true;
    }
    return true;
}

}
