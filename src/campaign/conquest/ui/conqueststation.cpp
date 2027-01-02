#include "conqueststation.h"
#include "world/handler/splash.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>

#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <glow/Texture.h>

#include "campaign/conquest/conquestsession.h"
#include "equipment/rocketcatalog.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"
#include "resource/worldobjectbuilder.h"
#include "ui/tuningmodel.h"
#include "voxeleffect/combateffects.h"

namespace conquest {

namespace {
    const glm::vec3 Accent(0.30f, 0.83f, 0.90f), Muted(0.48f, 0.63f, 0.71f), White(0.92f);
    const glm::vec3 Panel(0.035f, 0.065f, 0.10f), Positive(0.45f, 0.92f, 0.55f), Warn(0.98f, 0.66f, 0.25f),
        Bad(0.95f, 0.38f, 0.33f);
    constexpr float RowHeight = 0.058f, ListTop = 0.235f;

    using Tab = ConquestSession::Tab;
    constexpr std::array<const char*, 6> TabNames{"TRADE", "JOBS", "SHIPYARD", "ARMOURY", "ARMOURY", "BAR"};
    constexpr std::size_t VisibleRows = 11;

    // A virtual base only has what is needed to try gear; its bar tab is the tuning.
    std::vector<Tab> visibleTabs(const ConquestSession& session) {
        if (session.virtualBase()) return {Tab::Market, Tab::Hangar, Tab::Bar};
        return {Tab::Market, Tab::Jobs, Tab::Shipyard, Tab::Hangar, Tab::Bar};
    }
    const char* tabName(const ConquestSession& session, Tab tab) {
        return session.virtualBase() && tab == Tab::Bar ? "TUNING" : TabNames[static_cast<std::size_t>(tab)];
    }

    std::string plural(unsigned count, const char* word) { return std::string(word) + (count == 1 ? "" : "S"); }

    std::string credits(std::uint32_t value) { return std::to_string(value) + " CR"; }

    // Command as the player counts it: whole points, with one decimal where a small ship needs it.
    std::string command(float value) {
        const int tenths = static_cast<int>(std::lround(value * 10));
        return std::to_string(tenths / 10) + (tenths % 10 ? "." + std::to_string(tenths % 10) : "");
    }

    // Renown and what the next step of command takes.
    std::string renownText(const ConquestSession& session) {
        const auto next = session.commandRank() + 1;
        return "  RENOWN " + std::to_string(static_cast<int>(session.renown())) +
            (next < CommandRanks.size() ? "/" + std::to_string(static_cast<int>(CommandRanks[next].renown)) : "");
    }

    std::string jobText(const ConquestSession& session, const Job& job) {
        // Jobs of older campaigns may lead to a secret base, which the client does not know before it is found.
        const auto* target = session.world().node(job.destination);
        const std::string place = target ? target->name : "AN UNKNOWN BASE";
        switch (job.kind) {
        case JobKind::Deliver:
            return "DELIVER " + std::to_string(job.amount) + " " + goodInfo(job.good).name + " TO " +
                place;
        case JobKind::Collect:
            return "COLLECT " + std::to_string(job.amount) + " " + goodInfo(job.good).name + " FOR " +
                place + " (BUY ELSEWHERE OR LOOT)";
        case JobKind::Raid:
            return "RAID " + std::to_string(job.amount) + " " + ConquestSession::factionName(job.faction) + plural(job.amount, " CONVOY") + " (ROB OR DESTROY)";
        case JobKind::SearchDestroy:
            return "SEARCH AND DESTROY " + std::to_string(job.amount) + " " + ConquestSession::factionName(job.faction) + plural(job.amount, " FLEET");
        case JobKind::Blockade:
            return "BREAK THE BLOCKADE OF " + place + ": DESTROY " + std::to_string(job.amount) + " " +
                ConquestSession::factionName(job.faction) + plural(job.amount, " SHIP");
        case JobKind::Escort:
            return "ESCORT A CONVOY TO " + place + " (RISKY)";
        default:
            return "DESTROY " + std::to_string(job.amount) + " " + ConquestSession::factionName(job.faction) + plural(job.amount, " SHIP");
        }
    }

    std::string weaponName(std::uint8_t id) { return id ? catalogWeapon(id).name : "EMPTY"; }

    std::string mk(unsigned value) {
        static const char* numerals[]{"I", "II", "III", "IV", "V", "VI"};
        return std::string("MK ") + numerals[gear::clampMk(value) - 1];
    }
    std::string roman(unsigned value) {
        static const char* numerals[]{"I", "II", "III", "IV", "V", "VI"};
        return numerals[gear::clampMk(value) - 1];
    }
    // The tier an icon is badged with: the Mk of gear, the tier of a rocket, 0 for none.
    unsigned tierOf(const ConquestSession::Item& item) {
        switch (item.kind) {
        case ConquestSession::Item::Rocket: return rockets::type(item.id).tier;
        case ConquestSession::Item::Mod: return 0;
        default: return item.mk;
        }
    }
    glm::vec3 tierColor(unsigned tier) {
        static const glm::vec3 colors[]{{0.8f, 0.8f, 0.8f}, {0.25f, 0.85f, 1.0f}, {1.0f, 0.8f, 0.2f}, {1.0f, 0.35f, 0.85f}};
        return colors[std::clamp(tier, 1u, 4u) - 1];
    }
    std::string modName(std::uint8_t mod) { return gear::modInfo(static_cast<gear::Mod>(mod)).name; }

    using Item = ConquestSession::Item;
    std::string itemName(const Item& item) {
        switch (item.kind) {
        case Item::Weapon: return weaponName(item.id) + " " + mk(item.mk) + (item.modSlot ? " + MOD SLOT" : "");
        case Item::Shield: return std::string(catalogShield(item.id).name) + " " + mk(item.mk);
        case Item::Reactor: return std::string(energyTier(item.id).name) + " REACTOR " + mk(item.mk);
        case Item::Thruster: return std::string(thrusterTier(item.id).name) + " THRUSTERS " + mk(item.mk);
        case Item::Launcher: return "ROCKET LAUNCHER " + mk(item.mk) + (item.modSlot ? " + MOD SLOT" : "");
        case Item::Rocket: return rockets::type(item.id).name;
        default: return "MOD: " + modName(item.id);
        }
    }

    // Keeps the selected row inside a window of VisibleRows rows.
    std::size_t follow(std::size_t offset, std::size_t selected, std::size_t count) {
        if (selected < offset) offset = selected;
        if (selected >= offset + VisibleRows) offset = selected + 1 - VisibleRows;
        return std::min(offset, count > VisibleRows ? count - VisibleRows : 0);
    }

    // Cell of an item's icon in data/ui/icons/equipment.dds (6 columns of 32 px cells), or -1 for none.
    constexpr int IconColumns = 6, IconRows = 5;
    int iconOf(const Item& item) {
        static const int weapons[]{-1, 0, 1, 4, 5, 7, 3, 6, 2};   // by catalog id
        switch (item.kind) {
        case Item::Weapon: return item.id < sizeof weapons / sizeof *weapons ? weapons[item.id] : -1;
        case Item::Rocket: return item.id < 6 ? 8 + item.id : -1;
        case Item::Reactor: return item.id < 3 ? 14 + item.id : -1;
        case Item::Shield: return item.id < 4 ? 17 + item.id : -1;
        case Item::Thruster: return item.id < 3 ? 21 + item.id : -1;
        case Item::Launcher: return 24;
        default: return -1;
        }
    }

    std::string shipName(const OwnedShip& ship) { return hullInfo(ship.hull).name; }
}

ConquestStation::ConquestStation() = default;
ConquestStation::~ConquestStation() = default;

void ConquestStation::beforeContextDestroy() {
    m_icons = nullptr;
    for (auto& texture : m_backgrounds) texture = nullptr;
}

void ConquestStation::rectangle(glm::vec4 bounds, glm::vec3 color, float opacity) {
    m_painter.rectangle(bounds, color, opacity);
}

// Draws an item's icon with its top-left corner at `at`, `height` tall (normalized screen units).
void ConquestStation::icon(const Item& item, glm::vec2 at, float height) {
    const int cell = iconOf(item);
    if (cell < 0) return;
    if (!m_icons) m_icons = UiPainter::loadIcons("data/ui/icons/equipment.dds");
    const float aspect = m_painter.aspect();
    m_painter.tile(*m_icons, {at, height / aspect, height}, {cell % IconColumns, cell / IconColumns}, {IconColumns, IconRows});
    // The tier as a numeral on the icon's lower right corner, so one icon serves every tier.
    if (const unsigned tier = tierOf(item); tier > 0 && height >= 0.03f) {
        const std::string numeral = roman(tier);
        const float size = height * 0.36f, width = (numeral.size() * 0.62f * size + 0.45f * size) / aspect;
        const glm::vec2 corner{at.x + height / aspect - width, at.y + height - size * 1.18f};
        rectangle({corner.x, corner.y, width, size * 1.18f}, glm::vec3(0.02f, 0.04f, 0.07f), 0.88f);
        text(numeral, {corner.x + 0.2f * size / aspect, corner.y + size * 0.14f}, size, tierColor(tier), width);
    }
}

void ConquestStation::background(std::size_t index) {
    // Tab order: market, jobs (the bar), shipyard (the hangar), hangar (the armory).
    static const char* const names[]{"market", "bar", "hangar", "armory"};
    auto& texture = m_backgrounds.at(index);
    if (!texture) texture = UiPainter::loadBackground(std::string("data/ui/station/") + names[index] + ".dds");
    m_painter.background(*texture, {0, 0, 1, 1});
}

void ConquestStation::text(const std::string& value, glm::vec2 position, float height, glm::vec3 color, float width) {
    m_painter.text(value, position, height, color, width);
}

void ConquestStation::button(glm::vec4 b, const std::string& label, bool enabled, Action action, Action secondary) {
    const bool hover = enabled && m_pointer.x >= b.x && m_pointer.x <= b.x + b.z &&
        m_pointer.y >= b.y && m_pointer.y <= b.y + b.w;
    rectangle(b, hover ? Accent : enabled ? glm::vec3(0.10f, 0.22f, 0.30f) : glm::vec3(0.07f, 0.09f, 0.11f),
        hover ? 0.9f : 0.9f);
    text(label, {b.x + 0.008f, b.y + b.w * 0.5f - 0.009f}, 0.018f, hover ? Panel : enabled ? White : Muted, b.z);
    if (enabled) m_hits.push_back({b, std::move(action), std::move(secondary)});
}

// One side of a trade: the merchant's side is tinted blue, the player's amber, each under a titled band.
void ConquestStation::sidePanel(glm::vec4 b, const std::string& title, bool merchant) {
    rectangle(b, merchant ? glm::vec3(0.03f, 0.08f, 0.13f) : glm::vec3(0.10f, 0.075f, 0.035f), 0.78f);
    rectangle({b.x, b.y, b.z, 0.034f}, merchant ? glm::vec3(0.10f, 0.32f, 0.44f) : glm::vec3(0.42f, 0.30f, 0.09f), 0.95f);
    rectangle({b.x, b.y, 0.004f, b.w}, merchant ? Accent : glm::vec3(0.95f, 0.72f, 0.28f), 0.9f);
    text(title, {b.x + 0.014f, b.y + 0.008f}, 0.015f, White, 0.3f);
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
    case Tab::Armoury: return 0;
    case Tab::Bar: return session.barOffers().size();
    }
    return 0;
}

const ShipModel& ConquestStation::model(std::uint8_t hull) {
    const auto found = m_models.find(hull);
    if (found != m_models.end()) return found->second;
    return m_models.emplace(hull, ShipModel::load(WorldObjectBuilder::clusterPath(hullInfo(hull).key))).first->second;
}

