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
#include "conquestuniverse.h"
#include "equipment/shieldcatalog.h"
#include "equipment/weaponcatalog.h"

namespace conquest {

namespace {
    constexpr float CombatTimeoutSeconds = 600.0f;
    constexpr float ClaimRenown = 15.0f;   // for taking a base
}

ConquestSession::ConquestSession(std::uint32_t seed):
    m_ownWorld(seed, CombatTimeoutSeconds), m_world(m_ownWorld), m_wrecks(m_ownWrecks), m_seed(seed), m_random(seed) {
    build();
}

ConquestSession::ConquestSession(ReplicaTag):
    m_ownWorld(1, CombatTimeoutSeconds), m_world(m_ownWorld), m_wrecks(m_ownWrecks), m_seed(1), m_random(1) {
}

ConquestSession::ConquestSession(ConquestSession& primary, conquest::PlayerKey player):
    m_ownWorld(1, CombatTimeoutSeconds), m_world(primary.m_world), m_wrecks(primary.m_wrecks), m_seed(primary.m_seed),
    m_player(player), m_shared(true), m_home(primary.m_home), m_generation(primary.m_generation),
    m_random(static_cast<std::uint32_t>(primary.m_seed + player)) {
    primary.m_shared = true;
    m_layoutRevision = primary.m_layoutRevision;
    resetPlayer();
    m_world.addPlayer(m_player, fleetOf(fieldedShips()), m_home);
    resetView();
}

void ConquestSession::resetPlayer() {
    m_mode = Mode::Map;
    m_tab = Tab::Market;
    m_briefing.reset();
    m_dock = 0;
    m_pan = glm::vec2(0);
    m_credits = StartCredits;
    m_renown = 0;
    m_cargo.fill(0);
    m_ships = {newShip(0)};
    m_ships.front().playerOwned = true;
    m_ships.front().crew = {playerMember()};
    m_reserve.clear();
    m_offers.clear();
    m_hired.clear();
    m_rescued.clear();
    m_captives.clear();
    m_debt = m_hiredEpoch = 0;
    m_world.leaveFaction(m_player);
    m_lastYear = yearOf(m_world.time());
    m_loot.clear();
    m_debrief = Debrief();
    m_pace = 1;
    m_alarmed.clear();
    m_jobs.clear();
    m_nextJob = 1;
    m_message.clear();
}

void ConquestSession::recoverFleet() {
    constexpr float RoutedCondition = 0.25f;
    // The ships come home with the unhurt; the stations of the injured wait for them, the dead are gone.
    const auto known = [&](const CrewMember& member) {
        return std::find_if(m_reserve.begin(), m_reserve.end(), [&](const CrewMember& other) { return other.seed == member.seed; });
    };
    m_ships = m_beforeCombat;
    for (auto& ship : m_ships) {
        ship.condition = RoutedCondition;
        const auto crew = std::move(ship.crew);
        ship.crew.clear();
        for (const auto& member : crew) {
            const auto found = known(member);
            if (isPlayer(member)) {
                ship.crew.push_back(member);
                if (found != m_reserve.end()) m_reserve.erase(found);
            } else if (found != m_reserve.end() && found->fit()) {
                ship.crew.push_back(member);
                m_reserve.erase(found);
            } else if (found != m_reserve.end()) {
                ship.held.push_back({member.station, member.seed});
            }
        }
    }
    m_cargo.fill(0);
    m_captives.clear();
    m_loot.clear();
    m_items.clear();
    m_rescued.clear();
    m_world.removePlayer(m_player);
    m_world.addPlayer(m_player, fleetOf(fieldedShips()), m_home);
    syncStrength();
    resetView();
}

void ConquestSession::respawn() {
    m_world.removePlayer(m_player);
    resetPlayer();
    m_world.addPlayer(m_player, fleetOf(fieldedShips()), m_home);
    resetView();
}

void ConquestSession::build() {
    m_world = ConquestWorld(m_seed + m_generation, CombatTimeoutSeconds);
    m_random.seed(m_seed + m_generation);
    resetPlayer();
    m_lastYear = 0;
    m_wrecks.clear();
    const auto home = buildUniverse(m_world, m_generation, m_wrecks);
    m_home = home;
    m_world.addPlayer(m_player, fleetOf(fieldedShips()), home);
    resetView();
    m_message.clear();
    for (const auto& entry : m_world.nodes())
        if (entry.second.trades) refillOffers(entry.first);
    m_message = "CLICK A PLANET TO SET COURSE. D DOCKS. F SHOWS YOUR STANDING.";
    ++m_layoutRevision;
}

bool ConquestSession::fail(const char* reason) {
    m_message = reason;
    return false;
}

bool ConquestSession::pay(std::uint32_t amount) {
    if (m_unlimitedFunds) return true;
    if (m_credits < amount) return fail("NOT ENOUGH CREDITS");
    m_credits -= amount;
    return true;
}

bool ConquestSession::travel(NodeId destination) {
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet) return false;
    const bool ordered = m_world.order(*fleet, destination);
    if (ordered) m_message = "COURSE SET: " + m_world.node(destination)->name;
    return ordered;
}

bool ConquestSession::travelTo(glm::vec2 point) {
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet) return false;
    const bool ordered = m_world.orderTo(*fleet, point);
    if (ordered) m_message = "COURSE SET. CLICK A SYSTEM OR ANY POINT TO CHANGE IT.";
    return ordered;
}

