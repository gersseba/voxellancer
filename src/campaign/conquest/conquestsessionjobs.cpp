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
    // The Mk of the gear a ship of this hull drops; the military carries better gear than raiders. Mk V comes from
    // battleships and military corvettes.
    unsigned lootTier(std::uint8_t hull, FactionId faction) {
        const std::string archetype = hullInfo(hull).archetype;
        unsigned tier = archetype == "Battleship" ? 5 : archetype == "Corvette" ? 4 :
            archetype == "Gunship" || archetype == "HeavyFighter" || archetype == "Bomber" || archetype == "Freighter" ? 2 : 1;
        switch (factionRole(faction)) {
        case Role::Military: case Role::Police: return std::min(tier + 1, 5u);
        case Role::Trader: case Role::Miner: case Role::None: return std::max(tier - 1, 1u);
        default: return tier;
        }
    }

}

unsigned ConquestSession::activeJobs() const {
    return static_cast<unsigned>(std::count_if(m_jobs.begin(), m_jobs.end(),
        [](const Job& job) { return job.accepted; }));
}

bool ConquestSession::acceptJob(std::uint32_t id) {
    const auto found = std::find_if(m_jobs.begin(), m_jobs.end(), [&](const Job& job) { return job.id == id; });
    if (m_mode != Mode::Docked || found == m_jobs.end() || found->accepted || found->offeredAt != m_dock)
        return false;
    if (activeJobs() >= MaxActiveJobs) return fail("TOO MANY ACTIVE JOBS");
    if (found->kind == JobKind::Deliver) {
        if (found->amount * CargoScale > cargoFree()) return fail("NOT ENOUGH CARGO SPACE FOR THE SHIPMENT");
        m_cargo[static_cast<std::size_t>(found->good)] += found->amount;
    }
    if (found->kind == JobKind::Escort) {
        if (m_world.escort(m_player)) return fail("YOU ARE ALREADY ESCORTING A CONVOY");
        if (!m_world.spawnWard(m_player, m_dock, found->destination)) return fail("NO CONVOY IS AVAILABLE");
        notify("THE CONVOY WAITS OUTSIDE FOR " + std::to_string(static_cast<int>(EscortWaitSeconds / 60)) + " MIN. FLY TO IT AND CHOOSE ESCORT.", 0);
    }
    found->accepted = true;
    m_message = "JOB ACCEPTED";
    // Goods already in the hold count straight away.
    deliverJobs();
    return true;
}

unsigned ConquestSession::consigned(Good good) const {
    unsigned amount = 0;
    for (const auto& job : m_jobs)
        if (job.accepted && job.kind == JobKind::Deliver && job.good == good) amount += job.amount;
    return amount;
}

bool ConquestSession::wantedHere(Good good) const {
    return m_mode == Mode::Docked && !m_virtualBase && std::any_of(m_jobs.begin(), m_jobs.end(), [&](const Job& job) {
        return job.kind == JobKind::Collect && job.good == good && job.destination == m_dock;
    });
}

bool ConquestSession::abandonJob(std::uint32_t id) {
    const auto found = std::find_if(m_jobs.begin(), m_jobs.end(), [&](const Job& job) { return job.id == id; });
    if (m_mode != Mode::Docked || found == m_jobs.end() || !found->accepted) return false;
    const auto job = *found;
    m_message = "JOB GIVEN UP.";
    if (job.kind == JobKind::Deliver) {
        // Other shipments of the same good keep theirs.
        const unsigned others = consigned(job.good) - job.amount;
        auto& held = m_cargo[static_cast<std::size_t>(job.good)];
        const unsigned back = std::min(job.amount, held - std::min(held, others));
        held -= back;
        const auto owed = std::min(m_credits, (job.amount - back) * goodInfo(job.good).basePrice * 2);
        if (owed) {
            m_credits -= owed;
            m_message += " YOU PAID " + std::to_string(owed) + " CR FOR THE MISSING CARGO.";
        } else {
            m_message += " THE SHIPMENT WAS RETURNED.";
        }
    }
    m_jobs.erase(found);
    m_world.adjustStanding(m_player, job.issuer, -4.0f);
    if (job.kind == JobKind::Escort) m_world.abortEscort(m_player);
    refillOffers(job.offeredAt);
    return true;
}

