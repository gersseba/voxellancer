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
    // Set in the size of a crew list whose members carry rank, station and injury. Older saves have neither: their
    // people get the rank that follows from the seed and the first free station.
    constexpr std::uint8_t FullCrewRecord = 0x80;

    void putMember(wire::Writer& out, const CrewMember& member) {
        out.put(member.role);
        out.put(member.seed);
        out.put(static_cast<std::uint8_t>(member.rank));
        out.put(member.station);
        out.put(member.injury);
    }

    CrewMember getMember(wire::Reader& in, bool full) {
        const auto role = in.get<std::uint8_t>();
        const auto seed = in.get<std::uint32_t>();
        if (role >= CrewRoleCount) throw std::runtime_error("bad crew");
        auto member = recruit(static_cast<CrewRole>(role), seed);
        if (!full) return member;
        const auto rank = in.get<std::uint8_t>();
        if (rank >= PilotRankCount) throw std::runtime_error("bad crew");
        member.rank = static_cast<PilotRank>(rank);
        member.station = in.get<std::uint8_t>();
        member.injury = in.get<float>();
        if (!(member.injury >= 0 && member.injury <= InjurySeconds)) throw std::runtime_error("bad crew");
        return member;
    }

    void putCrew(wire::Writer& out, const std::vector<CrewMember>& crew) {
        const auto count = std::min<std::size_t>(crew.size(), FullCrewRecord - 1);
        out.put(static_cast<std::uint8_t>(count | FullCrewRecord));
        for (std::size_t i = 0; i < count; ++i) putMember(out, crew[i]);
    }

    bool getCrew(wire::Reader& in, std::vector<CrewMember>& crew) {
        const auto size = in.get<std::uint8_t>();
        const bool full = (size & FullCrewRecord) != 0;
        crew.clear();
        for (int n = size & ~FullCrewRecord; n > 0; --n) crew.push_back(getMember(in, full));
        return full;
    }

    void putStations(wire::Writer& out, const OwnedShip& ship) {
        putCrew(out, ship.crew);
        out.put(ship.stationsLost);
        out.put(static_cast<std::uint8_t>(ship.held.size()));
        for (const auto& held : ship.held) {
            out.put(held.station);
            out.put(held.seed);
        }
    }

    void getStations(wire::Reader& in, OwnedShip& ship) {
        std::vector<CrewMember> crew;
        const bool full = getCrew(in, crew);
        const std::string archetype = hullInfo(ship.hull).archetype;
        const auto count = stationCount(archetype);
        for (const auto& member : crew) {
            const auto role = static_cast<CrewRole>(member.role);
            const auto station = full ? std::optional<std::size_t>(member.station) : openStation(ship, role);
            if (!station || *station >= count || stationRole(archetype, *station) != role || memberAt(ship, *station))
                throw std::runtime_error("bad crew");
            board(ship, member, *station);
        }
        if (!full) return;
        ship.stationsLost = in.get<std::uint32_t>();
        for (auto n = in.get<std::uint8_t>(); n > 0; --n) {
            const auto station = in.get<std::uint8_t>();
            const auto seed = in.get<std::uint32_t>();
            if (station >= count) throw std::runtime_error("bad crew");
            ship.held.push_back({station, seed});
        }
    }

    // The mod slot of a gun or launcher travels in the high bit of its Mk, which older saves left at 0.
    constexpr std::uint8_t ModSlotBit = 0x80;
    std::uint8_t packMk(std::uint8_t mk, bool modSlot) { return static_cast<std::uint8_t>(mk | (modSlot ? ModSlotBit : 0)); }
    bool unpackMk(std::uint8_t& mk) {
        const bool modSlot = (mk & ModSlotBit) != 0;
        mk = static_cast<std::uint8_t>(mk & ~ModSlotBit);
        return modSlot;
    }

    void putShips(wire::Writer& out, const std::vector<OwnedShip>& ships) {
        out.put(static_cast<std::uint16_t>(ships.size()));
        for (const auto& ship : ships) {
            out.put(ship.hull);
            out.put(ship.shield);
            out.put(ship.energy);
            out.put(ship.thruster);
            out.put(ship.condition);
            out.put(ship.shieldGear.mk);
            out.put(ship.shieldGear.mod);
            out.put(ship.energyGear.mk);
            out.put(ship.energyGear.mod);
            out.put(ship.thrusterGear.mk);
            for (const auto* mix : {&ship.shieldMix, &ship.energyMix, &ship.thrusterMix}) {
                out.put(static_cast<std::uint8_t>(mix->size()));
                for (const auto voxels : *mix) out.put(voxels);
            }
            out.put(static_cast<std::uint8_t>(ship.weapons.size()));
            for (std::size_t i = 0; i < ship.weapons.size(); ++i) {
                out.put(ship.weapons[i]);
                out.put(packMk(ship.weaponGearAt(i).mk, ship.weaponGearAt(i).modSlot));
                out.put(ship.weaponGearAt(i).mod);
            }
            out.put(packMk(ship.launcher, ship.launcherModSlot));
            if (ship.launcherModSlot) out.put(ship.launcherMod);
            out.put(static_cast<std::uint8_t>(ship.rocketStock.size()));
            for (const auto& stack : ship.rocketStock) {
                out.put(stack.type);
                out.put(stack.count);
            }
            putStations(out, ship);
        }
    }

    void putItems(wire::Writer& out, const std::vector<ConquestSession::Item>& items) {
        out.put(static_cast<std::uint32_t>(items.size()));
        for (const auto& item : items) {
            out.put(item.kind);
            out.put(item.id);
            out.put(packMk(item.mk, item.modSlot));
            out.put(item.voxels);
        }
    }

    void getItems(wire::Reader& in, std::vector<ConquestSession::Item>& items) {
        const auto count = in.get<std::uint32_t>();
        if (count > 100000) throw std::runtime_error("bad item count");
        items.assign(count, ConquestSession::Item());
        for (auto& item : items) {
            item.kind = in.get<std::uint8_t>();
            item.id = in.get<std::uint8_t>();
            item.mk = in.get<std::uint8_t>();
            item.modSlot = unpackMk(item.mk);
            item.voxels = in.get<std::uint16_t>();
            if (item.kind > ConquestSession::Item::Rocket || (item.kind == ConquestSession::Item::Rocket && item.id >= rockets::TypeCount))
                throw std::runtime_error("bad item");
        }
    }

    // A mix must add up to the slot's voxels and stay within the hull's tier cap.
    bool validMix(const OwnedShip& ship, const std::vector<std::uint16_t>& mix, gear::ModSlot slot) {
        if (mix.empty()) return true;
        unsigned total = 0;
        for (std::size_t i = 0; i < mix.size(); ++i) {
            if (mix[i] && i + 1 > maxMk(ship.hull, slot)) return false;
            total += mix[i];
        }
        return total == voxelsFor(ship.hull, slot);
    }

    // Rejects ids that a hand-edited save or a bad message could smuggle in.
    void validate(const OwnedShip& ship) {
        if (ship.hull >= hullCount() || ship.shield > ShieldCatalogSize || ship.energy >= energyTierCount() || ship.thruster >= thrusterTierCount() ||
            ship.thrusterGear.mk < 1 || ship.thrusterGear.mk > maxMk(ship.hull, gear::ModSlot::Thruster) ||
            ship.shieldGear.mk < 1 || ship.shieldGear.mk > maxMk(ship.hull, gear::ModSlot::Shield) ||
            ship.energyGear.mk < 1 || ship.energyGear.mk > maxMk(ship.hull, gear::ModSlot::Reactor) ||
            !validMix(ship, ship.shieldMix, gear::ModSlot::Shield) || !validMix(ship, ship.energyMix, gear::ModSlot::Reactor) ||
            !validMix(ship, ship.thrusterMix, gear::ModSlot::Thruster) ||
            !gear::validMod(ship.shieldGear.mod) || !gear::validMod(ship.energyGear.mod))
            throw std::runtime_error("bad ship");
        for (std::size_t i = 0; i < ship.weapons.size(); ++i)
            if (ship.weapons[i] > WeaponCatalogSize || ship.weaponGear[i].mk < 1 || ship.weaponGear[i].mk > maxMk(ship.hull, gear::ModSlot::Weapon) ||
                !gear::validMod(ship.weaponGear[i].mod)) throw std::runtime_error("bad ship");
        if (ship.launcher > maxMk(ship.hull, gear::ModSlot::Weapon) || (ship.launcherMod && !whyNotLauncherMod(ship, ship.launcherMod).empty())) throw std::runtime_error("bad ship");
        for (const auto& stack : ship.rocketStock)
            if (stack.type >= rockets::TypeCount || stack.count == 0) throw std::runtime_error("bad ship");
        if (rocketsUsed(ship) > rocketCapacity(ship)) throw std::runtime_error("bad ship");
    }

    void getShips(wire::Reader& in, std::vector<OwnedShip>& ships) {
        ships.assign(in.get<std::uint16_t>(), OwnedShip());
        for (auto& ship : ships) {
            ship.hull = in.get<std::uint8_t>();
            ship.shield = in.get<std::uint8_t>();
            ship.energy = in.get<std::uint8_t>();
            ship.thruster = in.get<std::uint8_t>();
            ship.condition = std::clamp(in.get<float>(), 0.05f, 1.0f);
            ship.shieldGear.mk = in.get<std::uint8_t>();
            ship.shieldGear.mod = in.get<std::uint8_t>();
            ship.energyGear.mk = in.get<std::uint8_t>();
            ship.energyGear.mod = in.get<std::uint8_t>();
            ship.thrusterGear.mk = in.get<std::uint8_t>();
            for (auto* mix : {&ship.shieldMix, &ship.energyMix, &ship.thrusterMix}) {
                const auto size = in.get<std::uint8_t>();
                if (size != 0 && size != gear::MaxMk) throw std::runtime_error("bad ship");
                mix->assign(size, 0);
                for (auto& voxels : *mix) voxels = in.get<std::uint16_t>();
            }
            ship.weapons.assign(in.get<std::uint8_t>(), 0);
            ship.weaponGear.assign(ship.weapons.size(), Gear());
            for (std::size_t i = 0; i < ship.weapons.size(); ++i) {
                ship.weapons[i] = in.get<std::uint8_t>();
                ship.weaponGear[i].mk = in.get<std::uint8_t>();
                ship.weaponGear[i].mod = in.get<std::uint8_t>();
                // A mod fitted before slots had to be bought keeps its place.
                ship.weaponGear[i].modSlot = unpackMk(ship.weaponGear[i].mk) || ship.weaponGear[i].mod;
            }
            ship.launcher = in.get<std::uint8_t>();
            ship.launcherModSlot = unpackMk(ship.launcher);
            if (ship.launcherModSlot) ship.launcherMod = in.get<std::uint8_t>();
            ship.rocketStock.assign(in.get<std::uint8_t>(), rockets::Stack());
            for (auto& stack : ship.rocketStock) {
                stack.type = in.get<std::uint8_t>();
                stack.count = in.get<std::uint16_t>();
            }
            ship.playerOwned = true;
            validate(ship);
            getStations(in, ship);
        }
    }

    void putCaptives(wire::Writer& out, const std::map<FactionId, unsigned>& captives) {
        out.put(static_cast<std::uint8_t>(captives.size()));
        for (const auto& entry : captives) {
            out.put(entry.first);
            out.put(entry.second);
        }
    }

    void getCaptives(wire::Reader& in, std::map<FactionId, unsigned>& captives) {
        captives.clear();
        for (auto n = in.get<std::uint8_t>(); n > 0; --n) {
            const auto faction = in.get<FactionId>();
            const auto count = in.get<unsigned>();
            if (!factionInfo(faction) || count > 100000) throw std::runtime_error("bad captives");
            captives[faction] = count;
        }
    }

    void putJobs(wire::Writer& out, const std::vector<Job>& jobs) {
        out.put(static_cast<std::uint8_t>(jobs.size()));
        for (const auto& job : jobs) {
            out.put(job.id);
            out.put(static_cast<std::uint8_t>(job.kind));
            out.put(job.offeredAt);
            out.put(static_cast<std::uint8_t>(job.good));
            out.put(job.amount);
            out.put(job.destination);
            out.put(job.faction);
            out.put(job.issuer);
            out.put(job.reward);
            out.put(job.accepted);
            out.put(job.progress);
        }
    }

    void getJobs(wire::Reader& in, std::vector<Job>& jobs) {
        jobs.assign(in.get<std::uint8_t>(), Job());
        for (auto& job : jobs) {
            job.id = in.get<std::uint32_t>();
            job.kind = static_cast<JobKind>(in.get<std::uint8_t>());
            job.offeredAt = in.get<std::uint32_t>();
            job.good = static_cast<Good>(std::min<std::uint8_t>(in.get<std::uint8_t>(), GoodCount - 1));
            job.amount = in.get<unsigned>();
            job.destination = in.get<std::uint32_t>();
            job.faction = in.get<std::uint32_t>();
            job.issuer = in.get<std::uint32_t>();
            job.reward = in.get<std::uint32_t>();
            job.accepted = in.getBool();
            job.progress = in.get<unsigned>();
        }
    }
}