bool ConquestSession::intercept(FleetId target) {
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet || !m_world.orderFleet(*fleet, target)) return false;
    m_message = "CLOSING IN ON THE FLEET";
    return true;
}

bool ConquestSession::joinEngagement(std::uint32_t engagement, bool firstSide) {
    if (m_mode != Mode::Map) return false;
    const auto fleet = playerFleet();
    if (!fleet || !m_world.joinEngagement(*fleet, engagement, firstSide))
        return fail("THAT FIGHT IS NO LONGER HAPPENING");
    advance({});
    return m_mode == Mode::Briefing;
}

bool ConquestSession::attackContact() {
    const auto fleet = playerFleet();
    const auto* target = m_world.fleet(m_contact);
    if (m_mode != Mode::Contact || !fleet || !target) return false;
    if (target->ward) return fail("THIS CONVOY IS UNDER YOUR PROTECTION");
    const auto faction = target->faction;
    const bool wasHostile = m_world.hostileToPlayer(m_player, faction);
    if (!m_world.engage(*fleet, m_contact)) return fail("THAT FLEET CANNOT BE ATTACKED NOW");
    if (!wasHostile) m_world.adjustStanding(m_player, majorFaction(faction), -15.0f);
    m_mode = Mode::Map;
    m_contact = 0;
    return true;
}

float ConquestSession::compliance(float strengthRatio) {
    return std::clamp(0.35f + 0.35f * (strengthRatio - 1.0f), 0.05f, 0.9f);
}

ConquestSession::Demand ConquestSession::demandOf(FleetId id) const {
    Demand demand;
    const auto* target = m_world.fleet(id);
    const auto fleet = playerFleet();
    if (!target || !fleet || target->player || target->ward || target->docked || target->grace > 0 ||
        target->state != FleetState::Idle || !convoyRole(target->faction))
        return demand;
    demand.possible = true;
    unsigned hold = 0;
    std::uint32_t value = 0;
    for (const auto& ship : target->ships) {
        hold += hullInfo(ship.hull).cargo;
        value += shipValue(newShip(ship.hull, ship.loadout));
    }
    // What it carries is the lot it took from its last base (nothing when it left empty-handed).
    demand.good = target->cargoGood;
    demand.cargo = target->cargo;
    demand.ransom = scaleReward(value / 5);
    demand.chance = compliance(m_world.fleet(*fleet)->strength / std::max(target->strength, 0.1f));
    return demand;
}

bool ConquestSession::scanContact() {
    const auto* target = m_world.fleet(m_contact);
    const auto fleet = playerFleet();
    if (m_mode != Mode::Contact || !target || !fleet) return false;
    if (glm::length(m_world.fleet(*fleet)->position - target->position) > ScanRange) return fail("TOO FAR AWAY TO SCAN");
    if (!target->cargo) m_message = "SCAN: THE HOLD IS EMPTY";
    else m_message = std::string("SCAN: ") + std::to_string(target->cargo) + " " + goodInfo(target->cargoGood).name +
        (target->cargoGood == Good::Contraband ? " (CONTRABAND)" : "");
    return true;
}

bool ConquestSession::demandContact(bool ransom) {
    const auto* target = m_world.fleet(m_contact);
    if (m_mode != Mode::Contact || !target) return false;
    const auto demand = demandOf(m_contact);
    if (!demand.possible) return fail("THIS FLEET CARRIES NOTHING WORTH TAKING OR WAS ROBBED RECENTLY");
    const unsigned room = cargoFree() / CargoScale;
    if (!ransom && demand.cargo == 0) return fail("THIS FLEET CARRIES NO CARGO");
    if (!ransom && room == 0) return fail("NO ROOM IN THE HOLD");
    const auto faction = target->faction;
    const auto victim = m_contact;
    if (m_random() % 1000 >= static_cast<unsigned>(demand.chance * 1000)) {
        if (!attackContact()) return false;
        m_message = "THEY REFUSE AND OPEN FIRE";
        return true;
    }
    const bool wasHostile = m_world.hostileToPlayer(m_player, faction);
    if (ransom) {
        m_credits += demand.ransom;
        m_message = std::string(factionName(faction)) + " CONVOY PAYS " + std::to_string(demand.ransom) + " CR TO BE LEFT ALONE.";
    } else {
        const unsigned taken = std::min(demand.cargo, room);
        m_cargo[static_cast<std::size_t>(demand.good)] += taken;
        m_world.takeCargo(victim);
        m_message = std::string(factionName(faction)) + " CONVOY HANDS OVER " + std::to_string(taken) + " " + goodInfo(demand.good).name + ".";
    }
    if (!wasHostile) m_world.adjustStanding(m_player, majorFaction(faction), -8.0f);
    m_world.plunder(victim);
    m_message += advanceJobs(JobKind::Raid, majorFaction(faction), 1);
    m_mode = Mode::Map;
    m_contact = 0;
    return true;
}

void ConquestSession::leaveContact() {
    if (m_mode != Mode::Contact) return;
    m_mode = Mode::Map;
    m_contact = 0;
    m_message = "YOU LEFT THE FLEET ALONE.";
}


