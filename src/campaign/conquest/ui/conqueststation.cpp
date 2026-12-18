#include "conqueststation.h"
#include "world/handler/splash.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glow/Program.h>
#include <glow/Texture.h>

#include "campaign/conquest/conquestsession.h"
#include "display/rendering/screenquad.h"
#include "display/rendering/shaderloader.h"
#include "equipment/rocketcatalog.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"
#include "resource/clusterloader.h"
#include "resource/ddstexture.h"
#include "resource/worldobjectbuilder.h"
#include "ui/uifont.h"
#include "voxel/voxel.h"
#include "voxel/specialvoxels/hardpointvoxel.h"

namespace conquest {

namespace {
    const glm::vec3 Accent(0.30f, 0.83f, 0.90f), Muted(0.48f, 0.63f, 0.71f), White(0.92f);
    const glm::vec3 Panel(0.035f, 0.065f, 0.10f), Positive(0.45f, 0.92f, 0.55f), Warn(0.98f, 0.66f, 0.25f),
        Bad(0.95f, 0.38f, 0.33f);
    constexpr float RowHeight = 0.058f, ListTop = 0.235f;

    using Tab = ConquestSession::Tab;
    constexpr std::array<const char*, 6> TabNames{"MARKET", "JOBS", "SHIPYARD", "HANGAR", "ARMOURY", "BAR"};
    constexpr std::size_t VisibleRows = 11;

    std::string credits(std::uint32_t value) { return std::to_string(value) + " CR"; }

    std::string jobText(const ConquestSession& session, const Job& job) {
        switch (job.kind) {
        case JobKind::Deliver:
            return "DELIVER " + std::to_string(job.amount) + " " + goodInfo(job.good).name + " TO " +
                session.world().node(job.destination)->name;
        case JobKind::Collect:
            return "COLLECT " + std::to_string(job.amount) + " " + goodInfo(job.good).name + " FOR " +
                session.world().node(job.destination)->name + " (BUY OR LOOT)";
        case JobKind::Raid:
            return "RAID " + std::to_string(job.amount) + " " + ConquestSession::factionName(job.faction) + " CONVOYS (ROB OR DESTROY)";
        case JobKind::SearchDestroy:
            return "SEARCH AND DESTROY " + std::to_string(job.amount) + " " + ConquestSession::factionName(job.faction) + " FLEETS";
        case JobKind::Blockade:
            return "BREAK THE BLOCKADE OF " + session.world().node(job.destination)->name + ": DESTROY " + std::to_string(job.amount) + " " +
                ConquestSession::factionName(job.faction) + " SHIPS";
        case JobKind::Escort:
            return "ESCORT A CONVOY TO " + session.world().node(job.destination)->name + " (RISKY)";
        default:
            return "DESTROY " + std::to_string(job.amount) + " " + ConquestSession::factionName(job.faction) + " SHIPS";
        }
    }

    std::string weaponName(std::uint8_t id) { return id ? catalogWeapon(id).name : "EMPTY"; }

    std::string mk(unsigned value) {
        static const char* numerals[]{"I", "II", "III", "IV", "V", "VI"};
        return std::string("MK ") + numerals[gear::clampMk(value) - 1];
    }
    std::string modName(std::uint8_t mod) { return gear::modInfo(static_cast<gear::Mod>(mod)).name; }

    using Item = ConquestSession::Item;
    std::string itemName(const Item& item) {
        switch (item.kind) {
        case Item::Weapon: return weaponName(item.id) + " " + mk(item.mk);
        case Item::Shield: return std::string(catalogShield(item.id).name) + " " + mk(item.mk);
        case Item::Reactor: return std::string(energyTier(item.id).name) + " REACTOR " + mk(item.mk);
        case Item::Thruster: return std::string(thrusterTier(item.id).name) + " THRUSTERS " + mk(item.mk);
        case Item::Launcher: return "ROCKET LAUNCHER " + mk(item.mk);
        default: return "MOD: " + modName(item.id);
        }
    }

    // Keeps the selected row inside a window of VisibleRows rows.
    std::size_t follow(std::size_t offset, std::size_t selected, std::size_t count) {
        if (selected < offset) offset = selected;
        if (selected >= offset + VisibleRows) offset = selected + 1 - VisibleRows;
        return std::min(offset, count > VisibleRows ? count - VisibleRows : 0);
    }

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
    case Tab::Shipyard: return session.shipsForSale().size();
    case Tab::Hangar: return session.ships().size();
    case Tab::Armoury:
        if (m_filter == Filter::Rockets) return session.rocketStock().size();
        {
            std::size_t count = 0;
            for (const auto& item : session.armouryStock())
                if (filterIncludes(m_filter, item)) ++count;
            return count;
        }
    case Tab::Bar: return session.barOffers().size();
    }
    return 0;
}

const ConquestStation::Preview& ConquestStation::preview(std::uint8_t hull) {
    const auto found = m_previews.find(hull);
    if (found != m_previews.end()) return found->second;
    Preview result;
    std::vector<Voxel*> voxels;
    ClusterLoader().load(WorldObjectBuilder::clusterPath(hullInfo(hull).key), &voxels);
    glm::ivec3 low(0), high(0);
    for (std::size_t i = 0; i < voxels.size(); ++i) {
        const auto* voxel = voxels[i];
        const auto color = voxel->visuals().color();
        result.voxels.push_back({voxel->cell(), glm::vec3(
            (color >> 16 & 0xff) / 255.0f, (color >> 8 & 0xff) / 255.0f, (color & 0xff) / 255.0f)});
        if (dynamic_cast<const HardpointVoxel*>(voxel)) result.mounts.push_back(voxel->cell());
        low = i == 0 ? voxel->cell() : glm::min(low, voxel->cell());
        high = i == 0 ? voxel->cell() : glm::max(high, voxel->cell());
        delete voxels[i];
    }
    std::sort(result.mounts.begin(), result.mounts.end(), [](const glm::ivec3& a, const glm::ivec3& b) {
        return a.x != b.x ? a.x < b.x : a.y != b.y ? a.y < b.y : a.z < b.z;
    });
    result.center = glm::vec3(low + high) * 0.5f;
    result.radius = std::max(glm::length(glm::vec3(high - low) + 1.0f) * 0.5f, 1.0f);
    return m_previews.emplace(hull, std::move(result)).first->second;
}