// Job pay grows with the player's net worth, so a rich fleet still finds work worth taking.
std::uint32_t ConquestSession::scaleReward(std::uint32_t reward) const {
    double worth = m_credits;
    for (const auto& ship : m_ships) worth += shipValue(ship);
    return static_cast<std::uint32_t>(std::lround(reward * std::clamp(std::sqrt(worth / 3000.0), 1.0, 6.0)));
}

void ConquestSession::refillOffers(NodeId node) {
    const auto* offerer = m_world.node(node);
    const FactionId issuer = offerer ? ruler(*offerer) : 0;
    // Nobody sends a pilot to a secret base: players do not know it, and the client is not even told of it.
    const auto reachable = [&](const Node& target) {
        return target.trades && target.id != node && (!target.hidden || target.revealed);
    };
    std::vector<NodeId> traders;
    for (const auto& entry : m_world.nodes())
        if (reachable(entry.second)) traders.push_back(entry.first);
    const auto offered = [&] {
        return static_cast<unsigned>(std::count_if(m_jobs.begin(), m_jobs.end(),
            [&](const Job& job) { return job.offeredAt == node && !job.accepted; }));
    };
    const auto type = offerer ? offerer->base : BaseType::Outpost;
    // Hubs post the most work, mostly hauling; military bases want hunters.
    const unsigned slots = type == BaseType::Hub ? 6 : type == BaseType::Settlement ? 4 : type == BaseType::Outpost ? 2 : OffersPerStation;
    const unsigned deliverShare = type == BaseType::Hub ? 85 : type == BaseType::Military ? 30 : 67;
    // Relief offers that outlived their cause are withdrawn.
    m_jobs.erase(std::remove_if(m_jobs.begin(), m_jobs.end(), [&](const Job& job) {
        if (job.accepted || job.offeredAt != node) return false;
        const auto* target = m_world.node(job.destination);
        return job.kind == JobKind::Blockade && (!target || !target->blockaded);
    }), m_jobs.end());
    // The base with the most strain among the others: relief and escort work goes there.
    NodeId strained = 0;
    float strain = 0.3f;
    for (const auto& entry : m_world.nodes())
        if (reachable(entry.second) && entry.second.pressure >= strain) { strained = entry.first; strain = entry.second.pressure; }
    const auto sane = [](Good good, Good fallback) { return good == Good::Contraband ? fallback : good; };
    while (offered() < slots && !traders.empty()) {
        Job job;
        job.id = m_nextJob++;
        job.offeredAt = node;
        job.issuer = issuer;
        const auto* hot = strained ? m_world.node(strained) : nullptr;
        const bool blockaded = hot && hot->blockaded && !std::any_of(m_jobs.begin(), m_jobs.end(),
            [&](const Job& other) { return other.kind == JobKind::Blockade && other.destination == strained; });
        if (blockaded && !criminal(issuer) && m_random() % 100 < 50) {
            // Somebody has to break the blockade, and it pays a lot more than ordinary hunting.
            FactionId blockader = 0;
            for (const auto& entry : m_world.fleets())
                if (!entry.second.docked && glm::length(entry.second.position - hot->position) < 0.5f && !entry.second.player &&
                    m_world.atWar(hot->owner, entry.second.faction)) blockader = majorFaction(entry.second.faction);
            if (blockader) {
                job.kind = JobKind::Blockade;
                job.faction = blockader;
                job.destination = strained;
                job.amount = 1 + m_random() % 2;
                job.reward = scaleReward(static_cast<std::uint32_t>((job.amount * 300 + 150) * (2.0f + hot->pressure)));
                m_jobs.push_back(job);
                continue;
            }
        }
        if (hot && m_random() % 100 < 12) {
            // A risky run: the convoy pays for company.
            job.kind = JobKind::Escort;
            job.destination = strained;
            job.reward = scaleReward(static_cast<std::uint32_t>(220 + 400 * hot->pressure));
            m_jobs.push_back(job);
            continue;
        }
        if (m_random() % 100 < deliverShare) {
            job.good = static_cast<Good>(m_random() % LegalGoodCount);
            if (offerer && offerer->pressure >= 0.3f && m_random() % 100 < 60) job.good = sane(offerer->worst, job.good);
            const bool collect = m_random() % 100 < 30;
            // A base asks for what it is short of, not for what fills its stores.
            for (int tries = 0; collect && offerer && tries < 6 && offerer->market.shortage(job.good) <= 0; ++tries)
                job.good = static_cast<Good>(m_random() % LegalGoodCount);
            if (collect) {
                // Get X of Y: the goods can be bought elsewhere or looted from convoys.
                job.kind = JobKind::Collect;
                job.amount = 6 + m_random() % 7;
                job.destination = node;
                job.reward = scaleReward(job.amount * goodInfo(job.good).basePrice * 2 + 120);
                if (offerer) job.reward = static_cast<std::uint32_t>(job.reward * (1.0f + 1.5f * offerer->pressure));
            } else {
                job.kind = JobKind::Deliver;
                job.amount = 3 + m_random() % 5;
                job.destination = traders[m_random() % traders.size()];
                // Relief: goods for a strained base pay up to 2.5x.
                const auto* target = m_world.node(job.destination);
                if (strained && m_random() % 100 < 50) {
                    job.destination = strained;
                    target = hot;
                }
                if (target && target->pressure >= 0.3f && m_random() % 100 < 70) job.good = sane(target->worst, job.good);
                job.reward = scaleReward(job.amount * goodInfo(job.good).basePrice * 2 + 80);
                if (target) job.reward = static_cast<std::uint32_t>(job.reward * (1.0f + 1.5f * target->pressure));
            }
        } else if (criminal(issuer)) {
            // Outlaws want convoys of the lawful factions robbed.
            std::vector<FactionId> victims;
            for (const auto major : majorFactions())
                if (!criminal(major)) victims.push_back(major);
            job.kind = JobKind::Raid;
            job.faction = victims[m_random() % victims.size()];
            job.amount = 2 + m_random() % 2;
            job.reward = scaleReward(job.amount * 450 + 200);
        } else {
            // The issuer wants its enemies hunted; anybody may want criminals gone.
            std::vector<FactionId> enemies;
            for (const auto major : majorFactions())
                if (major != majorFaction(issuer) && hostileValue(factionRelation(issuer, major))) enemies.push_back(major);
            if (enemies.empty()) enemies = {faction::Outlaws};
            job.faction = enemies[m_random() % enemies.size()];
            if (criminal(job.faction)) {
                job.kind = JobKind::SearchDestroy;
                job.amount = 1 + m_random() % 2;
                job.reward = scaleReward(job.amount * 900 + 300);
            } else {
                job.kind = JobKind::Bounty;
                job.amount = 2 + m_random() % 3;
                job.reward = scaleReward(job.amount * 350 + 150);
            }
        }
        m_jobs.push_back(job);
    }
}

