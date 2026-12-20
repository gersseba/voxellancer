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

std::size_t ConquestSession::openPlace(std::uint8_t role) const {
    for (std::size_t i = 0; i < m_ships.size(); ++i)
        if (crewCount(m_ships[i])[role] < crewRequired(hullInfo(m_ships[i].hull).archetype)[role]) return i;
    return m_ships.size();
}

unsigned ConquestSession::crewInHold() const {
    return static_cast<unsigned>(std::count_if(m_reserve.begin(), m_reserve.end(), [](const CrewMember& member) { return !isPlayer(member); }));
}

// Keeps the player aboard the flagship and fills places from the hold; used where the fleet changes under
// the player's hands (a lost ship, a crew member who quits). At a station the player assigns crew by hand.
void ConquestSession::autoCrew() {
    if (m_ships.empty()) return;
    ensurePlayer();
    for (std::size_t role = 0; role < CrewRoleCount; ++role) {
        for (std::size_t i = 0; i < m_ships.size(); ++i) {
            auto& ship = m_ships[i];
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

void ConquestSession::ensurePlayer() {
    if (m_ships.empty()) return;
    for (const auto& ship : m_ships)
        if (hasPlayer(ship)) return;
    const auto found = std::find_if(m_reserve.begin(), m_reserve.end(), [](const CrewMember& member) { return isPlayer(member); });
    const auto player = found == m_reserve.end() ? playerMember() : *found;
    const auto captain = static_cast<std::uint8_t>(CrewRole::Captain);
    auto place = openPlace(captain);
    if (place == m_ships.size()) {
        // Every captain's place is taken: the player takes over the flagship from its captain.
        auto& crew = m_ships.front().crew;
        const auto taken = std::find_if(crew.begin(), crew.end(), [](const CrewMember& member) { return member.role == 0; });
        if (taken != crew.end()) { m_reserve.push_back(*taken); crew.erase(taken); }
        place = 0;
    }
    if (found != m_reserve.end()) m_reserve.erase(found);
    m_ships[place].crew.push_back(player);
    std::rotate(m_ships.begin(), m_ships.begin() + static_cast<std::ptrdiff_t>(place), m_ships.begin() + static_cast<std::ptrdiff_t>(place) + 1);
}

unsigned ConquestSession::loseShips(std::vector<std::size_t> lost) {
    std::sort(lost.begin(), lost.end(), std::greater<std::size_t>());
    lost.erase(std::unique(lost.begin(), lost.end()), lost.end());
    unsigned dead = 0;
    for (const auto index : lost) {
        if (index >= m_ships.size()) continue;
        for (const auto& member : m_ships[index].crew) {
            if (isPlayer(member) || m_random() % 100 < CrewSurvivalPercent) m_reserve.push_back(member);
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
    const auto place = openPlace(offer.member.role);
    if (place == m_ships.size() && cargoFree() < CargoScale)
        return fail("NO ROOM: NO FREE PLACE ON ANY SHIP AND NO CARGO SPACE FOR A NEW HIRE");
    if (!pay(hireFee(offer))) return false;
    if (place < m_ships.size()) m_ships[place].crew.push_back(offer.member);
    else m_reserve.push_back(offer.member);
    if (offer.rescued) m_rescued.erase(std::find(m_rescued.begin(), m_rescued.end(), offer.member));
    else m_hired.push_back(offer.member.seed);
    syncStrength();
    refreshOffers();
    m_message = "HIRED " + crewName(offer.member.seed) + " AS " + roleName(static_cast<CrewRole>(offer.member.role)) +
        (place < m_ships.size() ? "" : ": WAITING IN THE HOLD");
    return true;
}

bool ConquestSession::dismiss(std::size_t ship, std::size_t crewIndex) {
    if (m_mode != Mode::Docked || ship > m_ships.size()) return false;
    auto& crew = ship == m_ships.size() ? m_reserve : m_ships[ship].crew;
    if (crewIndex >= crew.size()) return false;
    if (isPlayer(crew[crewIndex])) return fail("YOU CANNOT DISMISS YOURSELF");
    const auto name = crewName(crew[crewIndex].seed);
    crew.erase(crew.begin() + static_cast<std::ptrdiff_t>(crewIndex));
    syncStrength();
    m_message = name + " LEFT YOUR SERVICE";
    return true;
}

bool ConquestSession::assignCrew(std::size_t ship, std::size_t reserveIndex) {
    if (m_mode != Mode::Docked || ship >= m_ships.size() || reserveIndex >= m_reserve.size()) return false;
    const auto member = m_reserve[reserveIndex];
    const auto role = std::min<std::size_t>(member.role, CrewRoleCount - 1);
    if (crewCount(m_ships[ship])[role] >= crewRequired(hullInfo(m_ships[ship].hull).archetype)[role])
        return fail(("NO OPEN PLACE FOR A " + std::string(roleName(static_cast<CrewRole>(role))) + " ON THIS SHIP").c_str());
    m_reserve.erase(m_reserve.begin() + static_cast<std::ptrdiff_t>(reserveIndex));
    m_ships[ship].crew.push_back(member);
    // The ship the player flies leads the fleet.
    if (isPlayer(member))
        std::rotate(m_ships.begin(), m_ships.begin() + static_cast<std::ptrdiff_t>(ship), m_ships.begin() + static_cast<std::ptrdiff_t>(ship) + 1);
    syncStrength();
    m_message = crewName(member.seed) + (isPlayer(member) ? " NOW FLY THE " : " JOINED THE ") + hullInfo(m_ships[isPlayer(member) ? 0 : ship].hull).name;
    return true;
}

bool ConquestSession::unassignCrew(std::size_t ship, std::size_t crewIndex) {
    if (m_mode != Mode::Docked || ship >= m_ships.size() || crewIndex >= m_ships[ship].crew.size()) return false;
    const auto member = m_ships[ship].crew[crewIndex];
    if (!isPlayer(member) && cargoFree() < CargoScale) return fail("NO CARGO SPACE FOR THE CREW: FREE A SPACE FIRST");
    m_ships[ship].crew.erase(m_ships[ship].crew.begin() + static_cast<std::ptrdiff_t>(crewIndex));
    m_reserve.push_back(member);
    syncStrength();
    m_message = crewName(member.seed) + (isPlayer(member) ? " LEFT THE SHIP" : " MOVED INTO THE HOLD");
    return true;
}

std::string ConquestSession::undockProblem() const {
    if (m_virtualBase) return "";
    if (std::none_of(m_ships.begin(), m_ships.end(), [](const OwnedShip& ship) { return hasPlayer(ship); }))
        return "ASSIGN YOURSELF TO A SHIP IN THE ARMOURY";
    for (std::size_t i = 0; i < m_ships.size(); ++i)
        if (!fullyCrewed(m_ships[i]))
            return "SHIP " + std::to_string(i + 1) + " (" + hullInfo(m_ships[i].hull).name + ") NEEDS " + missingCrew(m_ships[i]);
    return "";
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
            if (isPlayer(member)) continue;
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