void ConquestStation::drawArmouryShip(const OwnedShip& ship, glm::vec4 area) {
    using Part = ShipModel::Part;
    m_shipPoints.clear();
    const ShipModel& shape = model(ship.hull);
    // Which Mk each voxel of a part group carries: the mix fills voxels in order from Mk I up.
    const auto mkOf = [](const std::vector<std::uint16_t>& mix, std::uint8_t gearMk, std::size_t index) {
        if (mix.empty()) return static_cast<int>(gearMk);
        std::size_t seen = 0;
        for (std::size_t mk = 0; mk < mix.size(); ++mk) if (index < (seen += mix[mk])) return static_cast<int>(mk) + 1;
        return static_cast<int>(gearMk);
    };
    const glm::vec3 mkColors[]{{0.6f, 0.6f, 0.6f}, {0.6f, 0.6f, 0.6f}, {0.25f, 0.85f, 1.0f}, {1.0f, 0.8f, 0.2f}, {1.0f, 0.35f, 0.85f}};
    const glm::vec3 colors[]{{}, {}, {0.30f, 0.55f, 1.0f}, {1.0f, 0.88f, 0.25f}, {1.0f, 0.50f, 0.18f}, {0.35f, 1.0f, 0.55f}};
    const int slots[]{0, 0, ConquestSession::ShieldSlot, ConquestSession::ReactorSlot, ConquestSession::ThrusterSlot, ConquestSession::CrewSlot};
    const auto isPart = [](Part part) { return part != Part::Hull && part != Part::Mount; };
    // Backdrop so the ghost hull and the parts read against the busy station background.
    rectangle(area, glm::vec3(0.01f, 0.03f, 0.05f), 0.55f);

    // The hull is a faint ghost, so the parts inside it show.
    std::vector<ShipPreview::Cell> cells;
    cells.reserve(shape.voxels.size());
    for (const auto& voxel : shape.voxels) {
        const auto kind = static_cast<std::size_t>(voxel.part);
        const bool part = isPart(voxel.part);
        const bool crew = voxel.part == Part::Crew;
        const int slot = crew ? ConquestSession::CrewSlot + voxel.station : slots[kind];
        const glm::vec3 color = crew && !memberAt(ship, static_cast<std::size_t>(voxel.station)) ? (m_slot == slot ? White : Warn) : m_slot == slot ? glm::mix(colors[kind], glm::vec3(1), 0.45f) : colors[kind];
        const glm::uvec3 rgb(color * 255.0f);
        cells.push_back({voxel.cell, part ? rgb.r << 16 | rgb.g << 8 | rgb.b : voxel.color, !part});
    }
    m_preview.show(std::move(cells));
    m_preview.view.area = area;
    m_preview.view.aspect = m_painter.aspect();
    m_preview.draw();

    // The parts are clickable, and a mark over the hull tells the Mk of each.
    std::array<std::size_t, 6> seen{};
    const float size = 0.6f * area.w / shape.radius;
    for (const auto& voxel : shape.voxels) {
        if (!isPart(voxel.part)) continue;
        const auto kind = static_cast<std::size_t>(voxel.part);
        const glm::vec2 point = m_preview.view.project(glm::vec3(voxel.cell)), extent(size / m_painter.aspect(), size);
        m_shipPoints.push_back({{point - extent * 0.5f, extent}, voxel.part == Part::Crew ? ConquestSession::CrewSlot + voxel.station : slots[kind]});
        if (voxel.part == Part::Crew) {
            const auto* member = memberAt(ship, static_cast<std::size_t>(voxel.station));
            text(member ? crewName(member->seed) : "EMPTY", {std::max(area.x, point.x - 0.1f), point.y - 0.035f}, 0.0105f,
                member ? colors[kind] : Warn, 0.3f);
            continue;
        }
        const bool shield = voxel.part == Part::Shield, energy = voxel.part == Part::Energy;
        const int mk = mkOf(shield ? ship.shieldMix : energy ? ship.energyMix : ship.thrusterMix,
            shield ? ship.shieldGear.mk : energy ? ship.energyGear.mk : ship.thrusterGear.mk, seen[kind]++);
        rectangle({point - extent * 0.25f, extent * 0.5f}, mkColors[std::min(mk, 4)], 0.95f);
    }
    // Tiles of the mounts, pushed apart where guns sit close together; a line leads back to the mount.
    const std::size_t mounts = std::min(shape.mounts.size(), ship.weapons.size());
    const bool crowded = mounts > 10;
    const glm::vec2 tile = crowded ? glm::vec2(0.027f, 0.058f) : glm::vec2(0.033f, 0.072f);
    std::vector<glm::vec2> anchors, centers;
    for (std::size_t i = 0; i < mounts; ++i) {
        anchors.push_back(m_preview.view.project(glm::vec3(shape.mounts[i])));
        centers.push_back(anchors.back());
    }
    for (int pass = 0; pass < 80; ++pass) {
        for (std::size_t a = 0; a < mounts; ++a)
            for (std::size_t b = a + 1; b < mounts; ++b) {
                const glm::vec2 apart = centers[b] - centers[a];
                const glm::vec2 overlap = tile * 1.06f - glm::abs(apart);
                if (overlap.x <= 0 || overlap.y <= 0) continue;
                // Along the axis that needs the smaller push; equal places part sideways.
                glm::vec2 push(0);
                if (overlap.x / tile.x < overlap.y / tile.y) push.x = (apart.x < 0 ? -0.5f : 0.5f) * overlap.x;
                else push.y = (apart.y < 0 ? -0.5f : 0.5f) * overlap.y;
                centers[a] -= push;
                centers[b] += push;
            }
        for (auto& center : centers)
            center = glm::clamp(center, glm::vec2(area.x, area.y) + tile * 0.5f,
                glm::vec2(area.x + area.z, area.y + area.w - 0.08f) - tile * 0.5f);
    }
    std::vector<glm::vec2> leads;
    for (std::size_t i = 0; i < mounts; ++i)
        if (glm::length(centers[i] - anchors[i]) > tile.x * 0.5f)
            for (const auto end : {anchors[i], centers[i]}) leads.push_back({end.x * 2 - 1, 1 - end.y * 2});
    m_painter.lines(leads, glm::vec4(Accent, 0.7f));
    for (std::size_t i = 0; i < mounts; ++i) {
        const bool selected = m_slot == static_cast<int>(i);
        const Item weapon{Item::Weapon, ship.weapons[i], ship.weaponGearAt(i).mk};
        const glm::vec4 frame{centers[i] - tile * 0.5f, tile};
        const float numberHeight = crowded ? 0.018f : 0.022f, iconHeight = tile.y - numberHeight - 0.008f;
        rectangle(frame, selected ? Warn : Accent, 0.95f);
        rectangle({frame.x + 0.0015f, frame.y + 0.002f, frame.z - 0.003f, frame.w - numberHeight - 0.002f}, glm::vec3(0.02f, 0.05f, 0.08f), 0.95f);
        icon(weapon, {centers[i].x - iconHeight * 0.5f / m_painter.aspect(), frame.y + 0.004f}, iconHeight);
        text(std::to_string(i + 1), {centers[i].x - (i >= 9 ? 0.007f : 0.0035f), frame.y + frame.w - numberHeight + 0.004f}, 0.013f, Panel, 0.03f);
        m_hits.push_back({frame, [this, i](ConquestSession&) { m_slot = static_cast<int>(i); m_assign.clear(); m_listScroll = 0; }, {}});
    }
    // Legend of the part mixes: how many voxels carry which Mk, the inner square colors on the ship.
    float legendY = area.y + area.w - 0.03f;
    const struct { const char* name; const std::vector<std::uint16_t>* mix; std::uint8_t mk; unsigned voxels; } groups[]{
        {"SHIELD", &ship.shieldMix, ship.shieldGear.mk, hullInfo(ship.hull).shieldVoxels},
        {"REACTOR", &ship.energyMix, ship.energyGear.mk, hullInfo(ship.hull).energyVoxels},
        {"THRUSTER", &ship.thrusterMix, ship.thrusterGear.mk, hullInfo(ship.hull).engineVoxels}};
    for (auto it = std::rbegin(groups); it != std::rend(groups); ++it) {
        float x = area.x + 0.008f;
        text(it->name, {x, legendY}, 0.0105f, White, 0.07f);
        x += 0.075f;
        for (std::size_t mk = 1; mk <= 4; ++mk) {
            const unsigned count = it->mix->empty() ? (mk == it->mk ? it->voxels : 0) : mk <= it->mix->size() ? (*it->mix)[mk - 1] : 0;
            if (!count) continue;
            rectangle({x, legendY + 0.002f, 0.009f, 0.014f}, mkColors[mk], 0.95f);
            text("MK " + std::string(mk == 1 ? "I" : mk == 2 ? "II" : mk == 3 ? "III" : "IV") + " x" + std::to_string(count),
                {x + 0.013f, legendY}, 0.0105f, Muted, 0.1f);
            x += 0.105f;
        }
        legendY -= 0.022f;
    }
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
        return item.kind == Item::Launcher ? whyNotLauncher(ship, item.mk).empty() :
            item.kind == Item::Mod && whyNotLauncherMod(ship, item.id).empty();
    return false;
}

namespace {
    // Fiftieths of a hold space as the spaces a player counts in.
    std::string spaces(unsigned fiftieths) {
        char buffer[24];
        std::snprintf(buffer, sizeof buffer, "%g", fiftieths / static_cast<double>(ConquestSession::CargoScale));
        return buffer;
    }

    std::string healingTime(const CrewMember& member) {
        const int seconds = static_cast<int>(std::ceil(member.injury));
        char buffer[16];
        std::snprintf(buffer, sizeof buffer, "%d:%02d", seconds / 60, seconds % 60);
        return buffer;
    }

    std::string percent(float value) { return std::to_string(static_cast<int>(std::lround(value * 100))) + "%"; }

    std::string upper(std::string value) {
        std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return value;
    }

    // What a mod costs the one who fits it; empty for other items.
    std::string drawback(const Item& item) {
        return item.kind == Item::Mod ? upper(gear::modInfo(static_cast<gear::Mod>(item.id)).drawback) : std::string();
    }

    std::string itemDetail(const Item& item) {
        switch (item.kind) {
        case Item::Weapon: {
            const auto weapon = catalogWeapon(item.id);
            return weapon.role + "  RNG " + std::to_string(static_cast<int>(weapon.profile.range)) + "  DMG " +
                std::to_string(static_cast<int>(weapon.profile.normal));
        }
        case Item::Shield: {
            const auto shield = catalogShield(item.id);
            return "PER VOXEL  CAP " + percent(shield.capacity) + "  REGEN " + percent(shield.regeneration);
        }
        case Item::Reactor: {
            const auto energy = energyTier(item.id);
            return "PER VOXEL  CAP " + percent(energy.capacity) + "  REGEN " + percent(energy.regeneration);
        }
        case Item::Thruster: {
            const auto& variant = thrusterTier(item.id);
            const float power = gear::thrusterPower(item.mk);
            return "PER VOXEL  SPEED " + percent(power * variant.speed) + "  TURN " + percent(power * variant.turn);
        }
        case Item::Launcher: return "HOLDS " + std::to_string(rockets::LauncherCapacity) + " SPACES OF ROCKETS";
        case Item::Rocket: {
            const auto& rocket = rockets::type(item.id);
            return "DMG " + std::to_string(static_cast<int>(rocket.damage)) + "  RNG " + std::to_string(static_cast<int>(rocket.range)) +
                "  TAKES " + std::to_string(rocket.size) + " OF " + std::to_string(rockets::LauncherCapacity);
        }
        default: {
            const auto& mod = gear::modInfo(static_cast<gear::Mod>(item.id));
            return std::string(mod.slot == gear::ModSlot::Launcher ? "LAUNCHER: " : "") + upper(mod.effect);
        }
        }
    }

    std::string wareKey(const Item& item) {
        return "g:" + std::to_string(item.kind) + ":" + std::to_string(item.id) + ":" + std::to_string(item.mk) +
            (item.modSlot ? "+" : "");
    }
}