void ConquestSession::deliverJobs() {
    for (auto it = m_jobs.begin(); it != m_jobs.end();) {
        // The convoy sails on without a player who is docked; the job is over.
        if (it->accepted && it->kind == JobKind::Escort && !m_world.escort(m_player)) {
            const auto origin = it->offeredAt;
            it = m_jobs.erase(it);
            refillOffers(origin);
            continue;
        }
        auto& held = m_cargo[static_cast<std::size_t>(it->good)];
        const bool haul = it->kind == JobKind::Deliver || it->kind == JobKind::Collect;
        // The shipments of other jobs do not count towards a collection.
        const unsigned usable = it->kind == JobKind::Collect ? sellable(it->good) : held;
        if (!it->accepted || !haul || it->destination != m_dock || usable < it->amount) {
            ++it;
            continue;
        }
        held -= it->amount;
        m_credits += it->reward;
        m_world.adjustStanding(m_player, it->issuer, 4.0f);
        earnRenown(HaulRenown);
        m_message = std::string(it->kind == JobKind::Collect ? "COLLECTION" : "DELIVERY") + " COMPLETE: +" + std::to_string(it->reward) + " CREDITS";
        const auto origin = it->offeredAt;
        it = m_jobs.erase(it);
        refillOffers(origin);
    }
}
std::string ConquestSession::advanceJobs(JobKind kind, FactionId faction, unsigned count) {
    std::string paid;
    for (auto it = m_jobs.begin(); it != m_jobs.end();) {
        if (it->accepted && it->kind == kind && it->faction == faction) {
            it->progress += count;
            if (it->progress >= it->amount) {
                m_credits += it->reward;
                m_world.adjustStanding(m_player, it->issuer, 6.0f);
                earnRenown(FightRenown);
                paid += std::string(kind == JobKind::Raid ? " RAID PAID: +" : " BOUNTY PAID: +") + std::to_string(it->reward) + ".";
                const auto origin = it->offeredAt;
                it = m_jobs.erase(it);
                refillOffers(origin);
                continue;
            }
        }
        ++it;
    }
    return paid;
}