void ConquestStation::drawShip(const OwnedShip& ship, glm::vec4 area) {
    const Preview& shape = preview(ship.hull);
    const float yaw = 0.7f, tilt = 0.55f;
    const float c = std::cos(yaw), s = std::sin(yaw);
    const auto project = [&](glm::ivec3 cell) {
        const glm::vec3 p = glm::vec3(cell) - shape.center;
        const float x = p.x * c + p.z * s, z = -p.x * s + p.z * c;
        return glm::vec2(x, p.y * std::cos(tilt) - z * std::sin(tilt));
    };
    std::vector<std::pair<float, std::pair<glm::vec2, glm::vec3>>> voxels;
    for (const auto& voxel : shape.voxels) {
        const glm::vec3 p = glm::vec3(voxel.cell) - shape.center;
        voxels.push_back({-p.x * s + p.z * c, {project(voxel.cell), voxel.color}});
    }
    std::sort(voxels.begin(), voxels.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const float unit = std::min(area.w, area.z * 1.6f) / (2.0f * shape.radius);
    const glm::vec2 middle(area.x + area.z * 0.5f, area.y + area.w * 0.5f);
    const float size = unit * 1.2f;
    for (const auto& entry : voxels) {
        const glm::vec2 point = middle + glm::vec2(entry.second.first.x * unit / 1.6f,
            -entry.second.first.y * unit);
        rectangle({point.x - size / 3.2f, point.y - size / 2.0f, size / 1.6f, size},
            entry.second.second, 0.95f);
    }
    for (std::size_t i = 0; i < shape.mounts.size() && i < ship.weapons.size(); ++i) {
        const glm::vec2 p = project(shape.mounts[i]);
        const glm::vec2 point = middle + glm::vec2(p.x * unit / 1.6f, -p.y * unit);
        const glm::vec4 bounds{point.x - 0.012f, point.y - 0.018f, 0.024f, 0.036f};
        rectangle(bounds, m_slot == static_cast<int>(i) ? Warn : Accent, 0.95f);
        text(std::to_string(i + 1), {point.x - 0.004f, point.y - 0.008f}, 0.014f,
            Panel, 0.02f);
        m_hits.push_back({bounds, [this, i](ConquestSession&) { m_slot = static_cast<int>(i); }, {}});
    }
}

bool ConquestStation::filterIncludes(Filter filter, const Item& item) {
    switch (filter) {
    case Filter::Guns: return item.kind == Item::Weapon || item.kind == Item::Launcher;
    case Filter::Rockets: return false;
    case Filter::Shields: return item.kind == Item::Shield;
    case Filter::Energy: return item.kind == Item::Reactor || item.kind == Item::Thruster;
    case Filter::Mods: return item.kind == Item::Mod;
    }
    return true;
}

bool ConquestStation::fitsItem(const ConquestSession& session, const OwnedShip& ship, int slot,
    const Item& item) const {
    if (slot >= 0 && slot < static_cast<int>(ship.weapons.size())) {
        if (item.kind == Item::Weapon)
            return whyNotWeapon(ship, static_cast<std::size_t>(slot), item.id, item.mk, 0).empty();
        return item.kind == Item::Mod &&
            gear::modInfo(static_cast<gear::Mod>(item.id)).slot == gear::ModSlot::Weapon;
    }
    if (slot == ConquestSession::ShieldSlot)
        return item.kind == Item::Shield ? whyNotShield(ship, item.mk, 0).empty() && item.voxels >= hullInfo(ship.hull).shieldVoxels :
            item.kind == Item::Mod && gear::modInfo(static_cast<gear::Mod>(item.id)).slot == gear::ModSlot::Shield;
    if (slot == ConquestSession::ReactorSlot)
        return item.kind == Item::Reactor ? whyNotReactor(ship, item.mk, 0).empty() && item.voxels >= hullInfo(ship.hull).energyVoxels :
            item.kind == Item::Mod && gear::modInfo(static_cast<gear::Mod>(item.id)).slot == gear::ModSlot::Reactor;
    if (slot == ConquestSession::ThrusterSlot)
        return item.kind == Item::Thruster && whyNotThruster(ship, item.mk).empty() && item.voxels >= hullInfo(ship.hull).engineVoxels;
    if (slot == ConquestSession::LauncherSlot)
        return item.kind == Item::Launcher && whyNotLauncher(ship, item.mk).empty();
    return false;
}

void ConquestStation::drawItemStats(const ConquestSession& session, const OwnedShip& ship,
    std::optional<std::size_t> item) {
    const glm::vec4 area{0.04f, 0.235f, 0.25f, 0.60f};
    rectangle(area, Panel, 0.74f);
    text("SELECTED EQUIPMENT", {0.055f, 0.255f}, 0.014f, Accent, 0.2f);
    float y = 0.29f;
    const auto line = [&](const std::string& label, const std::string& value, glm::vec3 color = White) {
        text(label, {0.055f, y}, 0.012f, Muted, 0.1f);
        text(value, {0.14f, y}, 0.014f, color, 0.13f);
        y += 0.034f;
    };
    if (item && *item < session.inventory().size()) {
        const auto value = session.inventory()[*item];
        text(itemName(value), {0.055f, y}, 0.018f, White, 0.22f);
        y += 0.045f;
        if (value.kind == Item::Weapon) {
            const auto weapon = catalogWeapon(value.id);
            line("ROLE", weapon.role);
            line("RANGE", std::to_string(static_cast<int>(weapon.profile.range)) + " U");
            line("SHIELD", std::to_string(static_cast<int>(weapon.profile.shield)));
            line("HULL", std::to_string(static_cast<int>(weapon.profile.normal)));
            line("ENERGY", std::to_string(static_cast<int>(weapon.energyCost)));
        } else if (value.kind == Item::Shield) {
            const auto shield = catalogShield(value.id);
            const auto& hull = hullInfo(ship.hull);
            const auto& curves = gear::curves();
            const float power = gear::shieldPower(value.mk) * static_cast<float>(hull.shieldVoxels);
            line("CAPACITY", std::to_string(static_cast<int>(std::lround(shield.capacity * 100))) + "%");
            line("REGEN", std::to_string(static_cast<int>(std::lround(shield.regeneration * 100))) + "%");
            line("DELAY", std::to_string(static_cast<int>(shield.rechargeDelay)) + " S");
            line("ON SHIP", std::to_string(static_cast<int>(power * curves.shieldPerVoxel * shield.capacity)) + " + " +
                std::to_string(static_cast<int>(power * curves.shieldRegenPerVoxel * shield.regeneration)) + "/S (" +
                std::to_string(hull.shieldVoxels) + " VOXELS)");
        } else if (value.kind == Item::Reactor) {
            const auto energy = energyTier(value.id);
            line("CAPACITY", std::to_string(static_cast<int>(energy.capacity * 100)) + "%");
            line("REGEN", std::to_string(static_cast<int>(energy.regeneration * 100)) + "%");
            const auto& hull = hullInfo(ship.hull);
            line("ON SHIP", std::to_string(static_cast<int>(hull.energy * energy.capacity * gear::reactorPower(value.mk))) +
                " (" + std::to_string(hull.energyVoxels) + " VOXELS)");
        } else if (value.kind == Item::Thruster) {
            const auto& variant = thrusterTier(value.id);
            line("SPEED", std::to_string(static_cast<int>(std::lround(gear::thrusterPower(value.mk) * variant.speed * 100))) + "%");
            line("ACCEL", std::to_string(static_cast<int>(std::lround(gear::thrusterPower(value.mk) * variant.acceleration * 100))) + "%");
            line("TURNING", std::to_string(static_cast<int>(std::lround(gear::thrusterPower(value.mk) * variant.turn * 100))) + "%");
        } else if (value.kind == Item::Launcher) {
            line("TIER", mk(value.mk));
            line("CAPACITY", std::to_string(rocketCapacity(ship)));
            line("COOLDOWN", std::to_string(static_cast<int>(rockets::cooldownScale(value.mk) * 100)) + "%");
        } else {
            text(gear::modInfo(static_cast<gear::Mod>(value.id)).effect,
                {0.055f, y}, 0.013f, Positive, 0.21f);
            y += 0.06f;
        }
        if (value.kind == Item::Shield || value.kind == Item::Reactor || value.kind == Item::Thruster) {
            // Priced per voxel: the base price of one voxel's worth, times the voxels the kit is made for.
            auto unit = value;
            unit.voxels = ReferenceVoxels;
            char perVoxel[32];
            std::snprintf(perVoxel, sizeof perVoxel, "%.1f", session.sellPriceOf(unit) / static_cast<float>(ReferenceVoxels));
            line("VOXELS", std::to_string(value.voxels) + " x " + perVoxel + " CR");
        }
        line("PRICE", credits(session.sellPriceOf(value)));
        line("FIT", fitsItem(session, ship, m_slot, value) ? "COMPATIBLE" : "INCOMPATIBLE",
            fitsItem(session, ship, m_slot, value) ? Positive : Warn);
        return;
    }
    if (m_slot >= 0 && m_slot < static_cast<int>(ship.weapons.size())) {
        const auto weapon = ship.weapons[static_cast<std::size_t>(m_slot)];
        text(weapon ? weaponName(weapon) + " " + mk(ship.weaponGearAt(m_slot).mk) : "EMPTY MOUNT",
            {0.055f, y}, 0.018f, weapon ? White : Warn, 0.22f);
        y += 0.045f;
        if (weapon) {
            const auto stats = catalogWeapon(weapon);
            line("ROLE", stats.role);
            line("RANGE", std::to_string(static_cast<int>(stats.profile.range)) + " U");
            line("SHIELD", std::to_string(static_cast<int>(stats.profile.shield)));
            line("HULL", std::to_string(static_cast<int>(stats.profile.normal)));
            line("ENERGY", std::to_string(static_cast<int>(stats.energyCost)));
        }
        line("MOD", ship.weaponGearAt(m_slot).mod ? modName(ship.weaponGearAt(m_slot).mod) : "NONE",
            ship.weaponGearAt(m_slot).mod ? Accent : Muted);
    } else if (m_slot == ConquestSession::ShieldSlot) {
        const auto shield = catalogShield(ship.shield);
        text(shield.name + " " + mk(ship.shieldGear.mk), {0.055f, y}, 0.018f, White, 0.22f);
        y += 0.045f;
        line("CAPACITY", std::to_string(static_cast<int>(std::lround(shield.capacity * 100))) + "%");
        line("REGEN", std::to_string(static_cast<int>(std::lround(shield.regeneration * 100))) + "%");
    } else if (m_slot == ConquestSession::ReactorSlot) {
        const auto energy = energyTier(ship.energy);
        text(std::string(energy.name) + " " + mk(ship.energyGear.mk), {0.055f, y}, 0.018f, White, 0.22f);
        y += 0.045f;
        line("CAPACITY", std::to_string(static_cast<int>(energy.capacity * 100)) + "%");
        line("REGEN", std::to_string(static_cast<int>(energy.regeneration * 100)) + "%");
    } else if (m_slot == ConquestSession::ThrusterSlot) {
        const auto& variant = thrusterTier(ship.thruster);
        text(std::string(variant.name) + " THRUSTERS " + mk(ship.thrusterGear.mk), {0.055f, y}, 0.018f, White, 0.22f);
        y += 0.045f;
        const float thrust = gear::thrusterPower(ship.thrusterGear.mk);
        line("SPEED", std::to_string(static_cast<int>(std::lround(thrust * variant.speed * 100))) + "%");
        line("ACCEL", std::to_string(static_cast<int>(std::lround(thrust * variant.acceleration * 100))) + "%");
        line("TURNING", std::to_string(static_cast<int>(std::lround(thrust * variant.turn * 100))) + "%");
        line("VOXELS", std::to_string(hullInfo(ship.hull).engineVoxels));
    } else {
        text(ship.launcher ? "ROCKET LAUNCHER " + mk(ship.launcher) : "NO LAUNCHER",
            {0.055f, y}, 0.018f, ship.launcher ? White : Warn, 0.22f);
        y += 0.045f;
        line("BAY", std::to_string(rocketsUsed(ship)) + "/" + std::to_string(rocketCapacity(ship)));
    }
}

void ConquestStation::drawMarket(ConquestSession& session) {
    const auto* market = session.market();
    if (!market) return;
    text("VENDOR INVENTORY", {0.04f, 0.20f}, 0.014f, Muted, 0.25f);
    text("FLEET CARGO", {0.39f, 0.20f}, 0.014f, Muted, 0.22f);
    text("YOUR HOLD", {0.68f, 0.20f}, 0.014f, Muted, 0.25f);
    constexpr float TradeRow = 0.047f;
    for (std::size_t i = 0; i < GoodCount; ++i) {
        const auto good = static_cast<Good>(i);
        const float y = ListTop + i * TradeRow;
        row({0.04f, y, 0.31f, TradeRow - 0.004f}, m_row == i,
            [i, this](ConquestSession&) { m_row = i; });
        text(goodInfo(good).name, {0.055f, y + 0.007f}, 0.015f,
            good == Good::Contraband ? Warn : White, 0.12f);
        text(std::to_string(market->available(good)) + "  @ " + credits(session.buyPrice(good)),
            {0.055f, y + 0.027f}, 0.011f, Muted, 0.14f);
        button({0.215f, y + 0.007f, 0.055f, TradeRow - 0.018f}, "x1", market->available(good) > 0,
            [good](ConquestSession& s) { s.buy(good, 1); });
        button({0.275f, y + 0.007f, 0.055f, TradeRow - 0.018f}, "x5", market->available(good) >= 5,
            [good](ConquestSession& s) { s.buy(good, 5); });

        row({0.68f, y, 0.28f, TradeRow - 0.004f}, m_row == i,
            [i, this](ConquestSession&) { m_row = i; });
        text(goodInfo(good).name, {0.695f, y + 0.007f}, 0.015f,
            session.cargo(good) ? White : Muted, 0.12f);
        text(std::to_string(session.cargo(good)) + "  @ " + credits(session.sellPrice(good)),
            {0.695f, y + 0.027f}, 0.011f, Muted, 0.14f);
        button({0.825f, y + 0.007f, 0.055f, TradeRow - 0.018f}, "x1", session.cargo(good) > 0,
            [good](ConquestSession& s) { s.sell(good, 1); });
        button({0.885f, y + 0.007f, 0.055f, TradeRow - 0.018f}, "ALL", session.cargo(good) > 0,
            [good](ConquestSession& s) { s.sell(good, s.cargo(good)); });
    }

    rectangle({0.37f, ListTop, 0.29f, 0.57f}, Panel, 0.72f);
    text("SHIPS " + std::to_string(session.ships().size()), {0.385f, ListTop + 0.015f}, 0.02f, White, 0.2f);
    text("TOTAL CARGO " + std::to_string(session.cargoUsed()) + "/" + std::to_string(session.cargoCapacity()),
        {0.385f, ListTop + 0.052f}, 0.014f, Accent, 0.24f);
    float y = ListTop + 0.095f;
    const auto& ships = session.ships();
    for (std::size_t i = 0; i < ships.size() && y < 0.78f; ++i) {
        const auto& info = hullInfo(ships[i].hull);
        rectangle({0.385f, y, 0.26f, 0.052f}, glm::vec3(0.055f, 0.105f, 0.15f), 0.72f);
        text((i == 0 ? "* " : "") + std::string(info.name), {0.398f, y + 0.008f}, 0.014f,
            i == 0 ? Accent : White, 0.15f);
        text("CARGO " + std::to_string(info.cargo), {0.398f, y + 0.029f}, 0.011f, Muted, 0.12f);
        text("MOUNTS " + std::to_string(info.hardpoints), {0.52f, y + 0.029f}, 0.011f, Muted, 0.11f);
        y += 0.06f;
    }
    if (session.captives().empty()) {
        text("NO CAPTIVES", {0.385f, 0.82f}, 0.012f, Muted, 0.2f);
    } else {
        text("CAPTIVES " + std::to_string(session.captiveCount()), {0.385f, 0.82f}, 0.012f, Warn, 0.2f);
        float captiveY = 0.765f;
        for (const auto& entry : session.captives()) {
            if (captiveY > 0.825f) break;
            const auto faction = entry.first;
            const auto price = session.ransomPrice(faction);
            button({0.385f, captiveY, 0.26f, 0.027f},
                std::to_string(entry.second) + "  " + ConquestSession::factionName(faction) +
                    (price ? "  " + credits(price) : ""),
                price > 0, [faction](ConquestSession& s) { s.ransomCaptives(faction, 1); });
            captiveY += 0.032f;
        }
    }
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
        std::string detail;
        if (job.kind == JobKind::Collect) detail = "  HELD " + std::to_string(session.cargo(job.good)) + "/" + std::to_string(job.amount);
        else if (job.kind != JobKind::Deliver && job.kind != JobKind::Escort) detail = "  " + std::to_string(job.progress) + "/" + std::to_string(job.amount);
        text(jobText(session, job) + detail, {0.06f, y + 0.016f}, 0.018f, Accent, 0.7f);
        text("+" + credits(job.reward), {0.80f, y + 0.016f}, 0.018f, Positive, 0.12f);
        y += RowHeight;
    }
}