std::vector<ConquestStation::Ware> ConquestStation::wares(const ConquestSession& session) const {
    std::vector<Ware> list;
    if (const auto* market = session.market(); market && !session.virtualBase()) {
        for (std::size_t i = 0; i < GoodCount; ++i) {
            Ware ware;
            ware.id = "c:" + std::to_string(i);
            ware.category = Commodities;
            ware.good = static_cast<Good>(i);
            ware.wanted = session.wantedHere(ware.good);
            ware.vendorQty = ware.wanted ? 0 : market->available(ware.good);
            ware.ownQty = session.sellable(ware.good);
            ware.locked = session.cargo(ware.good) - ware.ownQty;
            ware.space = ConquestSession::CargoScale;
            list.push_back(ware);
        }
    }
    std::map<std::string, std::size_t> found;
    const auto gearWare = [&](const Item& item) -> Ware& {
        const auto key = wareKey(item);
        const auto it = found.find(key);
        if (it != found.end()) return list[it->second];
        Ware ware;
        ware.id = key;
        ware.type = Ware::Gear;
        ware.item = item;
        ware.category = item.kind == Item::Weapon || item.kind == Item::Launcher ? Weapons : Equipment;
        auto unit = item;
        unit.voxels = 1;
        ware.space = ConquestSession::spaceOf(unit);
        found[key] = list.size();
        list.push_back(ware);
        return list.back();
    };
    for (const auto& item : session.armouryStock()) gearWare(item).unlimited = true;
    for (const auto& item : session.inventory()) gearWare(item).ownQty += item.stacks() ? item.voxels : 1;
    for (const auto& entry : session.captives()) {
        Ware ware;
        ware.id = "p:" + std::to_string(static_cast<int>(entry.first));
        ware.type = Ware::Captive;
        ware.category = Pilots;
        ware.faction = entry.first;
        ware.ownQty = entry.second;
        ware.space = ConquestSession::CaptiveSpace * ConquestSession::CargoScale;
        list.push_back(ware);
    }
    return list;
}

std::uint32_t ConquestStation::price(const ConquestSession& session, const Ware& ware, bool buy, unsigned count) {
    switch (ware.type) {
    case Ware::Commodity: return (buy ? session.buyPrice(ware.good) : session.sellPrice(ware.good)) * count;
    case Ware::Captive: return buy ? 0 : session.ransomPrice(ware.faction) * count;
    default: {
        auto item = ware.item;
        if (item.stacks()) {
            item.voxels = static_cast<std::uint16_t>(count);
            return buy ? session.buyPriceOf(item) : session.sellPriceOf(item);
        }
        return (buy ? session.buyPriceOf(item) : session.sellPriceOf(item)) * count;
    }
    }
}

void ConquestStation::confirmTrade(ConquestSession& session) {
    const auto list = wares(session);
    // Sells go first, from the last inventory entry on, so the entries still to sell keep their place.
    for (const bool buying : {false, true}) {
        for (std::size_t n = 0; n < list.size(); ++n) {
            const auto& ware = list[buying ? n : list.size() - 1 - n];
            const auto it = m_pending.find(ware.id);
            if (it == m_pending.end() || (it->second > 0) != buying) continue;
            const unsigned count = static_cast<unsigned>(std::abs(it->second));
            if (ware.type == Ware::Commodity) {
                if (buying) session.buy(ware.good, count);
                else session.sell(ware.good, count);
            } else if (ware.type == Ware::Captive) {
                session.ransomCaptives(ware.faction, count);
            } else if (buying) {
                const auto stock = session.armouryStock();
                for (std::size_t i = 0; i < stock.size(); ++i)
                    if (wareKey(stock[i]) == ware.id) { session.buyItems(i, count); break; }
            } else {
                const auto& inventory = session.inventory();
                for (std::size_t i = 0; i < inventory.size(); ++i)
                    if (wareKey(inventory[i]) == ware.id) { session.sellItems(i, count); break; }
            }
        }
    }
    m_pending.clear();
}

void ConquestStation::setCategory(Category category) {
    m_category = category;
    m_filter = 0;
    m_tradeScroll = {0, 0};
}

namespace {
    struct GearFilter { const char* name; int kind; };   // kind -1: every kind
    std::vector<GearFilter> gearFilters(int category) {
        using Item = ConquestSession::Item;
        if (category == 1) return {{"ALL", -1}, {"GUNS", Item::Weapon}, {"LAUNCHERS", Item::Launcher}};
        if (category == 2) return {{"ALL", -1}, {"SHIELDS", Item::Shield}, {"REACTORS", Item::Reactor},
            {"THRUSTERS", Item::Thruster}, {"ROCKETS", Item::Rocket}, {"MODS", Item::Mod}};
        return {};
    }
    // Shields, reactors, thrusters, rockets, mods; guns before launchers.
    int kindRank(std::uint8_t kind) {
        using Item = ConquestSession::Item;
        switch (kind) {
        case Item::Weapon: return 0;
        case Item::Launcher: return 1;
        case Item::Shield: return 2;
        case Item::Reactor: return 3;
        case Item::Thruster: return 4;
        case Item::Rocket: return 5;
        default: return 6;
        }
    }
}

void ConquestStation::drawMarket(ConquestSession& session) {
    const bool virtualBase = session.virtualBase();
    if (!virtualBase && !session.market()) return;
    const std::vector<Category> categories = virtualBase ? std::vector<Category>{Weapons, Equipment} :
        std::vector<Category>{Commodities, Weapons, Equipment, Pilots};
    if (std::find(categories.begin(), categories.end(), m_category) == categories.end()) m_category = categories.front();
    const char* categoryNames[]{"COMMODITIES", "WEAPONS", "ROCKETS / EQUIPMENT", "PILOTS"};
    const float categoryWidths[]{0.17f, 0.12f, 0.26f, 0.10f};
    float x = 0.04f;
    for (const auto category : categories) {
        const glm::vec4 bounds{x, 0.195f, categoryWidths[category], 0.04f};
        if (m_category == category) {
            rectangle(bounds, Accent, 0.95f);
            text(categoryNames[category], {bounds.x + 0.008f, bounds.y + 0.011f}, 0.018f, Panel, bounds.z);
        } else {
            button(bounds, categoryNames[category], true, [this, category](ConquestSession&) { setCategory(category); });
        }
        x += bounds.z + 0.008f;
    }
    text("CLICK MOVES 1, RIGHT CLICK 10", {0.74f, 0.206f}, 0.012f, Muted, 0.22f);

    // The filter chips (what kind of gear) apply to both sides, and so does the order.
    const auto filters = gearFilters(m_category);
    if (m_filter >= static_cast<int>(filters.size())) m_filter = 0;
    float chipX = 0.04f;
    if (!filters.empty()) {
        text("SHOW", {chipX, 0.2535f}, 0.012f, Muted, 0.05f);
        chipX += 0.05f;
        for (std::size_t i = 0; i < filters.size(); ++i) {
            const glm::vec4 bounds{chipX, 0.243f, 0.012f + 0.0105f * std::strlen(filters[i].name), 0.032f};
            if (static_cast<int>(i) == m_filter) {
                rectangle(bounds, Accent, 0.95f);
                text(filters[i].name, {bounds.x + 0.008f, bounds.y + 0.0085f}, 0.014f, Panel, bounds.z);
            } else {
                button(bounds, filters[i].name, true, [this, i](ConquestSession&) { m_filter = static_cast<int>(i); m_tradeScroll = {0, 0}; });
            }
            chipX += bounds.z + 0.006f;
        }
    }
    const char* sortNames[]{"ORDER: BY TYPE", "ORDER: BEST TIER FIRST", "ORDER: DEAREST FIRST"};
    button({0.73f, 0.243f, 0.23f, 0.032f}, sortNames[m_sort], true, [this](ConquestSession&) { m_sort = (m_sort + 1) % 3; m_tradeScroll = {0, 0}; });

    const auto all = wares(session);
    const auto pendingOf = [&](const Ware& ware) {
        const auto it = m_pending.find(ware.id);
        return it == m_pending.end() ? 0 : it->second;
    };
    constexpr float TradeRow = 0.048f, TradeTop = 0.32f;
    constexpr std::size_t TradeRows = 9;
    for (int side = 0; side < 2; ++side) {
        const bool vendor = side == 0;
        const float left = vendor ? 0.04f : 0.51f;
        sidePanel({left, 0.28f, 0.45f, 0.53f}, vendor ? (virtualBase ? "VIRTUAL OUTFITTER" : "MERCHANT") : "YOUR FLEET HOLD", vendor);
        text("QTY", {left + 0.30f, 0.288f}, 0.012f, White, 0.06f);
        text(vendor ? "PRICE" : "VALUE", {left + 0.36f, 0.288f}, 0.012f, White, 0.08f);
        std::vector<const Ware*> shown;
        for (const auto& ware : all) {
            if (ware.category != m_category) continue;
            if (ware.type == Ware::Gear && m_filter > 0 && ware.item.kind != filters[m_filter].kind) continue;
            const int moved = pendingOf(ware);
            const bool offered = vendor ? ware.wanted || ware.unlimited || static_cast<int>(ware.vendorQty) - moved > 0 :
                ware.locked > 0 || static_cast<int>(ware.ownQty) + moved > 0;
            if (offered) shown.push_back(&ware);
        }
        const auto unitPrice = [&](const Ware* ware) { return price(session, *ware, ware->type != Ware::Captive, 1); };
        const auto rank = [](const Ware* ware) { return ware->type == Ware::Gear ? kindRank(ware->item.kind) : 0; };
        const auto tier = [](const Ware* ware) { return ware->type == Ware::Gear ? tierOf(ware->item) : 0u; };
        std::stable_sort(shown.begin(), shown.end(), [&](const Ware* a, const Ware* b) {
            if (m_sort == 1 && tier(a) != tier(b)) return tier(a) > tier(b);
            if (m_sort == 2 && unitPrice(a) != unitPrice(b)) return unitPrice(a) > unitPrice(b);
            if (rank(a) != rank(b)) return rank(a) < rank(b);
            if (a->type == Ware::Gear && a->item.id != b->item.id) return a->item.id < b->item.id;
            return a->type == Ware::Gear && a->item.mk < b->item.mk;
        });
        auto& offset = m_tradeScroll[static_cast<std::size_t>(side)];
        offset = std::min(offset, shown.size() > TradeRows ? shown.size() - TradeRows : 0);
        for (std::size_t n = 0; n < TradeRows && offset + n < shown.size(); ++n) {
            const auto& ware = *shown[offset + n];
            const int moved = pendingOf(ware);
            const float y = TradeTop + n * TradeRow;
            const unsigned held = vendor ? static_cast<unsigned>(std::max(0, static_cast<int>(ware.vendorQty) - moved)) :
                static_cast<unsigned>(std::max(0, static_cast<int>(ware.ownQty) + moved));
            const bool sellable = vendor || ware.type != Ware::Captive || session.ransomPrice(ware.faction) > 0;
            const unsigned limit = vendor && ware.unlimited ? 1000u : held;
            const auto move = [this, id = ware.id, vendor, limit](unsigned count) -> Action {
                return [this, id, vendor, limit, count](ConquestSession&) {
                    const int step = static_cast<int>(std::min(count, limit));
                    if (step == 0) return;
                    auto& entry = m_pending[id];
                    entry += vendor ? step : -step;
                    if (entry == 0) m_pending.erase(id);
                };
            };
            const glm::vec4 bounds{left + 0.006f, y, 0.438f, TradeRow - 0.004f};
            row(bounds, moved != 0, sellable ? move(1) : Action{});
            if (sellable) m_hits.front().secondary = move(10);
            std::string name;
            glm::vec3 color = White;
            std::string detail;
            if (ware.type == Ware::Commodity) {
                name = goodInfo(ware.good).name;
                if (ware.good == Good::Contraband) color = Warn;
            } else if (ware.type == Ware::Captive) {
                name = std::string("CAPTIVE ") + ConquestSession::factionName(ware.faction) + " PILOT";
                detail = sellable ? "RANSOM OR BOUNTY" : "NO BUYER HERE";
            } else {
                name = itemName(ware.item);
                detail = itemDetail(ware.item);
            }
            detail += (detail.empty() ? "" : "  ") + spaces(ware.space) + " SPACE";
            if (vendor && ware.wanted) detail = "WANTED HERE FOR A JOB: NONE FOR SALE";
            if (!vendor && ware.locked) detail += "  + " + std::to_string(ware.locked) + " JOB SHIPMENT, NOT YOURS TO SELL";
            const bool mod = ware.type == Ware::Gear && ware.item.kind == Item::Mod;
            const float indent = ware.type == Ware::Gear && !mod ? 0.044f : 0.0f;
            if (ware.type == Ware::Gear) icon(ware.item, {left + 0.012f, y + 0.002f}, 0.038f);
            text(name, {left + 0.016f + indent, y + (mod ? 0.0f : 0.005f)}, 0.015f, color, 0.24f - indent);
            if (mod) {
                text(itemDetail(ware.item), {left + 0.016f, y + 0.021f}, 0.0105f, Muted, 0.28f);
                text(drawback(ware.item), {left + 0.016f, y + 0.0325f}, 0.0105f, Warn, 0.28f);
            } else text(detail, {left + 0.016f + indent, y + 0.026f}, 0.0105f, Muted, 0.28f - indent);
            text(vendor && ware.unlimited ? "-" : "x" + std::to_string(held), {left + 0.30f, y + 0.005f}, 0.015f,
                held || vendor ? White : Muted, 0.07f);
            if (moved != 0) {
                const int shownMove = vendor ? -moved : moved;
                text((shownMove > 0 ? "+" : "") + std::to_string(shownMove), {left + 0.30f, y + 0.026f}, 0.012f,
                    shownMove > 0 ? Positive : Warn, 0.07f);
            }
            // Parts are priced for a hundred voxels so that the cents of one show.
            const unsigned batch = ware.type == Ware::Gear && ware.item.stacks() ? 100 : 1;
            char each[32];
            std::snprintf(each, sizeof each, batch > 1 ? "%.2f CR" : "%.0f CR", price(session, ware, vendor, batch) / static_cast<float>(batch));
            text(vendor && virtualBase ? "FREE" : sellable ? each : "-", {left + 0.36f, y + 0.005f}, 0.015f,
                vendor ? Accent : Positive, 0.11f);
        }
        if (shown.empty()) text(vendor ? "NOTHING OFFERED" : "NOTHING HELD", {left + 0.016f, TradeTop + 0.01f}, 0.014f, Muted, 0.3f);
        if (shown.size() > TradeRows)
            text(std::to_string(offset + 1) + "-" + std::to_string(std::min(shown.size(), offset + TradeRows)) + " OF " +
                std::to_string(shown.size()), {left + 0.34f, 0.795f}, 0.01f, Muted, 0.1f);
    }

    // The bottom line: what the pending moves cost and bring in, and whether the hold takes them.
    std::uint32_t buying = 0, selling = 0;
    std::int64_t space = 0;
    for (const auto& ware : all) {
        const int moved = pendingOf(ware);
        if (moved == 0) continue;
        const unsigned count = static_cast<unsigned>(std::abs(moved));
        (moved > 0 ? buying : selling) += price(session, ware, moved > 0, count);
        space += static_cast<std::int64_t>(moved) * ware.space;
    }
    const std::int64_t load = session.cargoLoad() + space;
    const std::int64_t capacity = static_cast<std::int64_t>(session.cargoCapacity()) * ConquestSession::CargoScale;
    const bool roomy = virtualBase || load <= capacity;
    const bool affordable = virtualBase || session.credits() + selling >= buying;
    rectangle({0.04f, 0.818f, 0.92f, 0.06f}, Panel, 0.85f);
    if (virtualBase) {
        text("EVERYTHING IS FREE HERE", {0.055f, 0.828f}, 0.016f, Positive, 0.4f);
    } else {
        text("BUYING " + credits(buying) + "    SELLING " + credits(selling), {0.055f, 0.824f}, 0.016f, White, 0.45f);
        const bool gain = selling >= buying;
        text("BALANCE " + std::string(gain ? "+" : "-") + credits(gain ? selling - buying : buying - selling), {0.055f, 0.848f}, 0.014f,
            affordable ? (gain ? Positive : Accent) : Bad, 0.3f);
        text("HOLD " + spaces(static_cast<unsigned>(std::max<std::int64_t>(load, 0))) + " / " + spaces(static_cast<unsigned>(capacity)) +
            " SPACES" + (load != session.cargoLoad() ? "  (AFTER)" : ""), {0.40f, 0.848f}, 0.014f, roomy ? Muted : Bad, 0.3f);
    }
    const bool pending = !m_pending.empty();
    button({0.70f, 0.826f, 0.13f, 0.044f}, "RESET", pending, [this](ConquestSession&) { m_pending.clear(); });
    button({0.84f, 0.826f, 0.11f, 0.044f}, "CONFIRM", pending && roomy && affordable,
        [this](ConquestSession& s) { confirmTrade(s); });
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
        text(jobText(session, job) + detail, {0.06f, y + 0.016f}, 0.018f, Accent, 0.62f);
        text("+" + credits(job.reward), {0.69f, y + 0.016f}, 0.018f, Positive, 0.12f);
        // Giving a job up takes a second click.
        const auto id = job.id;
        button({0.82f, y + 0.007f, 0.12f, RowHeight - 0.02f}, m_abandon == id ? "REALLY?" : "ABANDON", true, [id, this](ConquestSession& s) {
            if (m_abandon == id) s.abandonJob(id);
            m_abandon = m_abandon == id ? 0 : id;
        });
        y += RowHeight;
    }
    text("GIVING UP A JOB HANDS ITS SHIPMENT BACK, WHAT IS MISSING OF IT IS PAID FOR, AND COSTS SOME STANDING.", {0.06f, y + 0.01f}, 0.012f, Muted, 0.88f);
}