bool ConquestSession::execute(const Command& wire) {
    const auto decoded = cmd::decode(wire);
    if (!decoded) return false;
    return std::visit([this](const auto& c) { return run(c); }, *decoded);
}

bool ConquestSession::run(const cmd::Travel& c) { return travel(c.node); }
bool ConquestSession::run(const cmd::TravelTo& c) { return travelTo(c.point); }
bool ConquestSession::run(const cmd::Dock&) { return dock(); }
bool ConquestSession::run(const cmd::Undock&) { undock(); return true; }
bool ConquestSession::run(const cmd::Buy& c) { return buy(c.good, c.amount); }
bool ConquestSession::run(const cmd::Sell& c) { return sell(c.good, c.amount); }
bool ConquestSession::run(const cmd::BuyShip& c) { return buyShip(c.hull); }
bool ConquestSession::run(const cmd::SellShip& c) { return sellShip(c.ship); }
bool ConquestSession::run(const cmd::BuyGear& c) { return buyGear(c.stockIndex, c.forShip); }
bool ConquestSession::run(const cmd::SellGear& c) { return sellGear(c.inventoryIndex); }
bool ConquestSession::run(const cmd::AcceptJob& c) { return acceptJob(c.job); }
bool ConquestSession::run(const cmd::AbandonJob& c) { return abandonJob(c.job); }
bool ConquestSession::run(const cmd::FlyShip& c) { return flyShip(c.ship); }
bool ConquestSession::run(const cmd::SetPace& c) { setPace(c.pace); return true; }
bool ConquestSession::run(const cmd::BeginCombat&) { beginCombat(); return true; }
bool ConquestSession::run(const cmd::Retreat&) { retreat(); return true; }
bool ConquestSession::run(const cmd::AutoResolve&) { autoResolve(); return true; }
bool ConquestSession::run(const cmd::Acknowledge&) { acknowledge(); return true; }
bool ConquestSession::run(const cmd::Intercept& c) { return intercept(c.target); }
bool ConquestSession::run(const cmd::Attack&) { return attackContact(); }
bool ConquestSession::run(const cmd::Escort&) { return escortContact(); }
bool ConquestSession::run(const cmd::LeaveContact&) { leaveContact(); return true; }
bool ConquestSession::run(const cmd::Demand& c) {
    return c.kind == cmd::Demand::Kind::Scan ? scanContact() : demandContact(c.kind == cmd::Demand::Kind::Ransom);
}
bool ConquestSession::run(const cmd::RansomCaptives& c) { return ransomCaptives(c.captive, c.count); }
bool ConquestSession::run(const cmd::FitGear& c) { return fitGear(c.ship, c.slot, c.inventoryIndex); }
bool ConquestSession::run(const cmd::BuyModSlot& c) { return buyModSlot(c.ship, c.slot); }
bool ConquestSession::run(const cmd::UnfitGear& c) { return unfitGear(c.ship, c.slot, c.what); }
bool ConquestSession::run(const cmd::BuyItems& c) { return buyItems(c.stockIndex, c.count); }
bool ConquestSession::run(const cmd::SellItems& c) { return sellItems(c.inventoryIndex, c.count); }
bool ConquestSession::run(const cmd::AssignParts& c) { return assignParts(c.ship, c.slot, c.inventoryIndex, c.count); }
bool ConquestSession::run(const cmd::LoadRockets& c) { return loadRockets(c.ship, c.inventoryIndex, c.count); }
bool ConquestSession::run(const cmd::UnloadRockets& c) { return unloadRockets(c.ship, c.stack, c.count); }
bool ConquestSession::run(const cmd::JoinFaction&) { return joinFaction(); }
bool ConquestSession::run(const cmd::LeaveFaction&) { return leaveFaction(); }
bool ConquestSession::run(const cmd::Hire& c) { return hire(c.offerIndex); }
bool ConquestSession::run(const cmd::Dismiss& c) { return dismiss(c.ship, c.crewIndex); }
bool ConquestSession::run(const cmd::AssignCrew& c) { return assignCrew(c.ship, c.reserveIndex, c.station); }
bool ConquestSession::run(const cmd::UnassignCrew& c) { return unassignCrew(c.ship, c.crewIndex); }
bool ConquestSession::run(const cmd::BuyRocket& c) { return buyRocket(c.ship, c.type, c.count); }
bool ConquestSession::run(const cmd::SellRocket& c) { return sellRocket(c.ship, c.stack, c.count); }
bool ConquestSession::run(const cmd::MoveRocket& c) { return moveRocket(c.ship, c.stack, c.direction); }
bool ConquestSession::run(const cmd::JoinFight&) { return false; }   // the host decides who may join
bool ConquestSession::run(const cmd::JoinEngagement& c) { return joinEngagement(c.engagement, c.firstSide); }
bool ConquestSession::run(const cmd::Salvage&) { return salvage(); }
bool ConquestSession::run(const cmd::Claim&) { return claim(); }
bool ConquestSession::run(const cmd::Options& c) { setOptions(c.invulnerable, c.unlimitedFunds); return true; }
bool ConquestSession::run(const cmd::DebugGrant& c) {
    if (!m_debugCommands) return false;
    debugGrant(c.credits);
    return true;
}
bool ConquestSession::run(const cmd::DebugEndCombat& c) {
    if (!m_debugCommands) return false;
    debugEndCombat(c.victory);
    return true;
}
bool ConquestSession::run(const cmd::EndCombat&) {
    if (!canEndCombat()) return false;
    requestEndCombat();
    return true;
}