void ConquestSession::rollLoot(const FleetShips& destroyed, FactionId faction) {
    m_loot.clear();
    std::vector<std::string> found;
    unsigned rescued = 0;
    for (const auto& ship : destroyed) {
        const auto tier = lootTier(ship.hull, faction);
        const auto fit = newShip(ship.hull, ship.loadout);
        // Only what the ship carried can drop, and only if its parts survived the fight.
        const unsigned loss = 50 + m_random() % 51;
        const auto survives = [&] { return m_random() % 100 >= loss * 80 / 100; };
        const bool cruiser = hullInfo(ship.hull).archetype == std::string("Battleship");
        const auto drop = [&](Item item, unsigned chance) {
            if (m_random() % 100 >= chance || !survives()) return;
            item.mk = static_cast<std::uint8_t>(std::max(1u, tier - m_random() % 2));
            if (cruiser && m_random() % 100 < 15) item.mk = gear::MaxMk;
            m_items.push_back(sizedFor(item, fit.hull));
            found.push_back(itemLabel(item.kind, item.id, item.mk));
        };
        for (const auto weapon : fit.weapons) if (weapon) drop({Item::Weapon, weapon, 1}, 20);
        if (fit.shield) drop({Item::Shield, fit.shield, 1}, 12);
        drop({Item::Reactor, fit.energy, 1}, 8);
        // Mods drop only from items that carried one.
        auto carried = [&](const Gear& g) {
            if (!g.mod || m_random() % 100 >= 25 || !survives()) return;
            m_items.push_back({Item::Mod, g.mod, 1});
            found.push_back(itemLabel(Item::Mod, g.mod, 1));
        };
        for (std::size_t i = 0; i < fit.weapons.size(); ++i) if (fit.weapons[i]) carried(fit.weaponGear[i]);
        carried(fit.shieldGear);
        carried(fit.energyGear);
        // A survivor of a wrecked ship asks to be taken on, without a fee.
        if (m_random() % 100 < 10 && m_rescued.size() < MaxRescued) {
            const auto need = crewRequired(hullInfo(ship.hull).archetype);
            std::vector<std::uint8_t> roles;
            for (std::size_t role = 0; role < CrewRoleCount; ++role) if (need[role]) roles.push_back(static_cast<std::uint8_t>(role));
            const auto role = static_cast<CrewRole>(roles[m_random() % roles.size()]);
            m_rescued.push_back(recruit(role, static_cast<std::uint32_t>((m_random() & 0x7fffffffu) | 0x80000000u)));
            ++rescued;
        }
    }
    // Convoys carry cargo that fits whatever room the hold has left; the hold is shared with the captives below.
    if (convoyRole(faction)) {
        for (const auto& ship : destroyed) {
            if (m_random() % 100 >= 75) continue;
            const auto good = static_cast<Good>(m_random() % LegalGoodCount);
            const unsigned room = cargoFree() / CargoScale;
            const unsigned units = std::min(room, std::max(1u, hullInfo(ship.hull).cargo * (30 + m_random() % 31) / 100));
            if (!units) continue;
            m_cargo[static_cast<std::size_t>(good)] += units;
            found.push_back(std::to_string(units) + " " + goodInfo(good).name);
        }
    }
    // Survivors of the destroyed crews are taken prisoner, as many as the hold has room for.
    unsigned captured = 0, escaped = 0;
    if (majorFaction(faction) != PlayerFaction) {
        for (const auto& ship : destroyed) {
            if (m_random() % 100 >= 40) continue;
            const unsigned crew = hullInfo(ship.hull).cargo >= 30 ? 2u : 1u;
            for (unsigned i = 0; i < crew; ++i) {
                if (cargoFree() < CaptiveSpace * CargoScale) { ++escaped; continue; }
                ++m_captives[majorFaction(faction)];
                ++captured;
            }
        }
    }
    if (found.empty() && !rescued && !captured && !escaped) return;
    m_loot = " LOOT:";
    for (std::size_t i = 0; i < found.size(); ++i) m_loot += (i ? ", " : " ") + found[i];
    if (captured || escaped) {
        m_loot += std::string(found.empty() ? " " : ", ") + std::to_string(captured) + " CAPTIVE(S)";
        if (escaped) m_loot += " (" + std::to_string(escaped) + " ESCAPED: NO ROOM)";
    }
    if (rescued && (captured || escaped || !found.empty())) m_loot += ",";
    if (rescued) m_loot += std::string(" ") + std::to_string(rescued) + " SURVIVOR(S) OFFER TO JOIN AT THE BAR";
    m_loot += ".";
}


}