void ConquestStation::drawShipyard(ConquestSession& session) {
    constexpr float Row = 0.0505f;
    const std::size_t fleet = session.ships().size();
    m_fleetScroll = std::min(m_fleetScroll, fleet > VisibleRows ? fleet - VisibleRows : 0);
    sidePanel({0.035f, 0.19f, 0.31f, 0.62f}, "FOR SALE, WITHOUT CREW", true);
    sidePanel({0.61f, 0.19f, 0.355f, 0.62f}, "YOUR FLEET " + std::to_string(fleet) + renownText(session), false);
    const auto sailing = session.fieldedIndices();
    if (fleet > VisibleRows) text("PAGE UP / DOWN SCROLLS", {0.81f, 0.198f}, 0.011f, White, 0.15f);
    const auto hovered = [&](glm::vec4 b) {
        return m_pointer.x >= b.x && m_pointer.x <= b.x + b.z && m_pointer.y >= b.y && m_pointer.y <= b.y + b.w;
    };
    const auto forSale = session.shipsForSale();
    std::optional<std::uint8_t> shown;
    if (m_row < forSale.size()) shown = forSale[m_row];
    for (std::size_t i = 0; i < forSale.size(); ++i) {
        const auto hull = forSale[i];
        const float y = ListTop + i * Row;
        const auto& info = hullInfo(hull);
        const auto price = session.hullBuyPrice(hull);
        const glm::vec4 bounds{0.04f, y, 0.30f, Row - 0.005f};
        row(bounds, m_row == i, [i, this](ConquestSession&) { m_row = i; });
        if (hovered(bounds)) shown = hull;
        text(info.name, {0.05f, y + 0.006f}, 0.016f, White, 0.18f);
        text("GUNS " + std::to_string(info.hardpoints) + "  CARGO " + std::to_string(info.cargo), {0.05f, y + 0.027f}, 0.012f, Muted, 0.18f);
        const bool commands = shipPower(hull) <= session.commandLimit();
        button({0.235f, y + 0.007f, 0.10f, Row - 0.019f}, commands ? credits(price) : "COMMAND " + command(shipPower(hull)),
            commands && session.canAfford(price),
            [hull](ConquestSession& s) { s.buyShip(hull); });
    }
    for (std::size_t n = 0; n < VisibleRows && m_fleetScroll + n < fleet; ++n) {
        const std::size_t i = m_fleetScroll + n;
        const float y = ListTop + n * Row;
        const auto& ship = session.ships()[i];
        const glm::vec4 bounds{0.615f, y, 0.345f, Row - 0.005f};
        rectangle(bounds, Panel, 0.6f);
        if (hovered(bounds)) shown = ship.hull;
        const bool yours = hasPlayer(ship);
        text((i == 0 ? "FLAGSHIP  " : "") + shipName(ship), {0.625f, y + 0.006f}, 0.016f, i == 0 ? Accent : White, 0.165f);
        const bool beyond = hasCaptain(ship) && std::find(sailing.begin(), sailing.end(), i) == sailing.end();
        text(beyond ? "STAYS: BEYOND YOUR COMMAND" :
            (yours ? "YOU  " : "") + std::string(fullyCrewed(ship) ? "CREWED" : "NEEDS " + missingCrew(ship)),
            {0.625f, y + 0.027f}, 0.012f, hasCaptain(ship) && !beyond ? Muted : Warn, 0.165f);
        button({0.795f, y + 0.007f, 0.045f, Row - 0.019f}, "FLY", !yours, [i](ConquestSession& s) { s.flyShip(i); });
        button({0.845f, y + 0.007f, 0.11f, Row - 0.019f}, "SELL " + std::to_string(shipValue(ship) / 2),
            fleet > 1, [i](ConquestSession& s) { s.sellShip(i); });
    }
    if (!shown && fleet) shown = session.ships().front().hull;
    if (shown) drawHullSheet(*shown, {0.355f, 0.19f, 0.245f, 0.62f});
}

// A hull as the yard presents it: its looks and how it compares to the best of all hulls.
void ConquestStation::drawHullSheet(std::uint8_t hull, glm::vec4 area) {
    const auto& info = hullInfo(hull);
    rectangle(area, Panel, 0.8f);
    rectangle({area.x, area.y, area.z, 0.003f}, Accent);
    text(info.name, {area.x + 0.012f, area.y + 0.012f}, 0.018f, Accent, area.z - 0.02f);
    text(std::string(info.archetype) + "  CREW " + std::to_string(stationCount(info.archetype)), {area.x + 0.012f, area.y + 0.036f}, 0.012f, Muted, area.z - 0.02f);
    m_preview.show(model(hull));
    m_preview.view.area = {area.x + 0.008f, area.y + 0.055f, area.z - 0.016f, 0.27f};
    m_preview.view.aspect = m_painter.aspect();
    m_preview.draw();

    struct Value { const char* name; float (*of)(const HullInfo&); };
    static const Value values[]{
        {"GUNS", [](const HullInfo& h) { return static_cast<float>(h.hardpoints); }},
        {"HULL", [](const HullInfo& h) { return static_cast<float>(h.voxels); }},
        {"SHIELD", [](const HullInfo& h) { return static_cast<float>(h.shieldVoxels); }},
        {"ENERGY", [](const HullInfo& h) { return static_cast<float>(h.energyVoxels); }},
        {"SPEED", [](const HullInfo& h) { return h.speed; }},
        {"TURNING", [](const HullInfo& h) { return h.turn; }},
        {"CARGO", [](const HullInfo& h) { return static_cast<float>(h.cargo); }}};
    float y = area.y + 0.335f;
    for (const auto& value : values) {
        float best = 0;
        for (std::size_t i = 0; i < hullCount(); ++i) best = std::max(best, value.of(hullInfo(static_cast<std::uint8_t>(i))));
        const float own = value.of(info);
        char number[16];
        std::snprintf(number, sizeof number, own < 10 && own != std::floor(own) ? "%.2f" : "%.0f", own);
        text(value.name, {area.x + 0.012f, y}, 0.0125f, Muted, 0.07f);
        rectangle({area.x + 0.075f, y + 0.001f, 0.11f, 0.012f}, {0.10f, 0.16f, 0.21f});
        // The root keeps the small hulls apart beside the giants.
        rectangle({area.x + 0.075f, y + 0.001f, 0.11f * (best > 0 ? std::sqrt(own / best) : 0.0f), 0.012f}, Accent * 0.8f);
        text(number, {area.x + 0.193f, y}, 0.0125f, White, 0.05f);
        y += 0.0255f;
    }
    text("GUNS UP TO " + mk(info.weapon.high) + "  SHIELD " + mk(info.shieldTier.high), {area.x + 0.012f, y + 0.008f}, 0.0115f, Muted, area.z - 0.02f);
    text("REACTOR " + mk(info.reactor.high) + "  THRUSTER " + mk(info.thruster.high), {area.x + 0.012f, y + 0.03f}, 0.0115f, Muted, area.z - 0.02f);
}

unsigned ConquestStation::amount(std::size_t key, unsigned maxValue) const {
    const auto it = m_assign.find(key);
    return std::min(it == m_assign.end() ? maxValue : it->second, maxValue);
}

