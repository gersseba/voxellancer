#include "conquestsession.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <sstream>
#include <stdexcept>

#include "conquestbattle.h"
#include "conquestsessiondetail.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"

namespace conquest {

namespace {
    // Who is looking for work at a bar depends on whose station it is: weights for captain, gunner,
    // engineer, navigator and tactician.
    std::array<unsigned, CrewRoleCount> barWeights(Role role) {
        switch (role) {
        case Role::Police: case Role::Military: return {1, 4, 1, 1, 2};
        case Role::Trader: return {2, 1, 1, 4, 1};
        case Role::Miner: return {1, 1, 4, 2, 1};
        case Role::Raider: case Role::Smuggler: case Role::Enforcer: return {3, 3, 1, 1, 1};
        default: return {2, 2, 2, 2, 1};
        }
    }

    constexpr unsigned BarSlots = 6, BarRotationYears = 2;
    constexpr unsigned CrewSurvivalPercent = 60;
}

std::uint32_t ConquestSession::wageBillPerYear() const {
    std::uint32_t total = 0;
    for (const auto& ship : m_ships) total += wageBill(ship);
    for (const auto& member : m_reserve) total += yearlyWage(member, "");
    return total;
}

void ConquestSession::autoCrew() {
    if (m_ships.empty()) return;
    // The player flies the flagship; a captain on it is free to take another ship.
    auto& flagship = m_ships.front().crew;
    for (auto it = flagship.begin(); it != flagship.end();) {
        if (it->role == static_cast<std::uint8_t>(CrewRole::Captain)) {
            m_reserve.push_back(*it);
            it = flagship.erase(it);
        } else ++it;
    }
    // Captains first, so every ship can leave the hangar before anybody else is placed.
    for (std::size_t role = 0; role < CrewRoleCount; ++role) {
        for (std::size_t i = role == 0 ? 1 : 0; i < m_ships.size(); ++i) {
            auto& ship = m_ships[i];
            if (role != 0 && i > 0 && !hasCaptain(ship)) continue;
            const auto need = crewRequired(hullInfo(ship.hull).archetype)[role];
            auto have = crewCount(ship)[role];
            while (have < need) {
                const auto found = std::find_if(m_reserve.begin(), m_reserve.end(),
                    [role](const CrewMember& member) { return member.role == role; });
                if (found == m_reserve.end()) break;
                ship.crew.push_back(*found);
                m_reserve.erase(found);
                ++have;
            }
        }
    }
}

unsigned ConquestSession::loseShips(std::vector<std::size_t> lost) {
    std::sort(lost.begin(), lost.end(), std::greater<std::size_t>());
    lost.erase(std::unique(lost.begin(), lost.end()), lost.end());
    unsigned dead = 0;
    for (const auto index : lost) {
        if (index >= m_ships.size()) continue;
        for (const auto& member : m_ships[index].crew) {
            if (m_random() % 100 < CrewSurvivalPercent) m_reserve.push_back(member);
            else ++dead;
        }
        m_ships.erase(m_ships.begin() + static_cast<std::ptrdiff_t>(index));
    }
    autoCrew();
    return dead;
}

void ConquestSession::refreshOffers() {
    m_offers.clear();
    const auto* node = m_mode == Mode::Docked ? m_world.node(m_dock) : nullptr;
    if (!node) return;
    const auto epoch = year() / BarRotationYears;
    if (epoch != m_hiredEpoch) {
        m_hired.clear();
        m_hiredEpoch = epoch;
    }
    const auto weights = barWeights(factionRole(ruler(*node)));
    const unsigned total = weights[0] + weights[1] + weights[2] + weights[3] + weights[4];
    std::mt19937 random(m_seed * 2654435761u + m_generation * 97u + m_dock * 40503u + epoch * 1299709u);
    for (unsigned slot = 0; slot < BarSlots; ++slot) {
        CrewMember member;
        member.seed = (random() & 0x7fffffffu) | 1u;
        // The first place is always a captain, so a new ship can always be crewed.
        std::size_t role = 0;
        if (slot > 0) {
            unsigned roll = random() % total;
            while (roll >= weights[role]) roll -= weights[role++];
        }
        member.role = static_cast<std::uint8_t>(role);
        if (std::find(m_hired.begin(), m_hired.end(), member.seed) == m_hired.end()) m_offers.push_back({member, false});
    }
    for (const auto& member : m_rescued) m_offers.push_back({member, true});
}

std::uint32_t ConquestSession::hireFee(const Offer& offer) const {
    if (offer.rescued) return 0;
    return static_cast<std::uint32_t>(std::lround(signingFee(offer.member) * priceFactor(true)));
}

bool ConquestSession::hire(std::size_t offerIndex) {
    if (m_mode != Mode::Docked || offerIndex >= m_offers.size()) return false;
    const auto offer = m_offers[offerIndex];
    if (!pay(hireFee(offer))) return false;
    m_reserve.push_back(offer.member);
    if (offer.rescued) m_rescued.erase(std::find(m_rescued.begin(), m_rescued.end(), offer.member));
    else m_hired.push_back(offer.member.seed);
    autoCrew();
    syncStrength();
    refreshOffers();
    m_message = "HIRED " + crewName(offer.member.seed) + " AS " + roleName(static_cast<CrewRole>(offer.member.role));
    return true;
}

bool ConquestSession::dismiss(std::size_t ship, std::size_t crewIndex) {
    if (m_mode != Mode::Docked || ship > m_ships.size()) return false;
    auto& crew = ship == m_ships.size() ? m_reserve : m_ships[ship].crew;
    if (crewIndex >= crew.size()) return false;
    const auto name = crewName(crew[crewIndex].seed);
    crew.erase(crew.begin() + static_cast<std::ptrdiff_t>(crewIndex));
    // A place that opens up is taken by somebody waiting in the reserve.
    autoCrew();
    syncStrength();
    m_message = name + " LEFT YOUR SERVICE";
    return true;
}

void ConquestSession::payWages() {
    if (!m_debt) return;
    const auto paid = std::min(m_credits, m_debt);
    m_credits -= paid;
    m_debt -= paid;
    m_message += m_debt ? ". WAGES PAID " + std::to_string(paid) + " CR, STILL OWED " + std::to_string(m_debt) + " CR"
                        : ". WAGES PAID: " + std::to_string(paid) + " CR";
}

void ConquestSession::collectIncome() {
    const auto income = m_world.incomeOf(m_player);
    if (!income) return;
    m_credits += income;
    m_message = "YEAR " + std::to_string(m_lastYear) + ": YOUR BASES PAID " + std::to_string(income) + " CR.";
}

void ConquestSession::chargeYear() {
    const auto bill = wageBillPerYear();
    if (!bill) return;
    m_debt += bill;
    m_message = "YEAR " + std::to_string(m_lastYear) + " BEGINS. WAGES DUE: " + std::to_string(m_debt) + " CR, PAID AT THE NEXT DOCK.";
    if (m_debt <= bill * DebtYears) return;
    // Crew that has not been paid for years leave, the best paid first.
    CrewMember* best = nullptr;
    std::uint32_t bestWage = 0;
    std::vector<CrewMember>* from = nullptr;
    const auto consider = [&](std::vector<CrewMember>& crew, const char* archetype) {
        for (auto& member : crew) {
            const auto wage = yearlyWage(member, archetype);
            if (wage >= bestWage) { best = &member; bestWage = wage; from = &crew; }
        }
    };
    for (auto& ship : m_ships) consider(ship.crew, hullInfo(ship.hull).archetype);
    consider(m_reserve, "");
    if (!best) return;
    const auto name = crewName(best->seed);
    from->erase(from->begin() + (best - from->data()));
    autoCrew();
    syncStrength();
    m_message = name + " QUIT: " + std::to_string(m_debt) + " CR OF WAGES ARE OWED.";
}

// The faction whose recruiter sits in the bar here: the ruler of a docked hub, yard, military base or planet.
FactionId ConquestSession::barFaction() const {
    const auto* node = m_dock ? m_world.node(m_dock) : nullptr;
    if (!node) return 0;
    const bool major = node->kind == NodeKind::Planet || node->base == BaseType::Hub || node->base == BaseType::Yard ||
        node->base == BaseType::Military;
    const auto owner = majorFaction(ruler(*node));
    return major && owner && owner != PlayerFaction && owner != faction::Ashen ? owner : 0;
}

bool ConquestSession::canJoinFaction() const {
    const auto owner = barFaction();
    return owner && !membership() && m_world.standing(m_player, owner) >= JoinStanding;
}

bool ConquestSession::joinFaction() {
    if (!canJoinFaction()) return false;
    const auto owner = barFaction();
    m_world.joinFaction(m_player, owner);
    m_message = "YOU JOINED THE " + std::string(factionName(owner)) + ".";
    return true;
}

bool ConquestSession::leaveFaction() {
    const auto side = membership();
    if (!side) return false;
    m_message = "YOU LEFT THE " + std::string(factionName(side)) + ".";
    m_world.leaveFaction(m_player);
    return true;
}

}