bool ConquestSession::canDock() const {
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet) return false;
    const auto* ours = m_world.fleet(*fleet);
    const auto* node = m_world.node(ours->at);
    return ours->state == FleetState::Idle && !ours->moving && node && node->trades &&
        !m_world.hostileToPlayer(m_player, node->owner) && 
        !m_world.biomeAt(ours->position, ours->ships).blocksDocking;
}

// Lawful bases scan a docking fleet at close range: contraband is seized and fined, one time in three.
unsigned ConquestSession::customs() {
    const auto* node = m_world.node(m_dock);
    auto& held = m_cargo[static_cast<std::size_t>(Good::Contraband)];
    if (!node || !held || !node->market.lawful || node->owner == PlayerFaction || m_random() % 3) return 0;
    const unsigned seized = held;
    held = 0;
    const auto fine = std::min<std::uint32_t>(m_credits, seized * 40);
    m_credits -= fine;
    m_world.adjustStanding(m_player, node->owner, -4.0f);
    return seized;
}

bool ConquestSession::dock() {
    if (!canDock()) {
        const auto fleet = playerFleet();
        const auto* node = fleet && m_mode == Mode::Map ? m_world.node(m_world.fleet(*fleet)->at) : nullptr;
        if (node && node->trades && m_world.hostileToPlayer(m_player, node->owner))
            return fail("DOCKING REFUSED: THE OWNERS OF THIS STATION ARE HOSTILE TO YOU");
        return m_mode == Mode::Map ? fail("THERE IS NO BASE HERE TO DOCK AT. SAIL TO ONE FIRST") : false;
    }
    if (const auto* mission = m_world.escort(m_player); mission && mission->state == EscortState::Underway) m_world.abortEscort(m_player);
    m_dock = m_world.fleet(*playerFleet())->at;
    m_mode = Mode::Docked;
    m_tab = Tab::Market;
    m_message = "DOCKED AT " + m_world.node(m_dock)->name;
    if (const auto seized = customs()) m_message += ". CUSTOMS SEIZED " + std::to_string(seized) + " CONTRABAND";
    for (auto& ship : m_ships) {
        ship.condition = 1.0f;
        ship.stationsLost = 0;
    }
    if (const auto returned = returnCrew()) m_message += ". " + std::to_string(returned) + " CREW BACK ON DUTY";
    syncStrength();
    deliverJobs();
    payWages();
    refreshOffers();
    return true;
}

void ConquestSession::enterVirtualBase(std::uint8_t hull) {
    // Entering again keeps the ship and its fit.
    if (!m_virtualBase) {
        m_ships = {newShip(hull)};
        m_ships.front().playerOwned = true;
        crewUp(m_ships.front(), PilotRank::Regular, hull);
        *std::find_if(m_ships.front().crew.begin(), m_ships.front().crew.end(),
            [](const CrewMember& member) { return member.station == 0; }) = playerMember();
        m_reserve.clear();
    }
    m_virtualBase = m_unlimitedFunds = true;
    m_mode = Mode::Docked;
    m_tab = Tab::Hangar;
    m_dock = 0;
    m_message = "VIRTUAL BASE: EVERYTHING IS FREE AND AVAILABLE IN ALL TIERS";
}

void ConquestSession::undock() {
    if (m_mode != Mode::Docked) return;
    ensurePlayer();
    syncStrength();
    m_mode = Mode::Map;
    if (m_virtualBase) return;
    const auto grounded = m_ships.size() - fieldedIndices().size();
    m_message = grounded ? std::to_string(grounded) + " SHIP(S) STAY IN THE HANGAR: NO CAPTAIN OR BEYOND YOUR COMMAND. CLICK A SYSTEM TO SET COURSE."
                         : "UNDOCKED. CLICK A SYSTEM TO SET COURSE.";
}




void ConquestSession::update(float deltaSeconds) {
    updateView(deltaSeconds);
    if (m_notice.remaining > 0) m_notice.remaining = std::max(0.0f, m_notice.remaining - deltaSeconds);
    for (unsigned i = 0; i < m_pace && m_mode == Mode::Map; ++i) advanceWorld(deltaSeconds);
}

void ConquestSession::setPace(unsigned pace) {
    const auto id = playerFleet();
    const auto* ours = id ? m_world.fleet(*id) : nullptr;
    if (pace > 1 && m_mode == Mode::Map && ours && !ours->moving && !ours->chase) fail("SET A COURSE FIRST, THEN FAST FORWARD");
    m_pace = m_mode == Mode::Map && ours && (ours->moving || ours->chase) ? std::clamp(pace, 1u, MaxPace) : 1u;
}

void ConquestSession::watchPace() {
    const auto id = playerFleet();
    const auto* ours = id ? m_world.fleet(*id) : nullptr;
    if (!ours || m_mode != Mode::Map) {
        m_pace = 1;
        return;
    }
    if (m_pace == 1) return;
    if (!ours->moving && !ours->chase) {
        m_pace = 1;
        return;
    }
    constexpr float AlarmRange = 0.7f;
    for (const auto& entry : m_world.fleets()) {
        const auto& other = entry.second;
        if (other.docked || other.state != FleetState::Idle || other.grace > 0 || entry.first == ours->chase || !m_world.hostile(*ours, other) ||
            glm::length(other.position - ours->position) > AlarmRange || !fleetVisible(entry.first) || !m_alarmed.insert(entry.first).second) continue;
        m_pace = 1;
        m_message = "HOSTILE FLEET NEARBY. BACK TO NORMAL SPEED.";
    }
}