void ConquestStation::drawShipyard(ConquestSession& session) {
    text("FOR SALE", {0.06f, 0.20f}, 0.014f, Muted, 0.3f);
    const std::size_t fleet = session.ships().size();
    m_fleetScroll = std::min(m_fleetScroll, fleet > VisibleRows ? fleet - VisibleRows : 0);
    text("YOUR FLEET " + std::to_string(fleet) + "   HOLD " + std::to_string(session.cargoCapacity()) +
        (fleet > VisibleRows ? "   PAGE UP / DOWN SCROLLS" : ""), {0.52f, 0.20f}, 0.014f, Muted, 0.4f);
    const auto forSale = session.shipsForSale();
    for (std::size_t i = 0; i < forSale.size(); ++i) {
        const auto hull = forSale[i];
        const float y = ListTop + i * RowHeight;
        const auto& info = hullInfo(hull);
        const auto price = session.hullBuyPrice(hull);
        const bool affordable = session.canAfford(price);
        row({0.04f, y, 0.46f, RowHeight - 0.006f}, m_row == i, [i, this](ConquestSession&) { m_row = i; });
        text(info.name, {0.055f, y + 0.008f}, 0.017f, White, 0.3f);
        text("GUNS " + std::to_string(info.hardpoints) + "  CARGO " + std::to_string(info.cargo),
            {0.055f, y + 0.032f}, 0.013f, Muted, 0.3f);
        button({0.32f, y + 0.010f, 0.16f, RowHeight - 0.02f}, credits(price), affordable,
            [hull](ConquestSession& s) { s.buyShip(hull); });
    }
    for (std::size_t n = 0; n < VisibleRows && m_fleetScroll + n < fleet; ++n) {
        const std::size_t i = m_fleetScroll + n;
        const float y = ListTop + n * RowHeight;
        const auto& ship = session.ships()[i];
        rectangle({0.52f, y, 0.44f, RowHeight - 0.006f}, Panel, 0.6f);
        text((i == 0 ? "FLAGSHIP  " : "") + shipName(ship), {0.535f, y + 0.006f}, 0.017f, i == 0 ? Accent : White, 0.3f);
        text("VALUE " + credits(shipValue(ship)) + "  MOUNTS " + std::to_string(ship.weapons.size()),
            {0.535f, y + 0.031f}, 0.013f, Muted, 0.3f);
        button({0.80f, y + 0.010f, 0.14f, RowHeight - 0.02f}, "SELL " + credits(shipValue(ship) / 2),
            session.ships().size() > 1, [i](ConquestSession& s) { s.sellShip(i); });
    }
}