// A slider from 0 to maxValue with fine steps at both ends; clicking or dragging on the track sets the amount.
void ConquestStation::slider(glm::vec4 b, std::size_t key, unsigned maxValue) {
    const unsigned value = amount(key, maxValue);
    const glm::vec4 track{b.x + 0.03f, b.y + b.w * 0.5f - 0.007f, b.z - 0.06f, 0.014f};
    button({b.x, b.y, 0.026f, b.w}, "-", value > 0, [this, key, value](ConquestSession&) { m_assign[key] = value - 1; });
    button({b.x + b.z - 0.026f, b.y, 0.026f, b.w}, "+", value < maxValue,
        [this, key, value](ConquestSession&) { m_assign[key] = value + 1; });
    rectangle({track.x, track.y - 0.004f, track.z, track.w + 0.008f}, Panel, 0.95f);
    const float fraction = maxValue ? static_cast<float>(value) / maxValue : 0.0f;
    rectangle({track.x, track.y - 0.004f, track.z * fraction, track.w + 0.008f}, Accent * 0.55f);
    rectangle({track.x + (track.z - 0.005f) * fraction, track.y - 0.006f, 0.005f, track.w + 0.012f}, Accent);
    text(std::to_string(value), {track.x + track.z * 0.5f - 0.008f, track.y - 0.002f}, 0.011f, White, 0.06f);
    if (maxValue == 0) return;
    const glm::vec4 grab{track.x, b.y, track.z, b.w};
    m_hits.push_back({grab, [this, key, grab, maxValue](ConquestSession&) {
        m_dragKey = key;
        m_dragBounds = grab;
        m_dragMax = maxValue;
        m_assign[key] = static_cast<unsigned>(std::lround(std::clamp((m_pointer.x - grab.x) / grab.z, 0.0f, 1.0f) * maxValue));
    }, {}});
}

void ConquestStation::drawSlotDetail(ConquestSession& session, const OwnedShip& ship) {
    constexpr float Left = 0.56f, Width = 0.40f, Top = 0.33f, Bottom = 0.81f;
    rectangle({Left, 0.24f, Width, 0.57f}, Panel, 0.72f);
    const auto& inventory = session.inventory();
    const auto& info = hullInfo(ship.hull);
    const std::size_t shipIndex = m_ship;
    const bool mount = m_slot >= 0 && m_slot < static_cast<int>(ship.weapons.size());
    float y = 0.25f;
    const auto heading = [&](const std::string& title, const std::string& detail, glm::vec3 color = Accent) {
        text(title, {Left + 0.014f, y}, 0.017f, color, Width - 0.17f);
        text(detail, {Left + 0.014f, y + 0.028f}, 0.0115f, Muted, Width - 0.03f);
    };
    const auto remove = [&](bool enabled) {
        button({Left + Width - 0.145f, 0.248f, 0.135f, 0.036f}, "REMOVE FIT", enabled,
            [this](ConquestSession& s) { s.unfitGear(m_ship, m_slot, 0); m_assign.clear(); });
    };
    // Under the heading: what a gun or launcher still needs for a mod, or the way to take its mod off.
    const auto modButton = [&](std::uint8_t mod, bool open) {
        const glm::vec4 bounds{Left + Width - 0.205f, 0.291f, 0.195f, 0.034f};
        const auto slotPrice = session.modSlotPriceOf(ship, m_slot);
        if (mod)
            button(bounds, "REMOVE MOD", true, [this](ConquestSession& s) { s.unfitGear(m_ship, m_slot, 1); m_assign.clear(); });
        else if (slotPrice)
            button(bounds, session.virtualBase() ? std::string("ADD MOD SLOT") : "MOD SLOT " + std::to_string(slotPrice) + " CR", true,
                [this](ConquestSession& s) { s.buyModSlot(m_ship, m_slot); m_assign.clear(); });
        else
            text(open ? "MOD SLOT FREE" : "MODS NEED MK III", {bounds.x + 0.008f, 0.305f}, 0.012f, open ? Accent : Muted, bounds.z);
    };
    std::vector<std::size_t> shown;
    const auto windowed = [&](float rowHeight, const std::function<void(std::size_t, float)>& draw) {
        const std::size_t rows = static_cast<std::size_t>((Bottom - Top) / rowHeight);
        m_listScroll = std::min(m_listScroll, shown.size() > rows ? shown.size() - rows : 0);
        for (std::size_t n = 0; n < rows && m_listScroll + n < shown.size(); ++n) draw(shown[m_listScroll + n], Top + n * rowHeight);
        if (shown.size() > rows)
            text("WHEEL OR PAGE UP / DOWN: " + std::to_string(m_listScroll + 1) + "-" + std::to_string(std::min(shown.size(), m_listScroll + rows)) +
                " OF " + std::to_string(shown.size()), {Left + 0.014f, 0.795f}, 0.01f, Muted, 0.3f);
    };

    if (m_slot >= ConquestSession::CrewSlot) {
        drawCrewDetail(session, ship);
        return;
    }
    if (mount) {
        const auto slot = static_cast<std::size_t>(m_slot);
        const auto weapon = ship.weapons[slot];
        const auto fitted = ship.weaponGearAt(m_slot);
        heading("MOUNT " + std::to_string(slot + 1) + ": " + (weapon ? weaponName(weapon) + " " + mk(fitted.mk) : "EMPTY"),
            (fitted.mod ? "MOD " + modName(fitted.mod) + "   " : std::string()) + "GUNS UP TO " + mk(info.weapon.high) + " ON THIS HULL");
        remove(weapon != 0);
        if (weapon) modButton(fitted.mod, fitted.modSlot);
        for (std::size_t i = 0; i < inventory.size(); ++i)
            if (fitsItem(session, ship, m_slot, inventory[i])) shown.push_back(i);
        text("GUNS AND MODS THAT FIT", {Left + 0.014f, 0.305f}, 0.012f, Muted, 0.17f);
        if (shown.empty()) text("NO SPARE GUN FITS. BUY ONE ON THE TRADE TAB.", {Left + 0.014f, Top + 0.01f}, 0.013f, Warn, Width - 0.03f);
        windowed(0.056f, [&](std::size_t i, float rowY) {
            const glm::vec4 bounds{Left + 0.008f, rowY, Width - 0.016f, 0.052f};
            row(bounds, false, [this, shipIndex, slotId = m_slot, i](ConquestSession& s) { s.fitGear(shipIndex, slotId, i); m_assign.clear(); });
            icon(inventory[i], {bounds.x + 0.006f, rowY + 0.004f}, 0.044f);
            text(itemName(inventory[i]), {bounds.x + 0.056f, rowY + 0.003f}, 0.015f, White, 0.26f);
            text(itemDetail(inventory[i]), {bounds.x + 0.056f, rowY + 0.025f}, 0.0105f, Muted, 0.27f);
            text(drawback(inventory[i]), {bounds.x + 0.056f, rowY + 0.037f}, 0.0105f, Warn, 0.27f);
            text("FIT", {bounds.x + bounds.z - 0.045f, rowY + 0.016f}, 0.015f, Accent, 0.04f);
        });
        return;
    }

    if (m_slot == ConquestSession::LauncherSlot) {
        const unsigned capacity = rocketCapacity(ship), used = rocketsUsed(ship);
        heading(ship.launcher ? "ROCKET LAUNCHER " + mk(ship.launcher) : "NO ROCKET LAUNCHER",
            ship.launcher ? (ship.launcherMod ? "MOD " + modName(ship.launcherMod) + "   " : std::string()) + "BAY " + std::to_string(used) + " / " + std::to_string(capacity) + (ship.launcherMod ? " SPACES" : " SPACES, 1 TO 5 PER ROCKET") :
                "FIT A LAUNCHER FROM YOUR HOLD TO CARRY ROCKETS.", ship.launcher ? Accent : Warn);
        remove(ship.launcher != 0);
        if (ship.launcher) modButton(ship.launcherMod, ship.launcherModSlot);
        if (!ship.launcher) {
            for (std::size_t i = 0; i < inventory.size(); ++i)
                if (inventory[i].kind == Item::Launcher) shown.push_back(i);
            if (shown.empty()) text("NO LAUNCHER IN THE HOLD. BUY ONE ON THE TRADE TAB.", {Left + 0.014f, Top + 0.01f}, 0.013f, Warn, Width - 0.03f);
            windowed(0.056f, [&](std::size_t i, float rowY) {
                const glm::vec4 bounds{Left + 0.008f, rowY, Width - 0.016f, 0.052f};
                const bool fits = whyNotLauncher(ship, inventory[i].mk).empty();
                row(bounds, false, fits ? Action([shipIndex, i](ConquestSession& s) { s.fitGear(shipIndex, ConquestSession::LauncherSlot, i); }) : Action{});
                text(itemName(inventory[i]), {bounds.x + 0.01f, rowY + 0.006f}, 0.015f, White, 0.3f);
                text(fits ? itemDetail(inventory[i]) : whyNotLauncher(ship, inventory[i].mk), {bounds.x + 0.01f, rowY + 0.029f}, 0.0105f,
                    fits ? Muted : Warn, 0.3f);
            });
            return;
        }
        float bay = 0.31f;
        text("IN THE BAY", {Left + 0.014f, bay}, 0.012f, Muted, 0.2f);
        bay += 0.022f;
        for (std::size_t i = 0; i < ship.rocketStock.size() && i < 4; ++i) {
            const auto& stack = ship.rocketStock[i];
            const auto& rocket = rockets::type(stack.type);
            text(std::string(rocket.name) + " " + mk(rocket.tier) + "  x" + std::to_string(stack.count) + "  (" +
                std::to_string(stack.count * rocket.size) + " SPACES)", {Left + 0.014f, bay + 0.008f}, 0.013f,
                rockets::fires(ship.launcher, rocket) ? White : Warn, 0.24f);
            button({Left + Width - 0.14f, bay, 0.05f, 0.028f}, "-1", true,
                [this, shipIndex, i](ConquestSession& s) { s.unloadRockets(shipIndex, i, 1); m_assign.clear(); });
            button({Left + Width - 0.085f, bay, 0.075f, 0.028f}, "ALL", true,
                [this, shipIndex, i, count = stack.count](ConquestSession& s) { s.unloadRockets(shipIndex, i, count); m_assign.clear(); });
            bay += 0.032f;
        }
        if (ship.rocketStock.empty()) text("EMPTY", {Left + 0.014f, bay + 0.004f}, 0.013f, Muted, 0.2f);
        for (std::size_t i = 0; i < inventory.size(); ++i)
            if (inventory[i].kind == Item::Rocket || (inventory[i].kind == Item::Mod && fitsItem(session, ship, m_slot, inventory[i])))
                shown.push_back(i);
        text("ROCKETS AND MODS IN THE HOLD", {Left + 0.014f, 0.465f}, 0.012f, Muted, 0.3f);
        if (shown.empty()) text("NO ROCKETS. BUY SOME ON THE TRADE TAB.", {Left + 0.014f, 0.495f}, 0.013f, Warn, Width - 0.03f);
        const unsigned free = capacity - std::min(capacity, used);
        const std::size_t rows = static_cast<std::size_t>((Bottom - 0.49f) / 0.075f);
        m_listScroll = std::min(m_listScroll, shown.size() > rows ? shown.size() - rows : 0);
        for (std::size_t n = 0; n < rows && m_listScroll + n < shown.size(); ++n) {
            const auto i = shown[m_listScroll + n];
            const float rowY = 0.49f + n * 0.075f;
            rectangle({Left + 0.008f, rowY, Width - 0.016f, 0.07f}, glm::vec3(0.055f, 0.105f, 0.15f), 0.7f);
            if (inventory[i].kind == Item::Mod) {
                text(itemName(inventory[i]), {Left + 0.018f, rowY + 0.005f}, 0.014f, White, 0.3f);
                text(itemDetail(inventory[i]), {Left + 0.018f, rowY + 0.025f}, 0.0105f, Muted, 0.36f);
                text(drawback(inventory[i]), {Left + 0.018f, rowY + 0.042f}, 0.0105f, Warn, 0.245f);
                button({Left + 0.27f, rowY + 0.038f, 0.11f, 0.028f}, "FIT", true,
                    [this, shipIndex, i](ConquestSession& s) { s.fitGear(shipIndex, ConquestSession::LauncherSlot, i); m_assign.clear(); });
                continue;
            }
            const auto& rocket = rockets::type(inventory[i].id);
            icon(inventory[i], {Left + Width - 0.064f, rowY + 0.004f}, 0.036f);
            text(itemName(inventory[i]) + "  x" + std::to_string(inventory[i].voxels), {Left + 0.018f, rowY + 0.005f}, 0.014f, White, 0.3f);
            text(itemDetail(inventory[i]), {Left + 0.018f, rowY + 0.022f}, 0.0105f, rockets::fires(ship.launcher, rocket) ? Muted : Warn, 0.36f);
            const unsigned most = std::min<unsigned>(inventory[i].voxels, free / rocket.size);
            slider({Left + 0.018f, rowY + 0.038f, 0.23f, 0.028f}, i, most);
            const unsigned count = amount(i, most);
            button({Left + 0.27f, rowY + 0.038f, 0.11f, 0.028f}, "LOAD " + std::to_string(count), count > 0,
                [this, shipIndex, i, count](ConquestSession& s) { s.loadRockets(shipIndex, i, count); m_assign.clear(); });
        }
        return;
    }

    const bool shield = m_slot == ConquestSession::ShieldSlot, reactor = m_slot == ConquestSession::ReactorSlot;
    const auto slotKind = shield ? gear::ModSlot::Shield : reactor ? gear::ModSlot::Reactor : gear::ModSlot::Thruster;
    const auto kind = shield ? Item::Shield : reactor ? Item::Reactor : Item::Thruster;
    const unsigned voxels = voxelsFor(ship.hull, slotKind);
    const auto mix = partMix(ship, slotKind);
    std::string fitted;
    for (std::size_t m = 0; m < mix.size(); ++m)
        if (mix[m]) fitted += (fitted.empty() ? "" : "   ") + mk(static_cast<unsigned>(m + 1)) + " x" + std::to_string(mix[m]);
    const unsigned cap = shield ? info.shieldTier.high : reactor ? info.reactor.high : info.thruster.high;
    heading(std::string(shield ? "SHIELD" : reactor ? "ENERGY REACTOR" : "THRUSTERS") + ": " + std::to_string(voxels) + " VOXELS",
        "FITTED  " + fitted + "     HULL TAKES UP TO " + mk(cap));
    remove(shield && ship.shield != 0);
    for (std::size_t i = 0; i < inventory.size(); ++i)
        if (inventory[i].kind == kind) shown.push_back(i);
    text("PARTS IN THE HOLD. MIX MKS FREELY, THE PART TYPE APPLIES TO ALL VOXELS. REPLACED PARTS GO BACK TO THE HOLD.", {Left + 0.014f, 0.305f}, 0.0105f, Muted, Width - 0.03f);
    if (shown.empty()) text("NO PARTS IN THE HOLD. BUY SOME ON THE TRADE TAB.", {Left + 0.014f, Top + 0.01f}, 0.013f, Warn, Width - 0.03f);
    windowed(0.075f, [&](std::size_t i, float rowY) {
        const auto& item = inventory[i];
        const std::string why = shield ? whyNotShield(ship, item.mk, 0) : reactor ? whyNotReactor(ship, item.mk, 0) : whyNotThruster(ship, item.mk);
        rectangle({Left + 0.008f, rowY, Width - 0.016f, 0.07f}, glm::vec3(0.055f, 0.105f, 0.15f), 0.7f);
        icon(item, {Left + Width - 0.064f, rowY + 0.004f}, 0.036f);
        text(itemName(item) + "  x" + std::to_string(item.voxels), {Left + 0.018f, rowY + 0.005f}, 0.014f, White, 0.3f);
        text(why.empty() ? itemDetail(item) : why, {Left + 0.018f, rowY + 0.021f}, 0.0095f, why.empty() ? Muted : Warn, 0.36f);
        const unsigned most = why.empty() ? std::min<unsigned>(item.voxels, voxels) : 0;
        slider({Left + 0.018f, rowY + 0.038f, 0.23f, 0.028f}, i, most);
        const unsigned count = amount(i, most);
        button({Left + 0.27f, rowY + 0.038f, 0.11f, 0.028f}, "ASSIGN " + std::to_string(count), count > 0,
            [this, shipIndex, slotId = m_slot, i, count](ConquestSession& s) { s.assignParts(shipIndex, slotId, i, count); m_assign.clear(); });
    });
}