std::optional<float> ConquestSession::arrivalSeconds() const {
    const auto id = playerFleet();
    const auto* ours = id ? m_world.fleet(*id) : nullptr;
    if (!ours || !ours->moving || ours->chase || ours->speed <= 0) return std::nullopt;
    const auto* node = m_world.node(ours->follow);
    const auto goal = node ? node->dockPoint() : ours->destination;
    const float distance = std::max(0.0f, glm::length(goal - ours->position) - (node ? arriveRange(node->kind) : 0.0f));
    return distance / ours->speed;
}

void ConquestSession::advanceWorld(float deltaSeconds) {
    advance(tickWorld(deltaSeconds));
}

std::vector<Event> ConquestSession::tickWorld(float deltaSeconds) {
    m_world.tick(std::min(deltaSeconds, MaxStepSeconds));
    return m_world.takeEvents();
}

const PendingCombat* ConquestSession::ownCombat() const {
    const auto fleet = playerFleet();
    if (!fleet) return nullptr;
    for (const auto& combat : m_world.pendingCombats())
        if (combat.first == *fleet || combat.second == *fleet) return &combat;
    return nullptr;
}

void ConquestSession::notify(std::string text, std::uint8_t kind) {
    m_notice = {std::move(text), kind, 6.0f};
}

const EscortMission* ConquestSession::escortMission() const {
    if (m_escortView) return &*m_escortView;
    return m_world.escort(m_player);
}

void ConquestSession::reinforce(unsigned hostiles) {
    if (!m_briefing) return;
    m_briefing->hostiles += hostiles;
    m_briefing->enemyStrength += hostiles;
}

bool ConquestSession::escortContact() {
    const auto* mission = m_world.escort(m_player);
    if (m_mode != Mode::Contact || !mission || mission->ward != m_contact || mission->state != EscortState::Waiting) return false;
    if (!m_world.startEscort(m_player)) return fail("MOVE CLOSER TO THE CONVOY");
    m_mode = Mode::Map;
    m_contact = 0;
    return true;
}

// Escort missions end by events of the world, whatever the player is doing at that moment.
void ConquestSession::handleNotices(const std::vector<Event>& events) {
    const auto fleet = playerFleet();
    for (const auto& event : events) {
        if (event.kind < EventKind::EscortStarted || !fleet || event.fleet != *fleet) continue;
        const auto* node = m_world.node(event.node);
        const std::string place = node ? node->name : "THE DESTINATION";
        const auto job = std::find_if(m_jobs.begin(), m_jobs.end(), [&](const Job& candidate) {
            return candidate.accepted && candidate.kind == JobKind::Escort && candidate.destination == event.node;
        });
        if (event.kind == EventKind::EscortStarted) {
            notify("ESCORT STARTED: STAY WITH THE CONVOY TO " + place, 0);
            continue;
        }
        std::uint32_t pay = 0;
        std::string text;
        if (event.kind == EventKind::EscortCompleted) {
            pay = job == m_jobs.end() ? 0u : job->reward;
            m_credits += pay;
            m_world.adjustStanding(m_player, job == m_jobs.end() ? 0 : job->issuer, 3.0f);
            earnRenown(FightRenown);
            text = "ESCORT COMPLETE: +" + std::to_string(pay) + " CREDITS";
        } else if (event.kind == EventKind::EscortAborted) {
            text = "ESCORT ABORTED: YOU LEFT THE CONVOY. NO PAY.";
        } else {
            text = m_world.fleet(event.other) ? "ESCORT FAILED: YOU DID NOT TAKE THE CONVOY ON IN TIME." : "ESCORT FAILED: THE CONVOY WAS DESTROYED.";
        }
        notify(text, event.kind == EventKind::EscortCompleted ? 1 : 2);
        m_message = text;
        if (job != m_jobs.end()) {
            const auto origin = job->offeredAt;
            m_jobs.erase(job);
            refillOffers(origin);
        }
    }
}

void ConquestSession::advance(const std::vector<Event>& events) {
    handleNotices(events);
    if (m_mode != Mode::Map) return;
    for (const auto now = year(); m_lastYear < now;) {
        ++m_lastYear;
        collectIncome();
        chargeYear();
    }
    handleEvents(events);
    watchPace();
    const auto fleet = playerFleet();
    if (const auto* combat = ownCombat()) {
        const auto opponent = combat->first == *fleet ? combat->second : combat->first;
        const auto* enemy = m_world.fleet(opponent);
        const auto enemyShips = static_cast<unsigned>(enemy->ships.size());
        m_briefing = CombatBriefing{combat->id, combat->node, m_world.node(combat->node)->name,
            factionName(enemy->faction), enemy->faction, std::min(MaxWave, enemyShips), enemyShips,
            static_cast<unsigned>(fieldedIndices().size()) - 1,
            winChance(battleSide(fieldedShips(), fleetOf(fieldedShips())), battleSide(enemy->ships))};
        m_mode = Mode::Briefing;
        m_pace = 1;
    }
}