void ConquestSession::writeLayout(wire::Writer& out) const {
    out.put(m_layoutRevision);
    out.put(m_generation);
    m_world.writeLayout(out);
}

void ConquestSession::readLayout(wire::Reader& in) {
    m_layoutRevision = in.get<unsigned>();
    m_generation = in.get<unsigned>();
    m_world.readLayout(in);
}

void ConquestSession::writeState(wire::Writer& out) const {
    out.put(static_cast<std::uint8_t>(m_mode));
    out.put(m_contact);
    out.put(m_dock);
    out.put(m_message);
    out.put(static_cast<std::uint8_t>(m_pace));
    out.put(m_debrief.title);
    out.put(static_cast<std::uint8_t>(m_debrief.outcome));
    out.put(static_cast<std::uint8_t>(m_debrief.lines.size()));
    for (const auto& line : m_debrief.lines) {
        out.put(line.label);
        out.put(line.value);
        out.put(static_cast<std::uint8_t>(line.tone));
    }
    out.put(m_notice.text);
    out.put(m_notice.kind);
    out.put(m_notice.remaining);
    const auto* mission = m_world.escort(m_player);
    out.put(mission != nullptr);
    if (mission) {
        out.put(mission->ward);
        out.put(static_cast<std::uint8_t>(mission->state));
        out.put(mission->from);
        out.put(mission->to);
        out.put(mission->timer);
        out.put(mission->outside);
    }
    out.put(m_credits);
    out.put(m_renown);
    out.put(static_cast<std::uint8_t>((m_invulnerable ? 1 : 0) | (m_unlimitedFunds ? 2 : 0)));
    for (const auto amount : m_cargo) out.put(amount);
    putCaptives(out, m_captives);
    putShips(out, m_ships);
    putItems(out, m_items);
    putJobs(out, m_jobs);
    putCrew(out, m_reserve);
    out.put(m_debt);
    out.put(m_loot);
    out.put(static_cast<std::uint8_t>(m_offers.size()));
    for (const auto& offer : m_offers) {
        putMember(out, offer.member);
        out.put(offer.rescued);
    }
    out.put(m_briefing.has_value());
    if (m_briefing) {
        out.put(m_briefing->combatId);
        out.put(m_briefing->node);
        out.put(m_briefing->place);
        out.put(m_briefing->enemy);
        out.put(m_briefing->faction);
        out.put(m_briefing->hostiles);
        out.put(m_briefing->enemyStrength);
        out.put(m_briefing->allies);
        out.put(m_briefing->odds);
    }
    m_world.writeState(out, m_player);
    m_world.writeMarket(out, m_mode == Mode::Docked ? m_dock : 0);
}

