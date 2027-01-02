#include "conquestsession.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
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
    // Whoever is at a station when it is destroyed is injured with this chance, otherwise dead.
    constexpr unsigned CrewSurvivalPercent = 60;
}

std::uint32_t ConquestSession::wageBillPerYear() const {
    std::uint32_t total = 0;
    for (const auto& ship : m_ships) total += wageBill(ship);
    for (const auto& member : m_reserve) total += yearlyWage(member, "");
    return total;
}

std::size_t ConquestSession::openPlace(std::uint8_t role) const {
    // The captain's place on the flagship is kept for a player who is aboard no ship.
    const bool waiting = std::any_of(m_reserve.begin(), m_reserve.end(), [](const CrewMember& member) { return isPlayer(member); });
    for (std::size_t i = 0; i < m_ships.size(); ++i)
        if (!(waiting && role == 0 && i == 0) && openStation(m_ships[i], static_cast<CrewRole>(role))) return i;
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
            while (const auto station = openStation(ship, static_cast<CrewRole>(role))) {
                const auto found = std::find_if(m_reserve.begin(), m_reserve.end(),
                    [role](const CrewMember& member) { return member.role == role && member.fit(); });
                if (found == m_reserve.end()) break;
                board(ship, *found, *station);
                m_reserve.erase(found);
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
    if (found != m_reserve.end()) m_reserve.erase(found);
    std::size_t place = 0;
    while (place < m_ships.size() && hasCaptain(m_ships[place])) ++place;
    if (place == m_ships.size()) {
        // Every captain's place is taken: the player takes over the flagship from its captain.
        place = 0;
        auto& crew = m_ships.front().crew;
        const auto taken = std::find_if(crew.begin(), crew.end(), [](const CrewMember& member) { return member.role == 0; });
        m_reserve.push_back(*taken);
        m_reserve.back().station = NoStation;
        crew.erase(taken);
    }
    board(m_ships[place], player, 0);
    std::rotate(m_ships.begin(), m_ships.begin() + static_cast<std::ptrdiff_t>(place), m_ships.begin() + static_cast<std::ptrdiff_t>(place) + 1);
}

std::string ConquestSession::Casualties::text() const {
    if (!dead && !injured) return "";
    if (!injured) return " " + std::to_string(dead) + " CREW DEAD.";
    return dead ? " " + std::to_string(dead) + " CREW DEAD, " + std::to_string(injured) + " INJURED."
                : " " + std::to_string(injured) + " CREW INJURED.";
}

bool ConquestSession::wound(CrewMember member, Casualties& casualties) {
    if (!isPlayer(member)) {
        if (m_random() % 100 >= CrewSurvivalPercent) {
            ++casualties.dead;
            return false;
        }
        ++casualties.injured;
        member.injury = InjurySeconds;
    }
    member.station = NoStation;
    m_reserve.push_back(member);
    return true;
}

void ConquestSession::loseStations(OwnedShip& ship, std::uint32_t stations, Casualties& casualties) {
    for (std::size_t station = 0; station < stationCount(hullInfo(ship.hull).archetype); ++station) {
        if (!(stations >> station & 1u)) continue;
        ship.stationsLost |= 1u << station;
        const auto at = std::find_if(ship.crew.begin(), ship.crew.end(), [&](const CrewMember& member) { return member.station == station; });
        if (at == ship.crew.end() || isPlayer(*at)) continue;
        const auto member = *at;
        ship.crew.erase(at);
        if (wound(member, casualties)) ship.held.push_back({static_cast<std::uint8_t>(station), member.seed});
    }
}

ConquestSession::Casualties ConquestSession::settleFleet(const FleetReport& report, const std::vector<std::size_t>& fielded,
        const std::vector<std::size_t>& lost, bool won) {
    Casualties casualties;
    std::map<std::size_t, std::uint32_t> wrecked;
    for (std::size_t i = 0; i < fielded.size(); ++i) {
        auto& ship = m_ships[fielded[i]];
        if (i < report.rockets.size()) ship.rocketStock = report.rockets[i];
        if (i >= report.stationsLost.size()) continue;
        if (std::find(lost.begin(), lost.end(), fielded[i]) != lost.end()) wrecked[fielded[i]] = report.stationsLost[i];
        else loseStations(ship, report.stationsLost[i], casualties);
    }
    loseShips(lost, wrecked, won, casualties);
    return casualties;
}

ConquestSession::Casualties ConquestSession::settleFleet(const std::vector<float>& health, const std::vector<std::size_t>& fielded,
        std::vector<std::size_t>& lost, bool won) {
    // A beaten ship has lost about this share of its voxels (gameplay.defeatVoxelLoss).
    constexpr float WreckedShare = 0.7f;
    FleetReport report;
    for (std::size_t i = 0; i < fielded.size() && i < health.size(); ++i) {
        report.alive.push_back(health[i] > 0);
        report.stationsLost.push_back(0);
        if (health[i] <= 0) lost.push_back(fielded[i]);
        const auto chance = static_cast<unsigned>(1000 * WreckedShare * std::clamp(1.0f - health[i], 0.0f, 1.0f));
        for (std::size_t station = 0; chance && station < stationCount(hullInfo(m_ships[fielded[i]].hull).archetype); ++station)
            if (m_random() % 1000 < chance) report.stationsLost.back() |= 1u << station;
    }
    return settleFleet(report, fielded, lost, won);
}

unsigned ConquestSession::returnCrew() {
    unsigned returned = 0;
    for (auto& ship : m_ships) {
        const auto held = ship.held;
        for (const auto& place : held) {
            const auto found = std::find_if(m_reserve.begin(), m_reserve.end(), [&](const CrewMember& member) { return member.seed == place.seed; });
            if (found == m_reserve.end()) {
                // They were dismissed or serve elsewhere.
                ship.held.erase(std::find_if(ship.held.begin(), ship.held.end(), [&](const auto& other) { return other.station == place.station; }));
            } else if (found->fit() && !stationLost(ship, place.station)) {
                board(ship, *found, place.station);
                m_reserve.erase(found);
                ++returned;
            }
        }
    }
    if (returned) syncStrength();
    return returned;
}

void ConquestSession::heal(float seconds) {
    for (auto& member : m_reserve) member.injury = std::max(0.0f, member.injury - seconds);
    if (!fighting()) returnCrew();
}

void ConquestSession::loseShips(std::vector<std::size_t> lost, const std::map<std::size_t, std::uint32_t>& stations, bool won,
        Casualties& casualties) {
    std::sort(lost.begin(), lost.end(), std::greater<std::size_t>());
    lost.erase(std::unique(lost.begin(), lost.end()), lost.end());
    for (const auto index : lost) {
        if (index >= m_ships.size()) continue;
        const auto known = stations.find(index);
        const std::uint32_t destroyed = won && known != stations.end() ? known->second : ~0u;
        for (auto member : m_ships[index].crew) {
            if (destroyed >> member.station & 1u) {
                wound(member, casualties);
                continue;
            }
            member.station = NoStation;
            m_reserve.push_back(member);
        }
        m_ships.erase(m_ships.begin() + static_cast<std::ptrdiff_t>(index));
    }
    autoCrew();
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
        const auto seed = static_cast<std::uint32_t>((random() & 0x7fffffffu) | 1u);
        // The first place is always a captain, so a new ship can always be crewed.
        std::size_t role = 0;
        if (slot > 0) {
            unsigned roll = random() % total;
            while (roll >= weights[role]) roll -= weights[role++];
        }
        const auto member = recruit(static_cast<CrewRole>(role), seed);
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
    if (place < m_ships.size()) board(m_ships[place], offer.member, *openStation(m_ships[place], static_cast<CrewRole>(offer.member.role)));
    else m_reserve.push_back(offer.member);
    if (offer.rescued) m_rescued.erase(std::find(m_rescued.begin(), m_rescued.end(), offer.member));
    else m_hired.push_back(offer.member.seed);
    syncStrength();
    refreshOffers();
    m_message = "HIRED " + crewName(offer.member.seed) + " AS " + memberTitle(offer.member) +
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
    returnCrew();
    syncStrength();
    m_message = name + " LEFT YOUR SERVICE";
    return true;
}

bool ConquestSession::assignCrew(std::size_t ship, std::size_t reserveIndex, std::size_t station) {
    if (m_mode != Mode::Docked || ship >= m_ships.size() || reserveIndex >= m_reserve.size()) return false;
    const auto member = m_reserve[reserveIndex];
    const auto role = static_cast<CrewRole>(std::min<std::size_t>(member.role, CrewRoleCount - 1));
    const std::string archetype = hullInfo(m_ships[ship].hull).archetype;
    if (!member.fit()) return fail((crewName(member.seed) + " IS STILL INJURED").c_str());
    if (station == NoStation) {
        const auto open = openStation(m_ships[ship], role);
        if (!open) return fail(("NO OPEN PLACE FOR A " + std::string(roleName(role)) + " ON THIS SHIP").c_str());
        station = *open;
    }
    if (station >= stationCount(archetype) || stationRole(archetype, station) != role)
        return fail(("THIS IS NO STATION FOR A " + std::string(roleName(role))).c_str());
    if (stationLost(m_ships[ship], station)) return fail("THIS STATION IS DESTROYED");
    const auto* before = memberAt(m_ships[ship], station);
    // The player takes no space in the hold, so the one who leaves for them needs a free one.
    if (before && isPlayer(member) && cargoFree() < CargoScale) return fail("NO CARGO SPACE FOR THE CREW: FREE A SPACE FIRST");
    m_reserve.erase(m_reserve.begin() + static_cast<std::ptrdiff_t>(reserveIndex));
    if (before) {
        m_reserve.push_back(*before);
        m_reserve.back().station = NoStation;
        m_ships[ship].crew.erase(m_ships[ship].crew.begin() + (before - m_ships[ship].crew.data()));
    }
    board(m_ships[ship], member, station);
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
    m_reserve.back().station = NoStation;
    syncStrength();
    m_message = crewName(member.seed) + (isPlayer(member) ? " LEFT THE SHIP" : " MOVED INTO THE HOLD");
    return true;
}

bool ConquestSession::flyShip(std::size_t ship) {
    if (m_mode != Mode::Docked || ship >= m_ships.size()) return false;
    if (hasPlayer(m_ships[ship])) return fail("YOU FLY THIS SHIP ALREADY");
    if (stationLost(m_ships[ship], 0)) return fail("THE COMMAND STATION OF THIS SHIP IS DESTROYED");
    const auto isYou = [](const CrewMember& member) { return isPlayer(member); };
    auto& target = m_ships[ship];
    const auto* captain = memberAt(target, 0);
    auto current = std::find_if(m_ships.begin(), m_ships.end(), [](const OwnedShip& other) { return hasPlayer(other); });
    if (captain && current == m_ships.end() && cargoFree() < CargoScale) return fail("NO CARGO SPACE FOR THE CREW: FREE A SPACE FIRST");
    auto player = playerMember();
    auto& from = current == m_ships.end() ? m_reserve : current->crew;
    if (const auto found = std::find_if(from.begin(), from.end(), isYou); found != from.end()) {
        player = *found;
        from.erase(found);
    }
    if (captain) {
        auto moved = *captain;
        target.crew.erase(target.crew.begin() + (captain - target.crew.data()));
        moved.station = NoStation;
        if (current == m_ships.end()) m_reserve.push_back(moved);
        else board(*current, moved, 0);
    }
    board(target, player, 0);
    std::rotate(m_ships.begin(), m_ships.begin() + static_cast<std::ptrdiff_t>(ship), m_ships.begin() + static_cast<std::ptrdiff_t>(ship) + 1);
    syncStrength();
    m_message = std::string("YOU NOW FLY THE ") + hullInfo(m_ships.front().hull).name;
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