void ConquestSession::handleEvents(const std::vector<Event>& events) {
    const auto fleet = playerFleet();
    for (const auto& event : events) {
        if (event.kind == EventKind::Contact && fleet && event.fleet == *fleet && m_mode == Mode::Map &&
            !ownCombat()) {
            m_mode = Mode::Contact;
            m_contact = event.other;
            m_message = "YOU REACHED THE FLEET.";
        } else if (event.kind == EventKind::Discovered) {
            m_message = "SECRET BASE DISCOVERED: " + m_world.node(event.node)->name;
            ++m_layoutRevision;
        } else if (event.kind == EventKind::Arrived && fleet && event.fleet == *fleet) {
            if (canDock()) dock();
            else if (const auto* node = m_world.node(event.node); node && node->trades && m_world.hostileToPlayer(m_player, node->owner))
                m_message = std::string("DOCKING REFUSED AT ") + node->name + ": " + factionName(node->owner) + " IS HOSTILE TO YOU";
        }
    }
}

void ConquestSession::beginCombat() {
    if (m_mode == Mode::Briefing) m_mode = Mode::Combat;
}

std::vector<OwnedShip> ConquestSession::hostileWave() const {
    std::vector<OwnedShip> wave;
    const auto player = playerFleet();
    const auto* found = ownCombat();
    if (!player || !found) return wave;
    const auto& combat = *found;
    const auto* enemy = m_world.fleet(combat.first == *player ? combat.second : combat.first);
    for (std::size_t i = 0; enemy && i < enemy->ships.size() && i < MaxWave; ++i)
    {
        // A notorious fleet has survived enough to fly one rank better.
        wave.push_back(crewedShip(enemy->ships[i], static_cast<std::uint32_t>(enemy->id * 64 + i), enemy->notoriety >= BountyNotoriety ? 1 : 0));
        armEnemy(wave.back());
    }
    return wave;
}

void ConquestSession::debugEndCombat(bool victory) {
    if (m_debugCommands && m_mode == Mode::Combat) m_forcedResult = victory;
}

void ConquestSession::requestEndCombat() {
    if (canEndCombat()) m_endRequested = true;
}

void ConquestSession::setOptions(bool invulnerable, bool unlimitedFunds) {
    m_invulnerable = invulnerable;
    m_unlimitedFunds = unlimitedFunds;
}

void ConquestSession::debugGrant(std::uint32_t credits) {
    if (m_debugCommands) m_credits += credits;
}

void ConquestSession::debugRenown(float renown) {
    if (m_debugCommands) earnRenown(renown);
}

void ConquestSession::retreat() {
    if (m_mode != Mode::Briefing || !m_briefing || !m_world.retreat(m_briefing->combatId)) return;
    m_mode = Mode::Map;
    m_message = "YOUR FLEET FELL BACK FROM " + m_briefing->place;
    m_briefing.reset();
}

void ConquestSession::endCombat(bool flagshipAlive, unsigned alliesLeft, unsigned hostilesLeft, const FleetReport& report) {
    if (m_mode != Mode::Combat || !m_briefing) return;
    const auto player = *playerFleet();
    const auto& combat = *ownCombat();
    const auto opponent = combat.first == player ? combat.second : combat.first;
    const auto brief = *m_briefing;

    const unsigned destroyed = brief.hostiles - std::min(hostilesLeft, brief.hostiles);
    // The wave is the strongest ships of the fleet; the destroyed ones leave it, the rest fight on.
    auto enemyShips = m_world.fleet(opponent)->ships;
    const auto cut = enemyShips.begin() + std::min<std::size_t>(destroyed, enemyShips.size());
    const FleetShips destroyedShips(enemyShips.begin(), cut);
    enemyShips.erase(enemyShips.begin(), cut);

    // The report tells which allies were lost; without one they are taken from the end of the fielded fleet. A lost
    // flagship is the first ship.
    m_beforeCombat = m_ships;
    const unsigned alliesLost = brief.allies - std::min(alliesLeft, brief.allies);
    const auto fielded = fieldedIndices();
    std::vector<std::size_t> lost;
    for (const bool reported : {true, false})
        for (std::size_t i = fielded.size(); i-- > 1 && lost.size() < alliesLost;)
            if (reported == (i < report.alive.size() && !report.alive[i])) lost.push_back(fielded[i]);
    if (!flagshipAlive) lost.push_back(0);
    const auto casualties = settleFleet(report, fielded, lost, hostilesLeft == 0);
    concludeCombat(brief, destroyedShips, enemyShips);
    reportCasualties(casualties);
}

bool ConquestSession::closeToFight(const ConquestSession& other) const {
    const auto own = playerFleet(), theirs = other.playerFleet();
    if (!own || !theirs) return false;
    const auto* mine = m_world.fleet(*own);
    const auto* fleet = m_world.fleet(*theirs);
    return mine && fleet && glm::length(mine->position - fleet->position) <= sightOf(*fleet) * 0.5f;
}

void ConquestSession::beginAssist(Assist kind) {
    if (m_mode != Mode::Map || kind == Assist::None) return;
    m_assist = kind;
    m_mode = Mode::Combat;
    m_message = kind == Assist::Fleet ? "YOU JOIN THE FIGHT WITH YOUR FLEET."
        : kind == Assist::Wingman ? "YOU TAKE OVER A WINGMAN." : "YOU WATCH THE FIGHT.";
}