void ConquestSession::readState(wire::Reader& in) {
    m_mode = static_cast<Mode>(in.get<std::uint8_t>());
    m_contact = in.get<FleetId>();
    m_dock = in.get<NodeId>();
    m_message = in.getString();
    m_pace = std::clamp<unsigned>(in.get<std::uint8_t>(), 1, MaxPace);
    m_debrief.title = in.getString();
    m_debrief.outcome = static_cast<Debrief::Tone>(std::min<std::uint8_t>(in.get<std::uint8_t>(), 2));
    m_debrief.lines.assign(in.get<std::uint8_t>(), Debrief::Line());
    for (auto& line : m_debrief.lines) {
        line.label = in.getString();
        line.value = in.getString();
        line.tone = static_cast<Debrief::Tone>(std::min<std::uint8_t>(in.get<std::uint8_t>(), 2));
    }
    m_notice.text = in.getString();
    m_notice.kind = in.get<std::uint8_t>();
    m_notice.remaining = in.get<float>();
    m_escortView.reset();
    if (in.getBool()) {
        EscortMission mission;
        mission.player = m_player;
        mission.ward = in.get<FleetId>();
        mission.state = static_cast<EscortState>(in.get<std::uint8_t>());
        mission.from = in.get<NodeId>();
        mission.to = in.get<NodeId>();
        mission.timer = in.get<float>();
        mission.outside = in.get<float>();
        m_escortView = mission;
    }
    m_credits = in.get<std::uint32_t>();
    m_renown = in.get<float>();
    const auto options = in.get<std::uint8_t>();
    m_invulnerable = (options & 1) != 0;
    m_unlimitedFunds = (options & 2) != 0;
    for (auto& amount : m_cargo) amount = in.get<unsigned>();
    getCaptives(in, m_captives);
    getShips(in, m_ships);
    getItems(in, m_items);
    getJobs(in, m_jobs);
    getCrew(in, m_reserve);
    m_debt = in.get<std::uint32_t>();
    m_loot = in.getString();
    m_offers.assign(in.get<std::uint8_t>(), Offer());
    for (auto& offer : m_offers) {
        offer.member = getMember(in, true);
        offer.rescued = in.getBool();
    }
    m_briefing.reset();
    if (in.getBool()) {
        CombatBriefing briefing;
        briefing.combatId = in.get<std::uint32_t>();
        briefing.node = in.get<NodeId>();
        briefing.place = in.getString();
        briefing.enemy = in.getString();
        briefing.faction = in.get<FactionId>();
        briefing.hostiles = in.get<unsigned>();
        briefing.enemyStrength = in.get<unsigned>();
        briefing.allies = in.get<unsigned>();
        briefing.odds = in.get<float>();
        m_briefing = briefing;
    }
    m_world.readState(in, m_player);
    m_world.readMarket(in);
    // A replica opens on the home fleet like a local session does.
    if (!m_viewReady) { resetView(); m_viewReady = true; }
}