void ConquestStation::drawHangar(ConquestSession& session) {
    const auto& ships = session.ships();
    if (ships.empty()) return;
    m_ship = std::min(m_ship, ships.size() - 1);
    if (m_slot >= 0 && m_slot >= static_cast<int>(ships[m_ship].weapons.size())) m_slot = 0;
    const std::size_t fleet = ships.size();
    button({0.31f, 0.19f, 0.04f, 0.04f}, "<", fleet > 1,
        [this, fleet](ConquestSession&) { m_ship = (m_ship + fleet - 1) % fleet; m_slot = 0; });
    button({0.59f, 0.19f, 0.04f, 0.04f}, ">", fleet > 1,
        [this, fleet](ConquestSession&) { m_ship = (m_ship + 1) % fleet; m_slot = 0; });
    const auto ship = ships[m_ship];
    text((m_ship == 0 ? "FLAGSHIP  " : "") + shipName(ship), {0.365f, 0.20f}, 0.018f, Accent, 0.21f);
    text("POWER " +
        std::to_string(static_cast<int>(powerRatio(ship) * 100)) + "%",
        {0.365f, 0.225f}, 0.012f, powerRatio(ship) < 1 ? Warn : Muted, 0.21f);

    rectangle({0.31f, 0.25f, 0.37f, 0.53f}, Panel, 0.62f);
    drawShip(ship, {0.325f, 0.27f, 0.34f, 0.43f});
    button({0.325f, 0.705f, 0.08f, 0.045f}, "SHIELD", true,
        [this](ConquestSession&) { m_slot = ConquestSession::ShieldSlot; });
    button({0.41f, 0.705f, 0.08f, 0.045f}, "ENERGY", true,
        [this](ConquestSession&) { m_slot = ConquestSession::ReactorSlot; });
    button({0.495f, 0.705f, 0.08f, 0.045f}, "THRUST", true,
        [this](ConquestSession&) { m_slot = ConquestSession::ThrusterSlot; });
    button({0.58f, 0.705f, 0.08f, 0.045f}, "ROCKETS", true,
        [this](ConquestSession&) { m_slot = ConquestSession::LauncherSlot; });
    const auto& hull = hullInfo(ship.hull);
    text("TIER CAPS  GUNS " + mk(hull.weapon.high) + "  SHIELD " + mk(hull.shieldTier.high) + "  REACTOR " + mk(hull.reactor.high) +
        "  THRUSTER " + mk(hull.thruster.high), {0.325f, 0.80f}, 0.011f, Muted, 0.32f);
    if (m_slot == ConquestSession::ShieldSlot ||
        (m_slot >= 0 && m_slot < static_cast<int>(ship.weapons.size())) || m_slot == ConquestSession::LauncherSlot) {
        button({0.325f, 0.75f, 0.15f, 0.038f}, "REMOVE FIT", true,
            [this](ConquestSession& s) { s.unfitGear(m_ship, m_slot, 0); });
    }

    const char* names[]{"GUNS", "SHIELDS", "POWER", "MODS"};
    const Filter filters[]{Filter::Guns, Filter::Shields, Filter::Energy, Filter::Mods};
    for (std::size_t i = 0; i < 4; ++i) {
        const auto filter = filters[i];
        button({0.70f + i * 0.064f, 0.19f, 0.06f, 0.04f}, names[i], true,
            [this, filter](ConquestSession&) { m_filter = filter; m_itemScroll = 0; });
    }
    const auto& inventory = session.inventory();
    std::vector<std::size_t> shown;
    for (std::size_t i = 0; i < inventory.size(); ++i)
        if (filterIncludes(m_filter, inventory[i])) shown.push_back(i);
    m_itemScroll = std::min(m_itemScroll, shown.size() > VisibleRows ? shown.size() - VisibleRows : 0);
    m_hoverItem.reset();
    for (std::size_t n = 0; n < VisibleRows && m_itemScroll + n < shown.size(); ++n) {
        const std::size_t i = shown[m_itemScroll + n];
        const float y = ListTop + n * RowHeight;
        const glm::vec4 bounds{0.70f, y, 0.26f, RowHeight - 0.006f};
        if (m_pointer.x >= bounds.x && m_pointer.x <= bounds.x + bounds.z &&
            m_pointer.y >= bounds.y && m_pointer.y <= bounds.y + bounds.w) m_hoverItem = i;
        rectangle(bounds, m_hoverItem == i ? glm::vec3(0.12f, 0.30f, 0.40f) : Panel, 0.72f);
        text(itemName(inventory[i]), {0.715f, y + 0.008f}, 0.015f, White, 0.17f);
        text(mk(inventory[i].mk), {0.715f, y + 0.031f}, 0.011f, Muted, 0.06f);
        m_hits.push_back({bounds, [i, this](ConquestSession&) { m_hoverItem = i; }, {}});
        const bool fits = fitsItem(session, ship, m_slot, inventory[i]);
        button({0.86f, y + 0.008f, 0.085f, RowHeight - 0.018f}, "FIT", fits,
            [this, i](ConquestSession& s) { s.fitGear(m_ship, m_slot, i); });
    }
    if (shown.empty()) text("NO STORED GEAR IN THIS FILTER", {0.715f, ListTop + 0.01f}, 0.014f, Muted, 0.23f);
    drawItemStats(session, ship, m_hoverItem);
}
void ConquestStation::drawArmoury(ConquestSession& session) {
    const char* filterNames[]{"GUNS", "ROCKETS", "SHIELDS", "POWER", "MODS"};
    for (std::size_t i = 0; i < 5; ++i) {
        const auto filter = static_cast<Filter>(i);
        button({0.04f + i * 0.105f, 0.188f, 0.097f, 0.033f}, filterNames[i], true,
            [this, filter](ConquestSession&) { m_filter = filter; m_row = 0; m_itemScroll = 0; });
    }
    const auto& ships = session.ships();
    if (ships.empty()) return;
    m_ship = std::min(m_ship, ships.size() - 1);
    text("VENDOR", {0.04f, 0.23f}, 0.014f, Muted, 0.16f);
    text("FLEET FIT CAPACITY", {0.39f, 0.23f}, 0.014f, Muted, 0.23f);
    text("YOUR INVENTORY", {0.68f, 0.23f}, 0.014f, Muted, 0.25f);

    if (m_filter == Filter::Rockets) {
        const auto stock = session.rocketStock();
        for (std::size_t i = 0; i < stock.size() && i < VisibleRows; ++i) {
            const auto type = stock[i];
            const auto& rocket = rockets::type(type);
            const float y = ListTop + 0.03f + i * RowHeight;
            row({0.04f, y, 0.31f, RowHeight - 0.006f}, m_row == i,
                [i, this](ConquestSession&) { m_row = i; });
            text(std::string(rocket.name) + " " + mk(rocket.tier), {0.055f, y + 0.008f}, 0.015f, White, 0.18f);
            text("DMG " + std::to_string(static_cast<int>(rocket.damage)) + "  RNG " + std::to_string(static_cast<int>(rocket.range)),
                {0.055f, y + 0.031f}, 0.011f, Muted, 0.2f);
            button({0.25f, y + 0.008f, 0.09f, RowHeight - 0.018f}, "BUY", true,
                [=](ConquestSession& s) { s.buyRocket(m_ship, type, 1); });
        }
        const auto& ship = ships[m_ship];
        const auto& bay = ship.rocketStock;
        for (std::size_t i = 0; i < bay.size() && i < VisibleRows; ++i) {
            const auto& stack = bay[i];
            const auto& rocket = rockets::type(stack.type);
            const float y = ListTop + 0.03f + i * RowHeight;
            rectangle({0.68f, y, 0.28f, RowHeight - 0.006f}, Panel, 0.62f);
            text(std::to_string(i + 1) + "  " + rocket.name + " x" + std::to_string(stack.count),
                {0.695f, y + 0.008f}, 0.015f, White, 0.19f);
            text(mk(rocket.tier), {0.695f, y + 0.031f}, 0.011f, Muted, 0.08f);
            button({0.84f, y + 0.008f, 0.10f, RowHeight - 0.018f}, "SELL", stack.count > 0,
                [this, i](ConquestSession& s) { s.sellRocket(m_ship, i, 1); });
        }
    } else {
        const auto stock = session.armouryStock();
        const auto& inventory = session.inventory();
        std::vector<std::size_t> vendor, owned;
        for (std::size_t i = 0; i < stock.size(); ++i)
            if (filterIncludes(m_filter, stock[i])) vendor.push_back(i);
        for (std::size_t i = 0; i < inventory.size(); ++i)
            if (filterIncludes(m_filter, inventory[i])) owned.push_back(i);
        const std::size_t selected = std::min(m_row, vendor.empty() ? 0 : vendor.size() - 1);
        for (std::size_t n = 0; n < vendor.size() && n < VisibleRows; ++n) {
            const auto i = vendor[n];
            const float y = ListTop + 0.03f + n * RowHeight;
            row({0.04f, y, 0.31f, RowHeight - 0.006f}, selected == n,
                [n, this](ConquestSession&) { m_row = n; });
            text(itemName(stock[i]), {0.055f, y + 0.008f}, 0.015f, White, 0.2f);
            // Shields, reactors and thrusters are sized to the ship they are bought for.
            const auto offered = ConquestSession::sizedFor(stock[i], session.ships()[m_ship].hull);
            std::string priceText = credits(session.buyPriceOf(offered));
            if (offered.voxels != stock[i].voxels) priceText += "  (" + std::to_string(offered.voxels) + " VOXELS)";
            text(priceText, {0.055f, y + 0.031f}, 0.011f, Accent, 0.1f);
            button({0.25f, y + 0.008f, 0.09f, RowHeight - 0.018f}, "BUY",
                session.canAfford(session.buyPriceOf(offered)),
                [i, ship = m_ship](ConquestSession& s) { s.buyGear(i, ship); });
        }
        for (std::size_t n = 0; n < owned.size() && n < VisibleRows; ++n) {
            const auto i = owned[n];
            const float y = ListTop + 0.03f + n * RowHeight;
            rectangle({0.68f, y, 0.28f, RowHeight - 0.006f}, Panel, 0.62f);
            text(itemName(inventory[i]), {0.695f, y + 0.008f}, 0.015f, White, 0.18f);
            text(credits(session.sellPriceOf(inventory[i])), {0.695f, y + 0.031f}, 0.011f, Positive, 0.1f);
            button({0.84f, y + 0.008f, 0.10f, RowHeight - 0.018f}, "SELL", true,
                [i](ConquestSession& s) { s.sellGear(i); });
        }
    }

    rectangle({0.37f, ListTop + 0.03f, 0.29f, 0.57f}, Panel, 0.72f);
    const std::size_t fleetSize = ships.size();
    button({0.385f, 0.25f, 0.035f, 0.034f}, "<", ships.size() > 1,
        [this, fleetSize](ConquestSession&) { m_ship = (m_ship + fleetSize - 1) % fleetSize; });
    button({0.43f, 0.25f, 0.035f, 0.034f}, ">", ships.size() > 1,
        [this, fleetSize](ConquestSession&) { m_ship = (m_ship + 1) % fleetSize; });
    text(shipName(ships[m_ship]), {0.48f, 0.257f}, 0.016f, Accent, 0.16f);
    float y = 0.31f;
    for (std::size_t i = 0; i < ships.size() && y < 0.78f; ++i) {
        const auto& ship = ships[i];
        const auto& info = hullInfo(ship.hull);
        rectangle({0.385f, y, 0.26f, 0.055f}, m_ship == i ? glm::vec3(0.12f, 0.30f, 0.40f) :
            glm::vec3(0.055f, 0.105f, 0.15f), 0.75f);
        text((i == 0 ? "* " : "") + std::string(info.name), {0.398f, y + 0.008f}, 0.014f, White, 0.15f);
        text("MOUNTS " + std::to_string(ship.weapons.size()) + "  GUNS TO " + mk(info.weapon.high) +
            "  VARIANT " + std::to_string(info.variant), {0.398f, y + 0.029f}, 0.011f, Muted, 0.22f);
        m_hits.push_back({{0.385f, y, 0.26f, 0.055f}, [i, this](ConquestSession&) { m_ship = i; }, {}});
        y += 0.062f;
    }
}
// Hulls and guns cost more at a strained base, and a starved workshop cannot make the best of them.
void ConquestStation::drawStrainBanner(ConquestSession& session) {
    const auto* market = session.market();
    const auto causes = session.world().strainCauses(session.dockedAt());
    if (!market || causes.empty()) return;
    std::string line = market->premium > 0.05f ? "PRICES +" + std::to_string(static_cast<int>(market->premium * 100)) + "%   " : std::string();
    for (const auto& cause : causes) line += cause + "   ";
    rectangle({0.04f, 0.845f, 0.92f, 0.03f}, Panel, 0.85f);
    rectangle({0.04f, 0.845f, 0.004f, 0.03f}, Bad);
    text(line, {0.055f, 0.851f}, 0.014f, Bad, 0.9f);
}

