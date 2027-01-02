#include "conquestworld.h"
#include "conquestworlddetail.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include "conquestbattle.h"

#include <glm/geometric.hpp>


namespace conquest {

using namespace worlddetail;

void ConquestWorld::writeLayout(wire::Writer& out) const {
    std::uint32_t count = 0;
    for (const auto& entry : m_nodes) count += !entry.second.hidden || entry.second.revealed;
    out.put(count);
    for (const auto& entry : m_nodes) {
        const auto& node = entry.second;
        if (node.hidden && !node.revealed) continue;
        out.put(node.id);
        out.put(node.name);
        out.put(static_cast<std::uint8_t>(node.kind));
        out.put(node.owner);
        out.put(node.orbit.parent);
        out.put(node.orbit.radiusX);
        out.put(node.orbit.radiusY);
        out.put(node.orbit.phase);
        out.put(node.orbit.period);
        out.put(node.radius);
        out.put(static_cast<std::uint8_t>(node.biome));
        out.put(node.extent);
        out.put(node.look);
        out.put(node.trades);
        out.put(node.hidden);
        out.put(static_cast<std::uint8_t>(node.base));
    }
}

void ConquestWorld::readLayout(wire::Reader& in) {
    m_nodes.clear();
    m_fleets.clear();
    m_combats.clear();
    const auto count = in.get<std::uint32_t>();
    for (std::uint32_t i = 0; i < count; ++i) {
        Node node;
        node.id = in.get<NodeId>();
        node.name = in.getString();
        node.kind = static_cast<NodeKind>(in.get<std::uint8_t>());
        node.owner = in.get<FactionId>();
        node.orbit.parent = in.get<NodeId>();
        node.orbit.radiusX = in.get<float>();
        node.orbit.radiusY = in.get<float>();
        node.orbit.phase = in.get<float>();
        node.orbit.period = in.get<float>();
        node.radius = in.get<float>();
        node.biome = static_cast<BiomeType>(std::min<std::uint8_t>(in.get<std::uint8_t>(), BiomeTypeCount - 1));
        node.extent = in.get<float>();
        node.look = in.get<std::uint8_t>();
        node.trades = in.getBool();
        node.hidden = in.getBool();
        node.base = static_cast<BaseType>(std::min<std::uint8_t>(in.get<std::uint8_t>(), BaseTypeCount - 1));
        node.revealed = node.hidden;
        m_nextNode = std::max(m_nextNode, node.id + 1);
        m_nodes[node.id] = std::move(node);
    }
    updateNodes();
}

void ConquestWorld::writeState(wire::Writer& out, PlayerKey player) const {
    out.put(m_time);
    out.put(m_tick);
    const auto visible = [&](const Fleet& fleet) {
        const auto found = m_nodes.find(fleet.at);
        return fleet.moving || found == m_nodes.end() || !found->second.hidden || found->second.revealed;
    };
    std::uint32_t count = 0;
    for (const auto& entry : m_fleets) count += visible(entry.second);
    out.put(count);
    for (const auto& entry : m_fleets) {
        const auto& fleet = entry.second;
        if (!visible(fleet)) continue;
        out.put(fleet.id);
        out.put(fleet.faction);
        out.put(static_cast<std::uint8_t>(fleet.ships.size()));
        for (const auto& ship : fleet.ships) {
            out.put(ship.hull);
            out.put(packFit(ship));
            out.put(ship.health);
        }
        out.put(fleet.position);
        out.put(fleet.heading);
        out.put(fleet.speed);
        out.put(fleet.current);
        out.put(fleet.at);
        out.put(fleet.offset);
        out.put(fleet.moving);
        out.put(fleet.follow);
        out.put(fleet.destination);
        out.put(static_cast<std::uint8_t>(fleet.state));
        out.put(fleet.grace);
        out.put(fleet.dockProgress);
        out.put(fleet.docked);
        out.put(fleet.chase);
        out.put(fleet.roaming);
        out.put(static_cast<std::uint8_t>(fleet.mission));
        out.put(fleet.missionTarget);
        out.put(static_cast<std::uint8_t>(fleet.cargoGood));
        out.put(fleet.cargo);
        out.put(fleet.notoriety);
        out.put(fleet.engagement);
        out.put(fleet.ward);
        out.put(fleet.player == player);
    }
    out.put(static_cast<std::uint32_t>(m_combats.size()));
    for (const auto& combat : m_combats) {
        out.put(combat.id);
        out.put(combat.node);
        out.put(combat.first);
        out.put(combat.second);
        out.put(combat.remainingSeconds);
    }
    std::uint32_t shown = 0;
    for (const auto& entry : m_nodes) shown += !entry.second.hidden || entry.second.revealed;
    out.put(shown);
    for (const auto& entry : m_nodes) {
        if (entry.second.hidden && !entry.second.revealed) continue;
        out.put(entry.first);
        out.put(entry.second.owner);
        out.put(entry.second.heat);
        out.put(entry.second.looted);
        out.put(entry.second.holder);
        out.put(entry.second.formerOwner);
        out.put(entry.second.pressure);
        out.put(entry.second.blockaded);
        out.put(entry.second.routeHealth);
    }
    out.put(static_cast<std::uint8_t>(m_news.size()));
    for (const auto& item : m_news) {
        out.put(item.time);
        out.put(item.text);
    }
    out.put(static_cast<std::uint8_t>(m_economyNews.size()));
    for (const auto& item : m_economyNews) {
        out.put(item.time);
        out.put(item.node);
        out.put(item.text);
    }
    const auto majors = majorFactions();
    out.put(static_cast<std::uint8_t>(majors.size()));
    for (const auto major : majors) {
        out.put(major);
        out.put(standing(player, major));
    }
    out.put(member(player));
    out.put(static_cast<std::uint8_t>(m_treaties.size()));
    for (const auto& entry : m_treaties) {
        out.put(entry.first.first);
        out.put(entry.first.second);
        out.put(static_cast<std::uint8_t>(entry.second));
    }
}

void ConquestWorld::readState(wire::Reader& in, PlayerKey player) {
    m_time = in.get<float>();
    m_tick = in.get<std::uint64_t>();
    m_fleets.clear();
    const auto count = in.get<std::uint32_t>();
    for (std::uint32_t i = 0; i < count; ++i) {
        Fleet fleet;
        fleet.id = in.get<FleetId>();
        fleet.faction = in.get<FactionId>();
        fleet.ships.assign(in.get<std::uint8_t>(), FleetShip());
        for (auto& ship : fleet.ships) {
            ship.hull = in.get<std::uint8_t>();
            unpackFit(in.get<std::uint8_t>(), ship);
            ship.health = in.get<float>();
        }
        fleet.strength = fleetRating(fleet.ships);
        fleet.position = in.getVec2();
        fleet.heading = in.getVec2();
        fleet.speed = in.get<float>();
        fleet.current = in.get<float>();
        fleet.at = in.get<NodeId>();
        fleet.offset = in.getVec2();
        fleet.moving = in.getBool();
        fleet.follow = in.get<NodeId>();
        fleet.destination = in.getVec2();
        fleet.state = static_cast<FleetState>(in.get<std::uint8_t>());
        fleet.grace = in.get<float>();
        fleet.dockProgress = in.get<float>();
        fleet.docked = in.getBool();
        fleet.chase = in.get<FleetId>();
        fleet.roaming = in.getBool();
        fleet.mission = static_cast<Mission>(in.get<std::uint8_t>());
        fleet.missionTarget = in.get<NodeId>();
        fleet.cargoGood = static_cast<Good>(std::min<std::uint8_t>(in.get<std::uint8_t>(), GoodCount - 1));
        fleet.cargo = in.get<unsigned>();
        fleet.notoriety = in.get<float>();
        fleet.engagement = in.get<std::uint32_t>();
        fleet.ward = in.getBool();
        if (in.getBool()) fleet.player = player;
        m_fleets[fleet.id] = fleet;
    }
    m_combats.clear();
    const auto combats = in.get<std::uint32_t>();
    for (std::uint32_t i = 0; i < combats; ++i) {
        PendingCombat combat;
        combat.id = in.get<std::uint32_t>();
        combat.node = in.get<NodeId>();
        combat.first = in.get<FleetId>();
        combat.second = in.get<FleetId>();
        combat.remainingSeconds = in.get<float>();
        m_combats.push_back(combat);
    }
    const auto owners = in.get<std::uint32_t>();
    for (std::uint32_t i = 0; i < owners; ++i) {
        const auto id = in.get<NodeId>();
        const auto owner = in.get<FactionId>();
        const auto heat = in.get<float>();
        const auto looted = in.getBool();
        const auto holder = in.get<PlayerKey>();
        const auto former = in.get<FactionId>();
        const auto pressure = in.get<float>();
        const auto blockaded = in.getBool();
        const auto health = in.get<float>();
        if (const auto found = m_nodes.find(id); found != m_nodes.end()) {
            found->second.owner = owner;
            found->second.heat = heat;
            found->second.looted = looted;
            found->second.holder = holder;
            found->second.formerOwner = former;
            found->second.pressure = pressure;
            found->second.blockaded = blockaded;
            found->second.routeHealth = health;
        }
    }
    m_news.clear();
    for (auto count = in.get<std::uint8_t>(); count > 0; --count) {
        NewsItem item;
        item.time = in.get<float>();
        item.text = in.getString();
        m_news.push_back(std::move(item));
    }
    m_economyNews.clear();
    for (auto count = in.get<std::uint8_t>(); count > 0; --count) {
        NewsItem item;
        item.time = in.get<float>();
        item.node = in.get<NodeId>();
        item.text = in.getString();
        m_economyNews.push_back(std::move(item));
    }
    const auto standings = in.get<std::uint8_t>();
    for (unsigned i = 0; i < standings; ++i) {
        const auto faction = in.get<FactionId>();
        m_standing[player][faction] = in.get<float>();
    }
    if (const auto side = in.get<FactionId>()) m_member[player] = side; else m_member.erase(player);
    m_treaties.clear();
    for (auto count = in.get<std::uint8_t>(); count > 0; --count) {
        const auto a = in.get<FactionId>(), b = in.get<FactionId>();
        m_treaties[{a, b}] = static_cast<Treaty>(std::min<unsigned>(in.get<std::uint8_t>(), 3));
    }
    updateNodes();
}

void ConquestWorld::writeMarket(wire::Writer& out, NodeId node) const {
    const auto found = m_nodes.find(node);
    const bool has = found != m_nodes.end() && found->second.trades;
    out.put(has);
    if (!has) return;
    out.put(node);
    for (const auto value : found->second.market.stock) out.put(value);
    for (const auto value : found->second.market.target) out.put(value);
    out.put(found->second.market.premium);
    out.put(found->second.market.lawful);
    out.put(found->second.readiness);
    out.put(static_cast<std::uint8_t>(found->second.worst));
}

void ConquestWorld::readMarket(wire::Reader& in) {
    if (!in.getBool()) return;
    const auto node = in.get<NodeId>();
    Market market;
    for (auto& value : market.stock) value = in.get<float>();
    for (auto& value : market.target) value = in.get<float>();
    market.premium = in.get<float>();
    market.lawful = in.getBool();
    const auto readiness = in.get<float>();
    const auto worst = static_cast<Good>(std::min<std::uint8_t>(in.get<std::uint8_t>(), GoodCount - 1));
    const auto found = m_nodes.find(node);
    if (found == m_nodes.end()) return;
    found->second.readiness = readiness;
    found->second.worst = worst;
    found->second.trades = true;
    found->second.market = market;
}


}