void ConquestSession::endAssist(const FleetReport& report, bool won) {
    if (m_assist == Assist::None) return;
    const auto kind = m_assist;
    m_assist = Assist::None;
    m_mode = Mode::Map;
    if (kind != Assist::Fleet) {
        m_message = "THE FIGHT IS OVER.";
        return;
    }
    m_beforeCombat = m_ships;
    const auto fielded = fieldedIndices();
    std::vector<std::size_t> lost;
    for (std::size_t i = 0; i < fielded.size() && i < report.alive.size(); ++i)
        if (!report.alive[i]) lost.push_back(fielded[i]);
    const auto casualties = settleFleet(report, fielded, lost, won);
    syncStrength();
    if (m_ships.empty() && m_shared) {
        recoverFleet();
        m_message = "YOUR FLEET WAS ROUTED. THE SURVIVORS LIMPED HOME WITH BADLY DAMAGED SHIPS; CARGO AND CAPTIVES ARE LOST.";
        return;
    }
    if (m_ships.empty()) {
        m_mode = Mode::Ended;
        m_message = "YOUR FLEET WAS DESTROYED.";
        return;
    }
    m_message = "THE FIGHT IS OVER. " + std::to_string(m_ships.size()) + " SHIP(S) LEFT." + casualties.text();
}

procedural::CoverLayout ConquestSession::combatCover() const {
    using procedural::CoverLayout;
    const auto id = playerFleet();
    const auto* fleet = id ? m_world.fleet(*id) : nullptr;
    if (!fleet || !m_briefing) return CoverLayout::Empty;
    const auto* node = m_world.node(m_briefing->node);
    if (node && node->kind == NodeKind::Belt) return CoverLayout::AsteroidField;
    switch (m_world.biomeTypeAt(fleet->position)) {
    case BiomeType::AsteroidField: case BiomeType::Trojan: case BiomeType::Ring: return CoverLayout::AsteroidField;
    case BiomeType::DebrisField: return CoverLayout::DebrisCluster;
    default: return m_briefing->combatId % 4 == 0 ? CoverLayout::AsteroidLine : CoverLayout::Empty;
    }
}

void ConquestSession::autoResolve() {
    if (m_mode != Mode::Briefing || !m_briefing) return;
    const auto player = *playerFleet();
    const auto& combat = *ownCombat();
    const auto opponent = combat.first == player ? combat.second : combat.first;
    const auto brief = *m_briefing;
    const auto enemyBefore = m_world.fleet(opponent)->ships;
    m_beforeCombat = m_ships;
    const auto fielded = fieldedIndices();
    const auto report = resolveBattle(battleSide(fieldedShips(), fleetOf(fieldedShips())), battleSide(enemyBefore), m_random);
    std::vector<std::size_t> lost;
    const auto enemyLeft = survivors(enemyBefore, report.second);
    const auto casualties = settleFleet(report.first, fielded, lost, enemyLeft.empty());
    FleetShips destroyedShips;
    for (std::size_t i = 0; i < enemyBefore.size() && i < report.second.size(); ++i)
        if (report.second[i] <= 0) destroyedShips.push_back(enemyBefore[i]);
    // The wave size is only a combat concept; here the whole fleet fought.
    concludeCombat(brief, destroyedShips, enemyLeft);
    reportCasualties(casualties);
}

namespace {
    // The ships as they were before they took damage, for what beating them is worth.
    FleetShips newlyBuilt(FleetShips ships) {
        for (auto& ship : ships) ship.health = 1.0f;
        return ships;
    }
}