void ConquestStation::drawNews(ConquestSession& session) {
    const auto& world = session.world();
    const auto here = session.dockedAt();
    const auto& node = *world.node(here);
    text("STATE OF " + node.name + ": " + (node.blockaded ? "BLOCKADED" : node.pressure >= 0.3f ? "STRAINED" : "CALM") +
        "   PRESSURE " + std::to_string(static_cast<int>(node.pressure * 100)) + "%   SUPPLY ROUTES " +
        std::to_string(static_cast<int>(node.routeHealth * 100)) + "%",
        {0.06f, 0.20f}, 0.016f, node.pressure >= 0.3f ? Bad : Positive, 0.88f);
    float y = ListTop;
    for (const auto& cause : world.strainCauses(here)) {
        text(cause, {0.06f, y}, 0.015f, Warn, 0.88f);
        y += 0.03f;
    }
    y += 0.01f;
    text("NEWS   THE BASE'S OWN FIRST, THEN THE SYSTEM", {0.06f, y}, 0.014f, Muted, 0.6f);
    y += 0.032f;
    struct Line { float time; std::string text; bool local; };
    std::vector<Line> lines;
    for (const auto& item : world.economyNews()) lines.push_back({item.time, item.text, item.node == here});
    for (const auto& item : world.news()) lines.push_back({item.time, item.text, false});
    std::stable_sort(lines.begin(), lines.end(), [](const Line& a, const Line& b) {
        return a.local != b.local ? a.local : a.time > b.time;
    });
    unsigned shown = 0;
    for (const auto& line : lines) {
        if (y > 0.82f || shown++ >= 14) break;
        const int minutes = std::max(0, static_cast<int>((world.time() - line.time) / 60.0f));
        text(std::to_string(minutes) + "M AGO", {0.06f, y}, 0.013f, Muted, 0.08f);
        text(line.text, {0.14f, y}, 0.015f, line.local ? Warn : White, 0.8f);
        y += 0.03f;
    }
    if (lines.empty()) text("NOTHING TO REPORT.", {0.06f, y}, 0.015f, Muted, 0.5f);
}