// A crew station, chosen like a gun mount: all stations of the ship on top, then the people who can serve at it.
void ConquestStation::drawCrewDetail(ConquestSession& session, const OwnedShip& ship) {
    constexpr float Left = 0.56f, Width = 0.40f, Bottom = 0.79f;
    const std::size_t shipIndex = m_ship;
    const std::string archetype = hullInfo(ship.hull).archetype;
    const std::size_t stations = stationCount(archetype);
    const auto chosen = std::min<std::size_t>(static_cast<std::size_t>(m_slot - ConquestSession::CrewSlot), stations - 1);
    const auto role = stationRole(archetype, chosen);
    const auto& reserve = session.crewReserve();
    const auto injured = [&](std::uint32_t seed) {
        const auto found = std::find_if(reserve.begin(), reserve.end(), [&](const CrewMember& member) { return member.seed == seed; });
        return found == reserve.end() ? std::string() : crewName(seed) + " RETURNS IN " + healingTime(*found);
    };
    text("CREW STATIONS: " + std::to_string(ship.crew.size()) + "/" + std::to_string(stations) + " MANNED", {Left + 0.014f, 0.25f}, 0.017f,
        ship.crew.size() == stations ? Positive : Warn, Width - 0.03f);
    float y = 0.282f;
    for (std::size_t n = 0; n < stations; ++n, y += 0.031f) {
        const auto* member = memberAt(ship, n);
        const auto* held = heldStation(ship, n);
        row({Left + 0.008f, y, Width - 0.016f, 0.028f}, n == chosen, [this, n](ConquestSession&) {
            m_slot = ConquestSession::CrewSlot + static_cast<int>(n);
            m_listScroll = 0;
        });
        text(std::to_string(n + 1) + "  " + roleName(stationRole(archetype, n)), {Left + 0.016f, y + 0.007f}, 0.012f, Muted, 0.11f);
        text(member ? crewName(member->seed) + "  " + memberTitle(*member) : held ? injured(held->seed) : "EMPTY", {Left + 0.125f, y + 0.007f}, 0.012f,
            !member ? Warn : isPlayer(*member) ? Accent : White, 0.26f);
    }
    y += 0.008f;
    const auto* current = memberAt(ship, chosen);
    text("STATION " + std::to_string(chosen + 1) + ": " + roleName(role), {Left + 0.014f, y + 0.007f}, 0.014f, Positive, 0.2f);
    if (current)
        button({Left + Width - 0.135f, y, 0.12f, 0.028f}, "UNASSIGN", true,
            [shipIndex, index = static_cast<std::size_t>(current - ship.crew.data())](ConquestSession& s) { s.unassignCrew(shipIndex, index); });
    y += 0.038f;
    std::vector<std::size_t> fitting;
    for (std::size_t r = 0; r < reserve.size(); ++r)
        if (static_cast<CrewRole>(reserve[r].role) == role) fitting.push_back(r);
    if (fitting.empty()) {
        text("NO " + std::string(roleName(role)) + " IN THE HOLD. HIRE CREW AT THE BAR.", {Left + 0.014f, y + 0.01f}, 0.013f, Muted, Width - 0.03f);
        return;
    }
    const auto rows = static_cast<std::size_t>((Bottom - y) / 0.036f);
    m_listScroll = std::min(m_listScroll, fitting.size() > rows ? fitting.size() - rows : 0);
    for (std::size_t n = 0; n < rows && m_listScroll + n < fitting.size(); ++n, y += 0.036f) {
        const std::size_t r = fitting[m_listScroll + n];
        const auto& member = reserve[r];
        rectangle({Left + 0.008f, y, Width - 0.016f, 0.032f}, glm::vec3(0.055f, 0.105f, 0.15f), 0.7f);
        text(crewName(member.seed) + "  " + memberTitle(member), {Left + 0.018f, y + 0.008f}, 0.013f, isPlayer(member) ? Accent : White, 0.25f);
        button({Left + Width - 0.135f, y + 0.002f, 0.12f, 0.028f}, member.fit() ? "ASSIGN" : "INJURED " + healingTime(member), member.fit(),
            [this, shipIndex, r, chosen](ConquestSession& s) {
                const bool player = isPlayer(s.crewReserve()[r]);
                if (s.assignCrew(shipIndex, r, chosen) && player) m_ship = 0;
            });
    }
}