void ConquestSession::concludeCombat(const CombatBriefing& brief, const FleetShips& destroyedShips, const FleetShips& enemyShips) {
    const unsigned destroyed = static_cast<unsigned>(destroyedShips.size());
    const auto player = *playerFleet();
    const auto& combat = *ownCombat();
    const auto opponent = combat.first == player ? combat.second : combat.first;
    const unsigned enemyLeft = static_cast<unsigned>(enemyShips.size());
    // Salvage is a tenth of what the destroyed ships were worth, so that hunting for a job pays more than hunting alone.
    std::uint32_t before = 0, after = 0;
    for (const auto& ship : m_world.fleet(opponent)->ships) before += shipValue(newShip(ship.hull, ship.loadout));
    for (const auto& ship : enemyShips) after += shipValue(newShip(ship.hull, ship.loadout));
    const std::uint32_t salvage = before > after ? (before - after) / 10 : 0u;
    m_credits += salvage;
    // Shooting down a faction's ships costs its goodwill (police take it hardest) and pleases its enemies.
    if (destroyed) {
        const float perShip = factionRole(brief.faction) == Role::Police ? 6.0f : 4.0f;
        m_world.adjustStanding(m_player, brief.faction, -std::min(20.0f, perShip * destroyed));
    }

    rollLoot(destroyedShips, brief.faction);
    const float notoriety = m_world.fleet(opponent)->notoriety;
    const unsigned convoyLoad = m_world.fleet(opponent)->cargo;
    const Good convoyGood = m_world.fleet(opponent)->cargoGood;
    std::vector<FleetOutcome> outcomes{{player, fleetOf(fieldedShips())}, {opponent, enemyShips}};
    outcomes.insert(outcomes.end(), m_allyOutcomes.begin(), m_allyOutcomes.end());
    m_allyOutcomes.clear();
    m_world.completeCombat(brief.combatId, outcomes);
    handleNotices(m_world.takeEvents());
    earnRenown(fleetRating(newlyBuilt(destroyedShips)));
    syncStrength();

    std::string bounty = advanceJobs(JobKind::Bounty, majorFaction(brief.faction), destroyed);
    if (destroyed) bounty += advanceJobs(JobKind::Blockade, majorFaction(brief.faction), destroyed);
    if (destroyed && enemyLeft == 0 && convoyLoad) {
        const unsigned room = cargoFree() / CargoScale;
        const unsigned taken = std::min(room, convoyLoad);
        if (taken) {
            m_cargo[static_cast<std::size_t>(convoyGood)] += taken;
            bounty += " LOOTED " + std::to_string(taken) + " " + goodInfo(convoyGood).name + ".";
        }
    }
    // A fleet that blockaded and robbed has a price on its head.
    if (destroyed && enemyLeft == 0 && notoriety >= BountyNotoriety) {
        const auto reward = scaleReward(static_cast<std::uint32_t>(notoriety * 60.0f));
        m_credits += reward;
        bounty += " WANTED FLEET DESTROYED: +" + std::to_string(reward) + ".";
        // Whoever hunts the worst of them down may keep their best gun.
        if (!destroyedShips.empty()) {
            const auto fit = newShip(destroyedShips.front().hull, destroyedShips.front().loadout);
            if (!fit.weapons.empty() && fit.weapons.front()) {
                m_items.push_back({Item::Weapon, fit.weapons.front(), gear::MaxSoldMk + 1});
                bounty += " TROPHY: " + itemLabel(Item::Weapon, fit.weapons.front(), gear::MaxSoldMk + 1) + ".";
            }
        }
    }
    if (destroyed && enemyLeft == 0 && criminal(brief.faction)) bounty += advanceJobs(JobKind::SearchDestroy, majorFaction(brief.faction), 1);
    if (destroyed && convoyRole(brief.faction)) bounty += advanceJobs(JobKind::Raid, majorFaction(brief.faction), 1);

    // The cargo hold shrinks with the fleet; what no longer fits is lost.
    const auto overflow = [this] { return cargoUsed() > cargoCapacity() ? cargoUsed() - cargoCapacity() : 0u; };
    for (auto good = static_cast<std::size_t>(GoodCount); overflow() && good-- > 0;)
        m_cargo[good] -= std::min(m_cargo[good], overflow());
    // Captives are the first to be lost when the fleet cannot hold them.
    while (overflow() && !m_captives.empty()) {
        if (!--m_captives.begin()->second) m_captives.erase(m_captives.begin());
    }

    writeDebrief(brief, destroyedShips, enemyLeft, salvage, bounty);
    if (m_ships.empty() && m_shared) {
        recoverFleet();
        m_mode = Mode::Report;
        m_message = "YOUR FLEET WAS ROUTED AT " + brief.place + ". THE SURVIVORS LIMPED HOME WITH BADLY DAMAGED SHIPS; CARGO AND CAPTIVES ARE LOST.";
    } else if (m_ships.empty()) {
        m_mode = Mode::Ended;
        m_message = "YOUR FLEET WAS DESTROYED AT " + brief.place + ".";
    } else {
        m_mode = Mode::Report;
        m_message = m_debrief.title + " AT " + brief.place + ".";
    }
}

namespace {
    // "2 SCRAPPER, 1 HAULER"
    std::string shipNames(const std::vector<std::uint8_t>& hulls) {
        std::map<std::string, unsigned> counts;
        for (const auto hull : hulls) ++counts[hullInfo(hull).name];
        std::string text;
        for (const auto& entry : counts) text += (text.empty() ? "" : ", ") + std::to_string(entry.second) + " " + entry.first;
        return text.empty() ? "NONE" : text;
    }

    std::string trimmed(std::string text) {
        const auto first = text.find_first_not_of(' ');
        return first == std::string::npos ? std::string() : text.substr(first);
    }
}

void ConquestSession::writeDebrief(const CombatBriefing& brief, const FleetShips& destroyed, unsigned enemyLeft,
        std::uint32_t salvage, const std::string& rewards) {
    using Tone = Debrief::Tone;
    // The ships that came back, by what is missing from the fleet of before the fight.
    std::vector<std::uint8_t> lost, beaten;
    for (const auto& ship : m_beforeCombat) lost.push_back(ship.hull);
    for (const auto& ship : m_ships)
        if (const auto found = std::find(lost.begin(), lost.end(), ship.hull); found != lost.end()) lost.erase(found);
    for (const auto& ship : destroyed) beaten.push_back(ship.hull);
    const bool routed = lost.size() > brief.allies;
    m_debrief = Debrief();
    m_debrief.title = !enemyLeft ? "VICTORY" : routed ? "DEFEAT" : beaten.size() >= brief.hostiles ? "ENEMY DRIVEN OFF" : "FIGHT BROKEN OFF";
    m_debrief.outcome = !enemyLeft ? Tone::Good : routed ? Tone::Bad : Tone::Plain;
    const auto add = [&](const char* label, std::string value, Tone tone = Tone::Plain) {
        if (!value.empty()) m_debrief.lines.push_back({label, std::move(value), tone});
    };
    add("DESTROYED", shipNames(beaten), beaten.empty() ? Tone::Plain : Tone::Good);
    if (enemyLeft) add("STILL OUT THERE", std::to_string(enemyLeft) + (enemyLeft == 1 ? " ENEMY SHIP" : " ENEMY SHIPS"));
    add("YOUR LOSSES", shipNames(lost), lost.empty() ? Tone::Good : Tone::Bad);
    if (salvage) add("SALVAGE", "+" + std::to_string(salvage) + " CR", Tone::Good);
    add("REWARDS", trimmed(rewards), Tone::Good);
    // The loot note reads " LOOT: a, b."
    const auto loot = trimmed(m_loot);
    add("LOOT", loot.rfind("LOOT: ", 0) == 0 ? loot.substr(6) : loot);
    if (!destroyed.empty()) add("STANDING", std::string(factionName(majorFaction(brief.faction))) + " AND THEIR FRIENDS THINK WORSE OF YOU");
}