// Every trading base as a spot on the map of the system: the redder and bigger, the more it is under pressure.
void ConquestStation::drawHeatMap(ConquestSession& session) {
    const auto& world = session.world();
    const glm::vec4 area{0.06f, 0.24f, 0.88f, 0.58f};
    rectangle(area, {0.01f, 0.03f, 0.05f}, 0.8f);
    text("PRESSURE MAP   RED = BLOCKADE OR SHORTAGE, GREEN = CALM   YOU ARE THE CYAN MARKER", {0.06f, 0.20f}, 0.014f, Muted, 0.88f);
    const auto place = [&](glm::vec2 position) {
        return glm::vec2(area.x + (position.x + MapHalfWidth) / (2 * MapHalfWidth) * area.z,
            area.y + (position.y + MapHalfHeight) / (2 * MapHalfHeight) * area.w);
    };
    const auto here = session.dockedAt();
    for (const auto& entry : world.nodes()) {
        const auto& node = entry.second;
        if (!node.trades) continue;
        const auto p = place(node.position);
        const float size = 0.012f + 0.03f * node.pressure;
        const glm::vec3 color = node.pressure < 0.3f ? Positive : node.pressure < 0.6f ? Warn : Bad;
        rectangle({p.x - size, p.y - size * 1.5f, size * 2, size * 3}, color, 0.9f);
        if (entry.first == here) rectangle({p.x - size - 0.006f, p.y - size * 1.5f - 0.009f, size * 2 + 0.012f, 0.006f}, Accent);
        if (node.pressure >= 0.3f || entry.first == here) {
            const std::string what = node.blockaded ? "BLOCKADE" : node.routeHealth < 0.7f ? "CONVOYS LOST" :
                node.pressure >= 0.3f ? std::string("SHORT ") + goodInfo(node.worst).name : "";
            text(node.name + (what.empty() ? "" : ": " + what), {p.x + size + 0.008f, p.y - 0.012f}, 0.012f, White, 0.2f);
            
        }
    }
}