void ConquestStation::drawArmoury(ConquestSession& session) {
    const auto& ships = session.ships();
    if (ships.empty()) return;
    m_ship = std::min(m_ship, ships.size() - 1);
    if (m_slot >= 0 && m_slot < ConquestSession::ShieldSlot && m_slot >= static_cast<int>(ships[m_ship].weapons.size())) m_slot = ships[m_ship].weapons.empty() ? ConquestSession::ShieldSlot : 0;
    const std::size_t fleet = ships.size();
    const auto ship = ships[m_ship];
    const auto& hull = hullInfo(ship.hull);
    const auto select = [this](int slot) { return [this, slot](ConquestSession&) { m_slot = slot; m_assign.clear(); m_listScroll = 0; }; };
    button({0.04f, 0.195f, 0.06f, 0.04f}, "PREV", fleet > 1,
        [this, fleet](ConquestSession&) { m_ship = (m_ship + fleet - 1) % fleet; m_slot = 0; m_assign.clear(); });
    button({0.68f, 0.195f, 0.17f, 0.04f}, hasPlayer(ship) ? "YOU FLY THIS SHIP" : "FLY THIS SHIP", !hasPlayer(ship) && !session.virtualBase(),
        [this](ConquestSession& s) { if (s.flyShip(m_ship)) m_ship = 0; });
    button({0.37f, 0.195f, 0.06f, 0.04f}, "NEXT", fleet > 1,
        [this, fleet](ConquestSession&) { m_ship = (m_ship + 1) % fleet; m_slot = 0; m_assign.clear(); });
    text((m_ship == 0 ? "FLAGSHIP  " : "") + shipName(ship), {0.108f, 0.203f}, 0.018f, Accent, 0.26f);
    text("POWER " + std::to_string(static_cast<int>(powerRatio(ship) * 100)) + "%", {0.45f, 0.208f}, 0.013f,
        powerRatio(ship) < 1 ? Warn : Muted, 0.1f);
    text("SHIP " + std::to_string(m_ship + 1) + "/" + std::to_string(fleet) + "   VARIANT " + std::to_string(hull.variant),
        {0.54f, 0.208f}, 0.013f, Muted, 0.1f);

    rectangle({0.04f, 0.24f, 0.50f, 0.57f}, Panel, 0.62f);
    drawArmouryShip(ship, {0.05f, 0.25f, 0.48f, 0.41f});
    const std::pair<const char*, int> slots[]{{"SHIELD", ConquestSession::ShieldSlot}, {"ENERGY", ConquestSession::ReactorSlot},
        {"THRUSTERS", ConquestSession::ThrusterSlot}, {"ROCKETS", ConquestSession::LauncherSlot}, {"CREW", ConquestSession::CrewSlot}};
    const glm::vec3 legend[]{{0.30f, 0.55f, 1.0f}, {1.0f, 0.88f, 0.25f}, {1.0f, 0.50f, 0.18f}, {}, {0.35f, 1.0f, 0.55f}};
    for (std::size_t i = 0; i < 5; ++i) {
        const glm::vec4 bounds{0.05f + i * 0.095f, 0.67f, 0.09f, 0.04f};
        const bool active = i == 4 ? m_slot >= slots[i].second : m_slot == slots[i].second;
        if (i != 3) rectangle({bounds.x, bounds.y + bounds.w - 0.006f, bounds.z, 0.006f}, legend[i]);
        button(bounds, slots[i].first, true, select(slots[i].second));
        if (active) rectangle({bounds.x, bounds.y, bounds.z, 0.003f}, White);
    }
    text("MOUNTS " + std::to_string(ship.weapons.size()) + "  SHIELD " + std::to_string(hull.shieldVoxels) + " VOXELS  ENERGY " +
        std::to_string(hull.energyVoxels) + "  THRUSTERS " + std::to_string(hull.engineVoxels), {0.05f, 0.725f}, 0.0115f, Muted, 0.48f);
    text("CLICK A NUMBERED MOUNT OR A COLOURED VOXEL (GREEN: CREW, ORANGE: EMPTY STATION).", {0.05f, 0.75f}, 0.0115f, Accent, 0.48f);
    text("TIER CAPS  GUNS " + mk(hull.weapon.high) + "  SHIELD " + mk(hull.shieldTier.high) + "  REACTOR " + mk(hull.reactor.high) +
        "  THRUSTER " + mk(hull.thruster.high), {0.05f, 0.775f}, 0.0115f, Muted, 0.48f);
    drawSlotDetail(session, ships[m_ship]);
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
    if (session.virtualBase()) {
        drawTuning(session);
        return;
    }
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
    sidePanel({0.035f, 0.19f, 0.47f, 0.62f}, "FOR HIRE", true);
    // The table: name, role, signing fee, yearly wage and the arrow that hires. Details show on hover.
    const float columns[]{0.05f, 0.19f, 0.295f, 0.37f};
    const char* heads[]{"NAME", "ROLE", "HIRE", "WAGE/YEAR"};
    for (std::size_t c = 0; c < 4; ++c) text(heads[c], {columns[c], 0.232f}, 0.012f, Muted, 0.1f);
    constexpr float TableTop = 0.255f, TableRow = 0.05f;
    std::function<void()> tip;
    for (std::size_t i = 0; i < offers.size() && i < 10; ++i) {
        const auto& offer = offers[i];
        const auto role = static_cast<CrewRole>(offer.member.role);
        const float y = TableTop + i * TableRow;
        const auto fee = session.hireFee(offer);
        const auto wage = yearlyWage(offer.member, "Fighter");
        const glm::vec4 bounds{0.04f, y, 0.46f, TableRow - 0.005f};
        row(bounds, m_row == i, [i, this](ConquestSession&) { m_row = i; });
        const glm::vec3 color = offer.rescued ? Positive : White;
        text(crewName(offer.member.seed), {columns[0], y + 0.014f}, 0.015f, color, 0.14f);
        text(roleName(role), {columns[1], y + 0.014f}, 0.014f, color, 0.11f);
        text(fee ? credits(fee) : "FREE", {columns[2], y + 0.014f}, 0.014f, Accent, 0.075f);
        text(credits(wage), {columns[3], y + 0.014f}, 0.014f, Warn, 0.075f);
        button({0.44f, y + 0.006f, 0.055f, TableRow - 0.017f}, "HIRE", session.canAfford(fee), [i](ConquestSession& s) { s.hire(i); });
        if (m_pointer.x >= bounds.x && m_pointer.x <= bounds.x + bounds.z && m_pointer.y >= y && m_pointer.y <= y + bounds.w)
            tip = [&, offer, role, fee, wage] {
                std::string joins = "WAITS IN THE HOLD (1 CARGO SPACE)";
                for (std::size_t n = 0; n < ships.size(); ++n)
                    if (openStation(ships[n], role)) {
                        joins = "JOINS SHIP " + std::to_string(n + 1) + " (" + hullInfo(ships[n].hull).name + ")";
                        break;
                    }
                const std::string lines[]{
                    crewName(offer.member.seed) + "  " + memberTitle(offer.member) + (offer.rescued ? "  (RESCUED)" : ""),
                    "TERMS: " + std::string(termsName(termsOf(offer.member.seed))),
                    "SIGNING FEE " + credits(fee) + ", WAGE " + credits(wage) + " A YEAR",
                    "THREE YEARS COST " + credits(fee + 3 * wage),
                    joins};
                const float x = std::min(m_pointer.x + 0.02f, 0.62f), top = std::min(m_pointer.y + 0.02f, 0.70f);
                rectangle({x, top, 0.27f, 0.135f}, Panel, 0.97f);
                rectangle({x, top, 0.27f, 0.003f}, Accent);
                for (std::size_t n = 0; n < 5; ++n) text(lines[n], {x + 0.012f, top + 0.012f + n * 0.024f}, n ? 0.0115f : 0.014f, n ? Muted : White, 0.32f);
            };
    }
    if (offers.empty()) text("NOBODY LOOKING FOR WORK", {0.055f, 0.25f}, 0.014f, Muted, 0.3f);

    // Right side: the fleet with its crew, the selected ship's people, then the reserve.
    sidePanel({0.515f, 0.19f, 0.45f, 0.62f}, "YOUR FLEET CREW", false);
    text("A CAPTAIN AND YOUR COMMAND TAKE A SHIP ALONG", {0.70f, 0.198f}, 0.011f, White, 0.26f);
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
        const bool grounded = !hasCaptain(ship);
        text((i == 0 ? "FLAGSHIP  " : "") + shipName(ship), {0.535f, y + 0.012f}, 0.015f, grounded ? Warn : White, 0.25f);
        text(hasPlayer(ship) ? "CREW " + std::to_string(got) + "/" + std::to_string(need) + "  YOU" : "CREW " + std::to_string(got) + "/" + std::to_string(need),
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
        text(crewName(member.seed) + "  " + memberTitle(member) + "  " + wage,
            {0.535f, y + 0.010f}, 0.013f, White, 0.3f);
        button({0.84f, y + 0.004f, 0.11f, 0.028f}, "DISMISS", !isPlayer(member),
            [owner, index](ConquestSession& s) { s.dismiss(owner, index); });
        y += 0.04f;
    };
    const auto& crew = ships[m_ship].crew;
    for (std::size_t c = 0; c < crew.size(); ++c)
        person(crew[c], m_ship, c, credits(yearlyWage(crew[c], hullInfo(ships[m_ship].hull).archetype)) + "/YR");
    for (std::size_t c = 0; c < session.crewReserve().size(); ++c)
        person(session.crewReserve()[c], ships.size(), c, session.crewReserve()[c].fit() ? "WAITING" : "INJURED " + healingTime(session.crewReserve()[c]));
    if (!shown) text("NO CREW ASSIGNED", {0.535f, y + 0.01f}, 0.014f, Muted, 0.4f);
    if (tip) tip();
}