void ConquestSession::reportCasualties(const Casualties& casualties) {
    if (m_mode != Mode::Report) return;
    if (const auto text = trimmed(casualties.text()); !text.empty())
        m_debrief.lines.insert(m_debrief.lines.begin() + std::min<std::ptrdiff_t>(3, static_cast<std::ptrdiff_t>(m_debrief.lines.size())),
            {"CREW", text, Debrief::Tone::Bad});
}

void ConquestSession::acknowledge() {
    if (m_mode == Mode::Report) {
        m_mode = Mode::Map;
        m_briefing.reset();
    } else if (m_mode == Mode::Ended) {
        if (m_shared) {
            respawn();
        } else {
            ++m_generation;
            build();
        }
    }
}




const Node* ConquestSession::fleetNode() const {
    const auto fleet = playerFleet();
    if (m_mode != Mode::Map || !fleet) return nullptr;
    const auto* ours = m_world.fleet(*fleet);
    return ours->state == FleetState::Idle && !ours->moving ? m_world.node(ours->at) : nullptr;
}

bool ConquestSession::canSalvage() const {
    const auto* node = fleetNode();
    return node && node->kind == NodeKind::Wreck && !node->looted && (!node->hidden || node->revealed);
}

bool ConquestSession::salvage() {
    if (!canSalvage()) return m_mode == Mode::Map ? fail("THERE IS NO WRECK HERE TO SALVAGE") : false;
    const auto* node = fleetNode();
    const auto id = node->id;
    const auto found = m_wrecks.find(id);
    if (found == m_wrecks.end()) return false;
    const auto fit = newShip(found->second, 0);
    std::vector<std::string> names;
    const auto give = [&](Item item) {
        m_items.push_back(sizedFor(item, fit.hull));
        names.push_back(itemLabel(item.kind, item.id, item.mk));
    };
    // What the hulk carried and the voxels around it never lost: its best gun and shield, and a mod.
    if (!fit.weapons.empty() && fit.weapons.front()) give({Item::Weapon, fit.weapons.front(), gear::MaxMk});
    give({Item::Shield, fit.shield, gear::MaxMk});
    give({Item::Mod, static_cast<std::uint8_t>(1 + m_random() % (gear::ModCount - 1)), 1});
    const auto scrap = shipValue(fit) / 4;
    m_credits += scrap;
    m_world.setLooted(id);
    m_message = "SALVAGED " + node->name + ": +" + std::to_string(scrap) + " CR";
    for (std::size_t i = 0; i < names.size(); ++i) m_message += (i ? ", " : ", ") + names[i];
    m_message += ".";
    return true;
}

bool ConquestSession::canClaim() const {
    const auto* node = fleetNode();
    return node && m_world.canClaim(m_player, node->id);
}

bool ConquestSession::claim() {
    if (!canClaim()) {
        if (m_mode != Mode::Map) return false;
        const auto* here = fleetNode();
        if (!here || !here->trades) return fail("SAIL TO A BASE TO TAKE IT OVER");
        return fail(here->owner == PlayerFaction ? "THIS BASE IS YOURS ALREADY" : "THIS BASE CANNOT BE TAKEN OVER");
    }
    const auto* node = fleetNode();
    const auto id = node->id;
    const auto name = node->name;
    const auto owner = node->owner;
    m_beforeCombat = m_ships;
    const auto fielded = fieldedIndices();
    const auto result = m_world.claimBase(m_player, id, battleSide(fieldedShips(), fleetOf(fieldedShips())));
    std::vector<std::size_t> lost;
    const auto casualties = settleFleet(result.health, fielded, lost, result.won);
    // Storming a base that did not wage war on you costs the owner's goodwill.
    m_world.adjustStanding(m_player, owner, result.won ? -25.0f : -10.0f);
    if (m_ships.empty() && m_shared) {
        recoverFleet();
        m_mode = Mode::Report;
        m_message = "YOUR FLEET WAS ROUTED STORMING " + name + ". THE SURVIVORS LIMPED HOME WITH BADLY DAMAGED SHIPS; CARGO AND CAPTIVES ARE LOST.";
        return true;
    }
    if (m_ships.empty()) {
        m_mode = Mode::Ended;
        m_message = "YOUR FLEET WAS DESTROYED STORMING " + name + ".";
        return true;
    }
    earnRenown(fleetRating(newlyBuilt(result.destroyed)) + (result.won ? ClaimRenown : 0.0f));
    rollLoot(result.destroyed, owner);
    syncStrength();
    m_message = std::string(result.won ? "YOU TOOK " : "THE ASSAULT ON ") + name + (result.won ? ". IT PAYS YOU EVERY YEAR." : " WAS REPELLED.") +
        " " + std::to_string(lost.size()) + " SHIP(S) LOST." + casualties.text() + m_loot;
    return true;
}

}