void ConquestStation::drawBar(ConquestSession& session) {
    button({0.72f, 0.848f, 0.22f, 0.028f}, std::string("N  VIEW: ") + (m_barView == 0 ? "CREW" : m_barView == 1 ? "NEWS" : m_barView == 2 ? "PRESSURE MAP" : "FACTION"), true,
        [this](ConquestSession&) { m_barView = (m_barView + 1) % 4; });
    if (m_barView == 3) {
        const auto member = session.membership();
        const auto recruiter = session.barFaction();
        text(member ? std::string("MEMBER OF THE ") + factionName(member) : std::string("YOU SERVE NO FACTION"), {0.06f, 0.20f}, 0.018f, White, 0.3f);
        text("MEMBERS ARE WELCOME AT THEIR FACTION'S BASES AND REFUSED BY ITS ENEMIES. LEAVING IS FREE.", {0.06f, 0.236f}, 0.012f, Muted, 0.45f);
        if (recruiter) {
            const bool open = session.canJoinFaction();
            text(std::string("RECRUITER OF THE ") + factionName(recruiter) + (open ? "" : "   NEEDS STANDING +20 AND NO OTHER MEMBERSHIP"),
                {0.06f, 0.28f}, 0.014f, open ? Positive : Warn, 0.45f);
            button({0.06f, 0.32f, 0.30f, 0.04f}, std::string("JOIN THE ") + factionName(recruiter), open, [](ConquestSession& s) { s.joinFaction(); });
        } else {
            text("NO RECRUITER HERE. HUBS, YARDS, MILITARY BASES AND PLANETS TAKE MEMBERS.", {0.06f, 0.28f}, 0.014f, Muted, 0.45f);
        }
        button({0.06f, 0.40f, 0.30f, 0.04f}, "LEAVE FACTION", member != 0, [](ConquestSession& s) { s.leaveFaction(); });
        return;
    }
    if (m_barView == 1) { drawNews(session); return; }
    if (m_barView == 2) { drawHeatMap(session); return; }
    const auto& offers = session.barOffers();
    const auto& ships = session.ships();
    m_ship = std::min(m_ship, ships.size() - 1);
    text("LOOKING FOR WORK   EACH HIRE ASKS A SIGNING FEE NOW AND A WAGE EVERY YEAR", {0.06f, 0.20f}, 0.014f, Muted, 0.45f);
    for (std::size_t i = 0; i < offers.size() && i < VisibleRows; ++i) {
        const auto& offer = offers[i];
        const auto role = static_cast<CrewRole>(offer.member.role);
        const float y = ListTop + i * RowHeight;
        const auto fee = session.hireFee(offer);
        row({0.04f, y, 0.46f, RowHeight - 0.006f}, m_row == i, [i, this](ConquestSession&) { m_row = i; });
        text(crewName(offer.member.seed), {0.055f, y + 0.008f}, 0.016f, White, 0.2f);
        text(std::string(roleName(role)) + (offer.rescued ? "  RESCUED" : "") + "   FEE " + credits(fee) + "  +  WAGE " +
            credits(yearlyWage(offer.member, "Fighter")) + "/YEAR", {0.055f, y + 0.026f}, 0.012f, offer.rescued ? Positive : White, 0.26f);
        text(termsName(termsOf(offer.member.seed)), {0.055f, y + 0.042f}, 0.010f, termsOf(offer.member.seed) == Terms::Standard ? Muted : Warn, 0.26f);
        button({0.32f, y + 0.010f, 0.16f, RowHeight - 0.02f}, fee ? "HIRE " + credits(fee) : "HIRE FREE",
            session.canAfford(fee), [i](ConquestSession& s) { s.hire(i); });
    }

    // Right side: the fleet with its crew, the selected ship's people, then the reserve.
    text("FLEET CREW   CAPTAINS FLY THE FLEET, THE FLAGSHIP NEEDS NONE", {0.52f, 0.20f}, 0.014f, Muted, 0.44f);
    constexpr std::size_t ShipRows = 5;
    m_fleetScroll = follow(m_fleetScroll, m_ship, ships.size());
    const std::size_t first = std::min(m_fleetScroll, ships.size() > ShipRows ? ships.size() - ShipRows : 0);
    for (std::size_t n = 0; n < ShipRows && first + n < ships.size(); ++n) {
        const std::size_t i = first + n;
        const auto& ship = ships[i];
        const auto needs = crewRequired(hullInfo(ship.hull).archetype);
        const auto have = crewCount(ship);
        unsigned need = 0, got = 0;
        for (std::size_t r = 0; r < CrewRoleCount; ++r) { need += needs[r]; got += std::min(needs[r], have[r]); }
        const float y = ListTop + n * 0.05f;
        row({0.52f, y, 0.44f, 0.044f}, m_ship == i, [i, this](ConquestSession&) { m_ship = i; });
        const bool grounded = i != 0 && !hasCaptain(ship);
        text((i == 0 ? "FLAGSHIP  " : "") + shipName(ship), {0.535f, y + 0.012f}, 0.015f, grounded ? Warn : White, 0.25f);
        text(grounded ? "NO CAPTAIN - IN HANGAR" : i == 0 && !have[0] ? "PLAYER PILOT" : "CREW " + std::to_string(got) + "/" + std::to_string(need),
            {0.76f, y + 0.012f}, 0.014f, grounded ? Warn : got < need ? Muted : Positive, 0.19f);
    }
    float y = ListTop + ShipRows * 0.05f + 0.01f;
    text("CREW OF " + shipName(ships[m_ship]) + "   WAITING " + std::to_string(session.crewReserve().size()),
        {0.52f, y}, 0.014f, Muted, 0.44f);
    y += 0.03f;
    std::size_t shown = 0;
    const auto person = [&](const CrewMember& member, std::size_t owner, std::size_t index, const std::string& wage) {
        if (shown++ >= 7) return;
        rectangle({0.52f, y, 0.44f, 0.036f}, Panel, 0.6f);
        text(crewName(member.seed) + "  " + roleName(static_cast<CrewRole>(member.role)) + "  " + wage,
            {0.535f, y + 0.010f}, 0.013f, White, 0.3f);
        button({0.84f, y + 0.004f, 0.11f, 0.028f}, "DISMISS", true,
            [owner, index](ConquestSession& s) { s.dismiss(owner, index); });
        y += 0.04f;
    };
    const auto& crew = ships[m_ship].crew;
    for (std::size_t c = 0; c < crew.size(); ++c)
        person(crew[c], m_ship, c, credits(yearlyWage(crew[c], hullInfo(ships[m_ship].hull).archetype)) + "/YR");
    for (std::size_t c = 0; c < session.crewReserve().size(); ++c)
        person(session.crewReserve()[c], ships.size(), c, "WAITING");
    if (!shown) text("NO CREW ASSIGNED", {0.535f, y + 0.01f}, 0.014f, Muted, 0.4f);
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
    background(session.tab() == Tab::Bar ? 1 : std::min(tab, m_backgrounds.size() - 1));
    // Tinted panels keep the text readable on the busy art.
    rectangle({0, 0, 1, 1}, {0.01f, 0.025f, 0.05f}, 0.55f);
    rectangle({0, 0, 1, 0.19f}, {0.01f, 0.025f, 0.05f}, 0.8f);
    rectangle({0.02f, 0.19f, 0.96f, 0.69f}, {0.01f, 0.025f, 0.05f}, 0.72f);
    rectangle({0, 0.89f, 1, 0.11f}, {0.01f, 0.025f, 0.05f}, 0.8f);

    text(session.world().node(session.dockedAt())->name, {0.04f, 0.03f}, 0.042f, Accent, 0.5f);
    text(baseTypeName(session.world().node(session.dockedAt())->base), {0.04f, 0.082f}, 0.016f, Muted, 0.4f);
    text("CREDITS " + credits(session.credits()), {0.56f, 0.03f}, 0.022f, White, 0.4f);
    text("HOLD " + std::to_string(session.cargoUsed()) + "/" + std::to_string(session.cargoCapacity()) +
        "   SHIPS " + std::to_string(session.ships().size()), {0.56f, 0.065f}, 0.016f, Muted, 0.4f);
    text("YEAR " + std::to_string(session.year() + 1) + " " + std::to_string(static_cast<int>(session.yearProgress() * 100)) +
        "%   WAGES " + credits(session.wageBillPerYear()) + "/YEAR" +
        (session.wageDebt() ? "   OWED " + credits(session.wageDebt()) : ""),
        {0.56f, 0.088f}, 0.014f, session.wageDebt() ? Warn : Muted, 0.4f);
    for (std::size_t i = 0; i < TabNames.size(); ++i) {
        const auto target = static_cast<Tab>(i);
        const bool active = i == tab;
        const glm::vec4 bounds(0.04f + i * 0.125f, 0.115f, 0.118f, 0.05f);
        rectangle(bounds, active ? Accent : glm::vec3(0.10f, 0.22f, 0.30f), active ? 0.95f : 0.85f);
        text(std::to_string(i + 1) + " " + TabNames[i], {bounds.x + 0.008f, bounds.y + 0.016f}, 0.018f,
            active ? Panel : White, 0.115f);
        m_hits.push_back({bounds, [target, this](ConquestSession& s) { s.setTab(target); m_row = 0; m_fleetScroll = 0; }, {}});
    }
    button({0.82f, 0.115f, 0.14f, 0.05f}, "U UNDOCK", true, [](ConquestSession& s) { s.undock(); });

    switch (session.tab()) {
    case Tab::Market: drawMarket(session); break;
    case Tab::Jobs: drawJobs(session); break;
    case Tab::Shipyard: drawShipyard(session); drawStrainBanner(session); break;
    case Tab::Hangar: drawHangar(session); break;
    case Tab::Armoury: drawArmoury(session); drawStrainBanner(session); break;
    case Tab::Bar: drawBar(session); break;
    }

    text(session.message(), {0.04f, 0.905f}, 0.018f, White, 0.92f);
    text("1-6 TABS   UP/DOWN SELECT   ENTER BUY / ACCEPT / HIRE   S SELL   U UNDOCK   PAGE UP/DOWN SCROLL LISTS",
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
    case GLFW_KEY_PAGE_UP:
    case GLFW_KEY_PAGE_DOWN: {
        auto& scroll = session.tab() == Tab::Armoury ? m_itemScroll : m_fleetScroll;
        const auto step = static_cast<std::size_t>(VisibleRows);
        if (key == GLFW_KEY_PAGE_UP) scroll = scroll > step ? scroll - step : 0;
        else scroll += step;
        return true;
    }
    case GLFW_KEY_UP: if (selected > 0) --selected; return true;
    case GLFW_KEY_DOWN: if (selected + 1 < count) ++selected; return true;
    case GLFW_KEY_N:
        if (session.tab() != Tab::Bar) return false;
        m_barView = (m_barView + 1) % 3;
        return true;
    case GLFW_KEY_U: session.undock(); return true;
    case GLFW_KEY_T:
        if (session.tab() != Tab::Armoury) return false;
        m_filter = Filter::Rockets;
        m_row = 0;
        return true;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_SPACE:
        if (session.tab() == Tab::Market) session.buy(static_cast<Good>(m_row), 1);
        else if (session.tab() == Tab::Shipyard) {
            const auto forSale = session.shipsForSale();
            if (m_row < forSale.size()) session.buyShip(forSale[m_row]);
        }
        else if (session.tab() == Tab::Armoury && m_filter == Filter::Rockets) {
            const auto stock = session.rocketStock();
            if (m_row < stock.size()) session.buyRocket(m_ship, stock[m_row], 1);
        }
        else if (session.tab() == Tab::Armoury) {
            const auto stock = session.armouryStock();
            std::vector<std::size_t> filtered;
            for (std::size_t i = 0; i < stock.size(); ++i)
                if (filterIncludes(m_filter, stock[i])) filtered.push_back(i);
            if (m_row < filtered.size()) session.buyGear(filtered[m_row], m_ship);
        }
        else if (session.tab() == Tab::Bar) session.hire(m_row);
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