void ConquestSession::savePlayer(wire::Writer& out) const {
    const auto fleet = playerFleet();
    const auto* flagship = m_world.fleet(*fleet);
    out.put(m_credits);
    for (const auto amount : m_cargo) out.put(amount);
    putCaptives(out, m_captives);
    putShips(out, m_ships);
    putItems(out, m_items);
    putJobs(out, m_jobs);
    putCrew(out, m_reserve);
    out.put(m_debt);
    out.put(m_hiredEpoch);
    out.put(static_cast<std::uint32_t>(m_hired.size()));
    for (const auto seed : m_hired) out.put(seed);
    putCrew(out, m_rescued);
    out.put(m_nextJob);
    // Where the fleet is; a fleet in open space is put at the base closest to it.
    out.put(flagship->at ? flagship->at : m_world.nearestNode(flagship->position));
    std::ostringstream random;
    random << m_random;
    out.put(random.str());
    out.put(m_renown);
}

bool ConquestSession::loadPlayer(wire::Reader& in, bool renown) {
    try {
        resetPlayer();
        m_credits = in.get<std::uint32_t>();
        for (auto& amount : m_cargo) amount = in.get<unsigned>();
        getCaptives(in, m_captives);
        getShips(in, m_ships);
        getItems(in, m_items);
        getJobs(in, m_jobs);
        getCrew(in, m_reserve);
        m_debt = in.get<std::uint32_t>();
            m_hiredEpoch = in.get<std::uint32_t>();
        const auto hired = in.get<std::uint32_t>();
        if (hired > 100000) throw std::runtime_error("bad save");
        m_hired.clear();
        for (std::uint32_t i = 0; i < hired; ++i) m_hired.push_back(in.get<std::uint32_t>());
        getCrew(in, m_rescued);
        m_nextJob = in.get<std::uint32_t>();
        const auto at = in.get<NodeId>();
        std::istringstream random(in.getString());
        random >> m_random;
        if (m_ships.empty() || !m_world.node(at) || random.fail()) throw std::runtime_error("bad save");
        if (renown && in.remaining()) {   // a guest of an older save: the data ends here
            m_renown = in.get<float>();
            if (!std::isfinite(m_renown) || m_renown < 0) throw std::runtime_error("bad save");
        } else {
            float power = 0;
            for (const auto& ship : m_ships) power += hasCaptain(ship) ? shipPower(ship.hull) : 0.0f;
            unsigned rank = 0;
            while (rank + 1 < CommandRanks.size() && commandLimitOf(rank) < power) ++rank;
            m_renown = CommandRanks[rank].renown;
        }
        m_world.removePlayer(m_player);
        m_world.addPlayer(m_player, fleetOf(fieldedShips()), at);
        syncStrength();
        m_lastYear = yearOf(m_world.time());
        resetView();
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

bool ConquestSession::save(wire::Writer& out) const {
    if (!playerFleet()) return false;
    out.put(m_seed);
    out.put(m_generation);
    m_world.save(out);
    savePlayer(out);
    return true;
}

bool ConquestSession::load(wire::Reader& in, float awaySeconds, bool renown) {
    try {
        m_seed = in.get<std::uint32_t>();
        m_generation = in.get<unsigned>();
        build();
        m_world.removePlayer(m_player);
        if (!m_world.load(in)) throw std::runtime_error("bad save");
        // The time the game was not played is made up for before the player is back on the map.
        m_world.catchUp(awaySeconds);
        if (!loadPlayer(in, renown)) throw std::runtime_error("bad save");
        heal(awaySeconds);
        return true;
    } catch (const std::exception&) {
        m_generation = 0;
        build();
        return false;
    }
}

void putOwnedShips(wire::Writer& out, const std::vector<OwnedShip>& ships) {
    putShips(out, ships);
}
void getOwnedShips(wire::Reader& in, std::vector<OwnedShip>& ships) {
    getShips(in, ships);
}


}