void ConquestStation::drawTuning(ConquestSession&) {
    if (!m_tuning) return;
    using Section = TuningModel::Section;
    const auto number = [](float value, int precision) {
        char buffer[32];
        std::snprintf(buffer, sizeof buffer, "%.*f", precision, value);
        return std::string(buffer);
    };
    const auto section = m_tuning->section();
    const char* sectionNames[]{"GUNS", "ROCKETS", "EFFECTS", "MAP"};
    // The map section is a narrow column with the controls on a second row, so the map shows beside it.
    const bool compact = section == Section::Map;
    for (int i = 0; i < 4; ++i) {
        const glm::vec4 bounds{0.04f + i * 0.078f, 0.195f, 0.075f, 0.04f};
        const auto target = static_cast<Section>(i);
        if (section == target) {
            rectangle(bounds, Accent, 0.95f);
            text(sectionNames[i], {bounds.x + 0.008f, bounds.y + 0.011f}, 0.018f, Panel, bounds.z);
        } else {
            button(bounds, sectionNames[i], true, [this, target](ConquestSession&) { m_tuning->setSection(target); });
        }
    }
    if (compact) {
        button({0.04f, 0.245f, 0.07f, 0.04f}, "PREV", true, [this](ConquestSession&) { m_tuning->step(-1); });
        text(m_tuning->itemName(), {0.12f, 0.254f}, 0.017f, Accent, 0.115f);
        button({0.24f, 0.245f, 0.07f, 0.04f}, "NEXT", true, [this](ConquestSession&) { m_tuning->step(1); });
        button({0.32f, 0.245f, 0.06f, 0.04f}, "SAVE", true, [this](ConquestSession&) { m_tuning->save(); });
        button({0.39f, 0.245f, 0.07f, 0.04f}, "RESET", true, [this](ConquestSession&) { m_tuning->reset(); });
    } else {
        button({0.37f, 0.195f, 0.035f, 0.04f}, "<", true, [this](ConquestSession&) { m_tuning->step(-1); });
        text(m_tuning->itemName(), {0.415f, 0.204f}, 0.018f, Accent, 0.2f);
        button({0.62f, 0.195f, 0.035f, 0.04f}, ">", true, [this](ConquestSession&) { m_tuning->step(1); });
        button({0.70f, 0.195f, 0.12f, 0.04f}, "SAVE", true, [this](ConquestSession&) { m_tuning->save(); });
        button({0.84f, 0.195f, 0.12f, 0.04f}, "RESET", true, [this](ConquestSession&) { m_tuning->reset(); });
    }

    // Dragging a slider follows the pointer until the button is released.
    if (glfwGetMouseButton(glfwGetCurrentContext(), GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS) m_tuning->drag(m_pointer);
    else m_tuning->release();

    const auto menu = m_tuning->configuration();
    const auto layout = m_tuning->layout();
    for (std::size_t i = 0; i < menu.fields.size(); ++i) {
        const auto& field = menu.fields[i];
        const float value = menu.value(i);
        const float y = layout.top + i * layout.step;
        text(field.label, {0.06f, y + 0.01f}, layout.fontHeight,
            static_cast<int>(i) == m_tuning->field() ? Accent : Muted, layout.labelWidth);
        rectangle({layout.sliderLeft, y + 0.012f, layout.sliderWidth, 0.016f}, Panel, 0.9f);
        const float fraction = std::clamp((value - field.minimum) / (field.maximum - field.minimum), 0.0f, 1.0f);
        rectangle({layout.sliderLeft, y + 0.012f, layout.sliderWidth * fraction, 0.016f}, Accent * 0.55f);
        rectangle({layout.sliderLeft + (layout.sliderWidth - 0.004f) * fraction, y + 0.007f, 0.004f, 0.026f}, Accent);
        text(number(value, field.integer ? 0 : 2), {layout.valueLeft, y + 0.01f}, layout.fontHeight + 0.002f, White,
            layout.valueWidth);
    }
    if (section == Section::Effects) {
        rectangle({0.64f, 0.30f, 0.28f, 0.39f}, Panel, 0.55f);
        text("LIVE PREVIEW", {0.66f, 0.31f}, 0.016f, Accent, 0.24f);
        text("SHIELDS: IDLE / HIT / BREAK / RECHARGE", {0.65f, 0.67f}, 0.009f, Muted, 0.27f);
        button({0.65f, 0.69f, 0.27f, 0.035f}, "HULL SHIELD", true,
            [this](ConquestSession&) { m_tuning->selectEffectGroup(CombatEffectSettings::HullShield); });
        button({0.65f, 0.73f, 0.27f, 0.035f}, "SPHERICAL SHIELD", true,
            [this](ConquestSession&) { m_tuning->selectEffectGroup(CombatEffectSettings::SphereShield); });
        button({0.65f, 0.77f, 0.27f, 0.035f}, "GLOBAL / SHAKE / BUDGET", true,
            [this](ConquestSession&) { m_tuning->selectEffectGroup(CombatEffectSettings::Global); });
        button({0.65f, 0.81f, 0.27f, 0.035f}, "IMPACT PHYSICS (HIT PUSH)", true,
            [this](ConquestSession&) { m_tuning->selectEffectGroup(CombatEffectSettings::Impact); });
    } else if (m_tuning->splash()) {
        const auto find = [&](const char* label, float fallback) {
            for (std::size_t i = 0; i < menu.fields.size(); ++i)
                if (menu.fields[i].label == label) return menu.value(i);
            return fallback;
        };
        const float radius = find(section == Section::Rockets ? "BLAST RADIUS" : "SPLASH RADIUS", 0);
        const float cone = find("PROPAGATION DEGREES", 360), carry = find("PENETRATION", 1);
        const float total = find("CENTER DAMAGE", 0) * splash::normalization(radius, cone);
        const float depth = splash::estimateDepth(total, radius, cone, carry);
        text("TOTAL " + number(total, 0) + " HP OVER THE BLAST / DEPTH " + number(depth, 1) + " VOXELS OF 50 HP",
            {0.06f, 0.78f}, 0.012f, Accent, 0.83f);
    }
    if (compact) {
        text("EFFECTS CHANGE LIVE ON THE MAP BEHIND THIS PANEL", {0.06f, 0.775f}, 0.0105f, Accent, 0.39f);
        text("Q-R GROUP / ARROWS SELECT AND FINE ADJUST / DRAG SLIDERS", {0.06f, 0.81f}, 0.0105f, Muted, 0.39f);
        text(m_tuning->status(), {0.06f, 0.845f}, 0.0105f, Muted, 0.39f);
        return;
    }
    text("Q-R GUN, ROCKET OR GROUP / ARROWS SELECT AND FINE ADJUST / DRAG SLIDERS / LIVE CHANGES, EXPLICIT SAVE",
        {0.06f, 0.81f}, 0.012f, Muted, 0.83f);
    text(m_tuning->status(), {0.06f, 0.845f}, 0.012f, Muted, 0.87f);
}

void ConquestStation::draw(ConquestSession& session) {
    m_painter.draw([&] { drawStation(session); });
}

void ConquestStation::drawStation(ConquestSession& session) {
    double cursorX = 0, cursorY = 0;
    int w = 1, h = 1;
    glfwGetCursorPos(glfwGetCurrentContext(), &cursorX, &cursorY);
    glfwGetWindowSize(glfwGetCurrentContext(), &w, &h);
    m_pointer = {cursorX / std::max(w, 1), cursorY / std::max(h, 1)};
    m_hits.clear();
    if (session.tab() != Tab::Market) m_pending.clear();
    if (session.tab() != Tab::Jobs) m_abandon = 0;
    // A slider follows the pointer while the button is held.
    if (m_dragKey) {
        if (glfwGetMouseButton(glfwGetCurrentContext(), GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS)
            m_assign[*m_dragKey] = static_cast<unsigned>(std::lround(
                std::clamp((m_pointer.x - m_dragBounds.x) / m_dragBounds.z, 0.0f, 1.0f) * m_dragMax));
        else m_dragKey.reset();
    }
    m_row = std::min(m_row, std::max<std::size_t>(rowCount(session), 1) - 1);

    const auto tab = static_cast<std::size_t>(session.tab());
    // Tuning the map's effects leaves the map visible: only a narrow panel on the left covers it.
    const bool seeThrough = session.virtualBase() && session.tab() == Tab::Bar && m_tuning && m_tuning->mapVisible();
    if (seeThrough) {
        rectangle({0, 0, 0.47f, 1}, {0.01f, 0.025f, 0.05f}, 0.82f);
    } else {
        background(session.tab() == Tab::Bar ? 1 : std::min(tab, m_backgrounds.size() - 1));
        // Tinted panels keep the text readable on the busy art.
        rectangle({0, 0, 1, 1}, {0.01f, 0.025f, 0.05f}, 0.55f);
        rectangle({0, 0, 1, 0.19f}, {0.01f, 0.025f, 0.05f}, 0.8f);
        rectangle({0.02f, 0.19f, 0.96f, 0.69f}, {0.01f, 0.025f, 0.05f}, 0.72f);
        rectangle({0, 0.89f, 1, 0.11f}, {0.01f, 0.025f, 0.05f}, 0.8f);
    }

    const bool virtualBase = session.virtualBase();
    // The owner's emblem leads the title; a base without one keeps the title at the edge.
    const float left = !virtualBase && m_emblems.draw(m_painter, session.world().node(session.dockedAt())->owner,
        {0.04f + 0.0375f / m_painter.aspect(), 0.0625f}, 0.075f) ? 0.05f + 0.075f / m_painter.aspect() : 0.04f;
    text(virtualBase ? "VIRTUAL BASE" : session.world().node(session.dockedAt())->name, {left, 0.03f}, 0.042f, Accent,
        seeThrough ? 0.3f : 0.5f);
    text(virtualBase ? "PRACTICE RANGE OUTFITTER" : baseTypeName(session.world().node(session.dockedAt())->base),
        {left, 0.082f}, 0.016f, Muted, 0.4f);
    if (seeThrough) {
        // Nothing but the controls: the credits and the footer would cover the map.
    } else if (virtualBase) {
        text("CREDITS UNLIMITED", {0.56f, 0.03f}, 0.022f, White, 0.4f);
        text("EVERYTHING IS FREE IN ALL TIERS", {0.56f, 0.065f}, 0.016f, Muted, 0.4f);
    } else {
        text("CREDITS " + credits(session.credits()), {0.56f, 0.03f}, 0.022f, White, 0.4f);
        text("HOLD " + std::to_string(session.cargoUsed()) + "/" + std::to_string(session.cargoCapacity()) +
            "   SHIPS " + std::to_string(session.ships().size()) + "   COMMAND " + command(session.commandUsed()) + "/" +
            command(session.commandLimit()), {0.56f, 0.065f}, 0.016f, Muted, 0.4f);
        text("YEAR " + std::to_string(session.year() + 1) + " " + std::to_string(static_cast<int>(session.yearProgress() * 100)) +
            "%   WAGES " + credits(session.wageBillPerYear()) + "/YEAR" +
            (session.wageDebt() ? "   OWED " + credits(session.wageDebt()) : ""),
            {0.56f, 0.088f}, 0.014f, session.wageDebt() ? Warn : Muted, 0.4f);
    }
    const auto tabs = visibleTabs(session);
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        const auto target = tabs[i];
        const bool active = target == session.tab();
        const glm::vec4 bounds(0.04f + i * 0.125f, 0.115f, 0.118f, 0.05f);
        rectangle(bounds, active ? Accent : glm::vec3(0.10f, 0.22f, 0.30f), active ? 0.95f : 0.85f);
        text(std::to_string(i + 1) + " " + tabName(session, target), {bounds.x + 0.008f, bounds.y + 0.016f}, 0.018f,
            active ? Panel : White, 0.115f);
        m_hits.push_back({bounds, [target, this](ConquestSession& s) { s.setTab(target); m_row = 0; m_fleetScroll = 0; }, {}});
    }
    button(seeThrough ? glm::vec4(0.33f, 0.03f, 0.12f, 0.045f) : glm::vec4(0.82f, 0.115f, 0.14f, 0.05f),
        virtualBase ? "F3 CLOSE" : "U UNDOCK", true, [](ConquestSession& s) { s.undock(); });

    switch (session.tab()) {
    case Tab::Market: drawMarket(session); break;
    case Tab::Jobs: drawJobs(session); break;
    case Tab::Shipyard: drawShipyard(session); drawStrainBanner(session); break;
    case Tab::Hangar:
    case Tab::Armoury: drawArmoury(session); break;
    case Tab::Bar: drawBar(session); break;
    }

    // What was said on another tab is old news here.
    if (session.tab() != m_shownTab) {
        m_shownTab = session.tab();
        m_staleMessage = session.message();
    }
    if (!seeThrough && session.message() != m_staleMessage) text(session.message(), {0.04f, 0.905f}, 0.018f, White, 0.92f);
    if (!seeThrough) text(session.tab() == Tab::Market ? std::string(virtualBase ? "1-3 TABS   " : "1-5 TABS   ") +
            (virtualBase ? "LEFT/RIGHT FILTER   ENTER CONFIRM   BACKSPACE RESET   WHEEL SCROLLS   F3 CLOSE" :
                "LEFT/RIGHT FILTER   ENTER CONFIRM   BACKSPACE RESET   WHEEL SCROLLS   U UNDOCK") :
        virtualBase ? "1-3 TABS   CLICK MOUNTS AND COLOURED VOXELS   PAGE UP/DOWN OR WHEEL SCROLL LISTS   F3 / U CLOSE" :
        "1-5 TABS   UP/DOWN SELECT   ENTER ACCEPT / BUY / HIRE   S SELL SHIP (ARMOURY)   U UNDOCK   PAGE UP/DOWN SCROLL LISTS",
        {0.04f, 0.945f}, 0.013f, Muted, 0.92f);
}

bool ConquestStation::key(int key, ConquestSession& session) {
    m_staleMessage.clear();
    const auto tabs = visibleTabs(session);
    const auto tabCount = static_cast<int>(tabs.size());
    const bool tuning = session.virtualBase() && session.tab() == Tab::Bar && m_tuning;
    if (key >= GLFW_KEY_1 && key < GLFW_KEY_1 + tabCount) {
        session.setTab(tabs[static_cast<std::size_t>(key - GLFW_KEY_1)]);
        m_row = 0;
        return true;
    }
    if (tuning && m_tuning->key(key)) return true;
    const auto count = rowCount(session);
    auto& selected = session.tab() == Tab::Hangar ? m_ship : m_row;
    switch (key) {
    case GLFW_KEY_TAB: {
        const auto current = std::find(tabs.begin(), tabs.end(), session.tab()) - tabs.begin();
        session.setTab(tabs[static_cast<std::size_t>((current + 1) % tabCount)]);
        m_row = 0;
        return true;
    }
    case GLFW_KEY_PAGE_UP:
    case GLFW_KEY_PAGE_DOWN: {
        const auto step = static_cast<std::size_t>(VisibleRows);
        const auto page = [&](std::size_t& scroll) {
            if (key == GLFW_KEY_PAGE_UP) scroll = scroll > step ? scroll - step : 0;
            else scroll += step;
        };
        if (session.tab() == Tab::Market) for (auto& scroll : m_tradeScroll) page(scroll);
        else page(session.tab() == Tab::Hangar ? m_listScroll : m_fleetScroll);
        return true;
    }
    case GLFW_KEY_UP:
    case GLFW_KEY_DOWN:
        if (key == GLFW_KEY_UP && selected > 0) --selected;
        if (key == GLFW_KEY_DOWN && selected + 1 < count) ++selected;
        return true;
    case GLFW_KEY_LEFT:
    case GLFW_KEY_RIGHT:
        if (session.tab() != Tab::Market) return false;
        {
            const int first = session.virtualBase() ? Weapons : Commodities, last = session.virtualBase() ? Equipment : Pilots;
            setCategory(static_cast<Category>(std::clamp(static_cast<int>(m_category) + (key == GLFW_KEY_LEFT ? -1 : 1), first, last)));
        }
        return true;
    case GLFW_KEY_BACKSPACE:
        if (session.tab() != Tab::Market) return false;
        m_pending.clear();
        return true;
    case GLFW_KEY_N:
        if (session.tab() != Tab::Bar || session.virtualBase()) return false;
        m_barView = (m_barView + 1) % 4;
        return true;
    case GLFW_KEY_U: session.undock(); return true;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_SPACE:
        if (session.tab() == Tab::Market) confirmTrade(session);
        else if (session.tab() == Tab::Shipyard) {
            const auto forSale = session.shipsForSale();
            if (m_row < forSale.size()) session.buyShip(forSale[m_row]);
        }
        else if (session.tab() == Tab::Bar && !session.virtualBase()) session.hire(m_row);
        else if (session.tab() == Tab::Jobs) {
            std::size_t index = 0;
            for (const auto& job : session.jobs()) {
                if (job.offeredAt != session.dockedAt() || job.accepted) continue;
                if (index++ == m_row) { session.acceptJob(job.id); break; }
            }
        }
        return true;
    case GLFW_KEY_S:
        if (!session.virtualBase() && session.tab() == Tab::Hangar) session.sellShip(m_ship);
        return true;
    default: return false;
    }
}

void ConquestStation::scroll(double offset) {
    // The side of the trade screen under the pointer scrolls; the other lists share one offset.
    auto& trade = m_tradeScroll[m_pointer.x < 0.5f ? 0 : 1];
    if (offset > 0) {
        if (trade > 0) --trade;
        if (m_listScroll > 0) --m_listScroll;
    } else if (offset < 0) {
        ++trade;
        ++m_listScroll;
    }
}

bool ConquestStation::mouse(int button, int action, glm::vec2 pointer, ConquestSession& session) {
    const bool tuning = session.virtualBase() && session.tab() == Tab::Bar && m_tuning;
    if (tuning && button == GLFW_MOUSE_BUTTON_LEFT) {
        if (action == GLFW_RELEASE) m_tuning->release();
        else if (action == GLFW_PRESS && m_tuning->configuration().rowAt(m_tuning->layout(), pointer) >= 0) {
            m_tuning->press(pointer);
            return true;
        }
    }
    if (action != GLFW_PRESS) return true;
    m_staleMessage.clear();
    const bool secondary = button == GLFW_MOUSE_BUTTON_RIGHT;
    if (button != GLFW_MOUSE_BUTTON_LEFT && !secondary) return true;
    // Later hits sit on top of earlier ones.
    for (auto it = m_hits.rbegin(); it != m_hits.rend(); ++it) {
        const auto& b = it->bounds;
        if (pointer.x < b.x || pointer.x > b.x + b.z || pointer.y < b.y || pointer.y > b.y + b.w) continue;
        if (secondary ? it->secondary : it->primary) (secondary ? it->secondary : it->primary)(session);
        return true;
    }
    // The coloured voxels of the armoury ship, the frontmost first.
    if (!secondary && session.tab() == Tab::Hangar) {
        for (auto it = m_shipPoints.rbegin(); it != m_shipPoints.rend(); ++it) {
            const auto& b = it->bounds;
            if (pointer.x < b.x || pointer.x > b.x + b.z || pointer.y < b.y || pointer.y > b.y + b.w) continue;
            m_slot = it->slot;
            m_assign.clear();
            m_listScroll = 0;
            break;
        }
    }
    return true;
}

}
