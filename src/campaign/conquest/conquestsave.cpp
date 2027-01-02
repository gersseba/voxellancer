// Saving and loading the world for the save file of a conquest campaign.
#include "conquestworld.h"

#include <algorithm>
#include <sstream>

namespace conquest {

namespace {
    template <class Map> void putPairs(wire::Writer& out, const Map& map) {
        out.put(static_cast<std::uint32_t>(map.size()));
        for (const auto& entry : map) {
            out.put(entry.first.first);
            out.put(entry.first.second);
            out.put(entry.second);
        }
    }
}

void ConquestWorld::save(wire::Writer& out) const {
    out.put(m_time);
    out.put(m_tick);
    out.put(m_patrolTimer);
    out.put(m_strategyTimer);
    out.put(m_marketTimer);
    out.put(m_nextOperation);
    out.put(m_nextFleet);
    out.put(m_nextCombat);
    std::ostringstream random;
    random << m_random;
    out.put(random.str());

    out.put(static_cast<std::uint32_t>(m_nodes.size()));
    for (const auto& entry : m_nodes) {
        const auto& node = entry.second;
        out.put(node.id);
        out.put(node.owner);
        out.put(node.heat);
        out.put(node.defense);
        out.put(node.revealed);
        out.put(node.trades);
        out.put(node.looted);
        out.put(node.holder);
        out.put(node.formerOwner);
        for (const auto value : node.market.stock) out.put(value);
        for (const auto value : node.market.target) out.put(value);
        out.put(node.market.premium);
        out.put(node.market.lawful);
        out.put(node.routeHealth);
        out.put(node.blockadeTime);
        out.put(node.pressure);
        out.put(node.strainedFor);
        out.put(node.readiness);
        out.put(node.blockaded);
        out.put(static_cast<std::uint8_t>(node.worst));
    }

    std::uint32_t fleets = 0;
    for (const auto& entry : m_fleets) fleets += !entry.second.player && !entry.second.ward;
    out.put(fleets);
    for (const auto& entry : m_fleets) {
        const auto& fleet = entry.second;
        if (fleet.player || fleet.ward) continue;
        out.put(fleet.id);
        out.put(fleet.faction);
        out.put(static_cast<std::uint8_t>(fleet.ships.size()));
        for (const auto& ship : fleet.ships) {
            out.put(ship.hull);
            out.put(packFit(ship));
            out.put(ship.health);
        }
        out.put(fleet.strength);
        out.put(fleet.position);
        out.put(fleet.heading);
        out.put(fleet.speed);
        out.put(fleet.at);
        out.put(fleet.offset);
        out.put(fleet.moving);
        out.put(fleet.follow);
        out.put(fleet.destination);
        out.put(fleet.grace);
        out.put(fleet.restTimer);
        out.put(fleet.dockProgress);
        out.put(fleet.docked);
        out.put(fleet.chase);
        out.put(fleet.roaming);
        out.put(fleet.home);
        out.put(fleet.slot);
        out.put(static_cast<std::uint8_t>(fleet.mission));
        out.put(fleet.missionTarget);
        out.put(static_cast<std::uint8_t>(fleet.cargoGood));
        out.put(fleet.cargo);
        out.put(fleet.bound);
        out.put(fleet.notoriety);
    }

    out.put(static_cast<std::uint32_t>(m_slots.size()));
    for (const auto& slot : m_slots) {
        out.put(slot.id);
        out.put(slot.faction);
        out.put(slot.budget);
        out.put(slot.home);
        out.put(slot.count);
    }

    out.put(static_cast<std::uint32_t>(m_treasury.size()));
    for (const auto& entry : m_treasury) {
        out.put(entry.first);
        out.put(entry.second);
    }
    putPairs(out, m_raids);
    out.put(static_cast<std::uint32_t>(m_treaties.size()));
    for (const auto& entry : m_treaties) {
        out.put(entry.first.first);
        out.put(entry.first.second);
        out.put(static_cast<std::uint8_t>(entry.second));
    }
    out.put(static_cast<std::uint32_t>(m_cooldown.size()));
    for (const auto& entry : m_cooldown) {
        out.put(entry.first);
        out.put(entry.second);
    }

    out.put(static_cast<std::uint32_t>(m_operations.size()));
    for (const auto& operation : m_operations) {
        out.put(operation.id);
        out.put(static_cast<std::uint8_t>(operation.kind));
        out.put(operation.attacker);
        out.put(operation.target);
        out.put(static_cast<std::uint8_t>(operation.fleets.size()));
        for (const auto id : operation.fleets) out.put(id);
        out.put(operation.elapsed);
        out.put(operation.arrivedFor);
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

    out.put(static_cast<std::uint32_t>(m_standing.size()));
    for (const auto& player : m_standing) {
        out.put(player.first);
        out.put(static_cast<std::uint8_t>(player.second.size()));
        for (const auto& entry : player.second) {
            out.put(entry.first);
            out.put(entry.second);
        }
    }
    out.put(static_cast<std::uint32_t>(m_member.size()));
    for (const auto& entry : m_member) {
        out.put(entry.first);
        out.put(entry.second);
    }
}

bool ConquestWorld::load(wire::Reader& in) {
    try {
        m_time = in.get<float>();
        m_tick = in.get<std::uint64_t>();
        m_patrolTimer = in.get<float>();
        m_strategyTimer = in.get<float>();
        m_marketTimer = in.get<float>();
        m_nextOperation = in.get<std::uint32_t>();
        m_nextFleet = in.get<FleetId>();
        m_nextCombat = in.get<std::uint32_t>();
        std::istringstream random(in.getString());
        random >> m_random;
        if (random.fail()) return false;

        if (in.get<std::uint32_t>() != m_nodes.size()) return false;
        for (std::size_t i = 0; i < m_nodes.size(); ++i) {
            const auto found = m_nodes.find(in.get<NodeId>());
            if (found == m_nodes.end()) return false;
            auto& node = found->second;
            node.owner = in.get<FactionId>();
            node.heat = in.get<float>();
            node.defense = in.get<float>();
            node.revealed = in.getBool();
            node.trades = in.getBool();
            node.looted = in.getBool();
            node.holder = in.get<PlayerKey>();
            node.formerOwner = in.get<FactionId>();
            for (auto& value : node.market.stock) value = in.get<float>();
            for (auto& value : node.market.target) value = in.get<float>();
            node.market.premium = in.get<float>();
            node.market.lawful = in.getBool();
            node.routeHealth = in.get<float>();
            node.blockadeTime = in.get<float>();
            node.pressure = in.get<float>();
            node.strainedFor = in.get<float>();
            node.readiness = in.get<float>();
            node.blockaded = in.getBool();
            node.worst = static_cast<Good>(std::min<std::uint8_t>(in.get<std::uint8_t>(), GoodCount - 1));
        }

        const auto known = [&](NodeId id) { return id == 0 || m_nodes.count(id) > 0; };
        for (auto it = m_fleets.begin(); it != m_fleets.end();)
            it = it->second.player ? std::next(it) : m_fleets.erase(it);
        m_combats.clear();
        const auto fleets = in.get<std::uint32_t>();
        for (std::uint32_t i = 0; i < fleets; ++i) {
            Fleet fleet;
            fleet.id = in.get<FleetId>();
            fleet.faction = in.get<FactionId>();
            fleet.ships.assign(in.get<std::uint8_t>(), FleetShip());
            for (auto& ship : fleet.ships) {
                ship.hull = in.get<std::uint8_t>();
                unpackFit(in.get<std::uint8_t>(), ship);
                ship.health = in.get<float>();
            }
            fleet.strength = in.get<float>();
            fleet.position = in.getVec2();
            fleet.heading = in.getVec2();
            fleet.speed = in.get<float>();
            fleet.at = in.get<NodeId>();
            fleet.offset = in.getVec2();
            fleet.moving = in.getBool();
            fleet.follow = in.get<NodeId>();
            fleet.destination = in.getVec2();
            fleet.grace = in.get<float>();
            fleet.restTimer = in.get<float>();
            fleet.dockProgress = in.get<float>();
            fleet.docked = in.getBool();
            fleet.chase = in.get<FleetId>();
            fleet.roaming = in.getBool();
            fleet.home = in.get<NodeId>();
            fleet.slot = in.get<std::uint32_t>();
            fleet.mission = static_cast<Mission>(in.get<std::uint8_t>());
            fleet.missionTarget = in.get<NodeId>();
            fleet.cargoGood = static_cast<Good>(std::min<std::uint8_t>(in.get<std::uint8_t>(), GoodCount - 1));
            fleet.cargo = in.get<unsigned>();
            fleet.bound = in.get<NodeId>();
            fleet.notoriety = in.get<float>();
            if (fleet.ships.empty() || !known(fleet.at) || !known(fleet.follow) || !known(fleet.home) ||
                !known(fleet.missionTarget) || m_fleets.count(fleet.id)) return false;
            m_fleets[fleet.id] = std::move(fleet);
        }
        // Fleets that were chasing a player (who has left) just stop.
        for (auto& entry : m_fleets)
            if (!entry.second.player && entry.second.chase && !m_fleets.count(entry.second.chase)) entry.second.chase = 0;

        const auto built = m_slots;
        m_slots.assign(in.get<std::uint32_t>(), PatrolSlot());
        for (auto& slot : m_slots) {
            slot.id = in.get<std::uint32_t>();
            slot.faction = in.get<FactionId>();
            slot.budget = in.get<float>();
            slot.home = in.get<NodeId>();
            slot.count = in.get<unsigned>();
            if (!m_nodes.count(slot.home)) return false;
        }

        m_treasury.clear();
        for (auto count = in.get<std::uint32_t>(); count > 0; --count) {
            const auto id = in.get<FactionId>();
            m_treasury[id] = std::clamp(in.get<float>(), 0.0f, MaxTreasury);
        }
        // A campaign from before there were home fleets gets them now.
        for (auto slot : built) {
            if (slot.budget < CapitalFleetBudget || std::any_of(m_slots.begin(), m_slots.end(), [&](const PatrolSlot& other) {
                    return other.home == slot.home && other.budget >= CapitalFleetBudget; })) continue;
            const auto home = m_nodes.find(slot.home);
            if (home == m_nodes.end() || majorFaction(home->second.owner) != majorFaction(slot.faction)) continue;
            slot.id = static_cast<std::uint32_t>(m_slots.size() + 1);
            m_slots.push_back(slot);
            auto ships = composeFleet(slot.faction, slot.budget, m_random, home->second.base);
            m_fleets[addFleet(slot.faction, std::move(ships), slot.home, false)].slot = slot.id;
        }
        m_raids.clear();
        for (auto count = in.get<std::uint32_t>(); count > 0; --count) {
            const auto a = in.get<FactionId>(), b = in.get<FactionId>();
            m_raids[{a, b}] = in.get<unsigned>();
        }
        m_treaties.clear();
        for (auto count = in.get<std::uint32_t>(); count > 0; --count) {
            const auto a = in.get<FactionId>(), b = in.get<FactionId>();
            m_treaties[{a, b}] = static_cast<Treaty>(std::min<unsigned>(in.get<std::uint8_t>(), 3));
        }
        m_cooldown.clear();
        for (auto count = in.get<std::uint32_t>(); count > 0; --count) {
            const auto id = in.get<FactionId>();
            m_cooldown[id] = in.get<float>();
        }

        m_operations.clear();
        for (auto count = in.get<std::uint32_t>(); count > 0; --count) {
            Operation operation;
            operation.id = in.get<std::uint32_t>();
            operation.kind = static_cast<Mission>(in.get<std::uint8_t>());
            operation.attacker = in.get<FactionId>();
            operation.target = in.get<NodeId>();
            if (!m_nodes.count(operation.target)) return false;
            for (auto ships = in.get<std::uint8_t>(); ships > 0; --ships) operation.fleets.push_back(in.get<FleetId>());
            operation.elapsed = in.get<float>();
            operation.arrivedFor = in.get<float>();
            m_operations.push_back(std::move(operation));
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

        m_standing.clear();
        for (auto players = in.get<std::uint32_t>(); players > 0; --players) {
            const auto player = in.get<PlayerKey>();
            for (auto count = in.get<std::uint8_t>(); count > 0; --count) {
                const auto faction = in.get<FactionId>();
                m_standing[player][faction] = std::clamp(in.get<float>(), -MaxStanding, MaxStanding);
            }
        }
        m_member.clear();
        for (auto count = in.get<std::uint32_t>(); count > 0; --count) {
            const auto player = in.get<PlayerKey>();
            m_member[player] = in.get<FactionId>();
        }
        updateNodes();
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

}
