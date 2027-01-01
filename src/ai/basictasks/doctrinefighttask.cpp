#include "doctrinefighttask.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include <glm/gtc/constants.hpp>

#include "ai/boardcomputer.h"
#include "ai/flightcontroller.h"
#include "benchmark/benchmarkprofiler.h"
#include "collision/collisionfilter.h"
#include "equipment/hardpoint.h"
#include "equipment/weapons/gun.h"
#include "geometry/sphere.h"
#include "physics/physics.h"
#include "utils/safenormalize.h"
#include "utils/worldobjectgeometryhelper.h"
#include "world/world.h"
#include "worldobject/helper/componentsinfo.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldtree/worldtreegeode.h"
#include "worldtree/worldtreequery.h"

namespace {
    const glm::vec3 Forward(0, 0, -1);
    constexpr std::uint32_t ReviewTicks = 30;
    // Ships that avoid the fight stay this close to where they started: nobody can leave a fight yet, and the
    // other side must be able to catch up.
    constexpr float Leash = 800.0f;
    // A gunship does not follow an enemy further than this from its ward.
    constexpr float WardLeash = 450.0f;
    constexpr float CoverSearch = 500.0f, SmallestCover = 20.0f;

    glm::vec3 velocityOf(const WorldObject& object) { return object.physics().speed().directional(); }
    glm::vec3 noseOf(const WorldObject& object) { return object.orientation() * Forward; }

    glm::vec3 limited(const glm::vec3& vector, float length) {
        const float current = glm::length(vector);
        return current > length ? vector * (length / current) : vector;
    }
}

DoctrineFightTask::DoctrineFightTask(BoardComputer* boardComputer, const std::vector<Handle<WorldObject>>& targets) :
    FightTaskImplementation(boardComputer, targets),
    m_doctrine(Doctrine::of(static_cast<Ship*>(boardComputer->worldObject())->shipClass())),
    m_pilot(PilotProfile::of(PilotRank::Regular))
{
}

bool DoctrineFightTask::isFinished() { return !inCombat(); }

std::size_t DoctrineFightTask::gunTargetLimit() const {
    return const_cast<DoctrineFightTask*>(this)->boardComputer()->worldObject()->components().gunTargetLimit();
}

bool DoctrineFightTask::splitsFire() const {
    return gunTargetLimit() > 1 && !(m_fleet && m_fleet->tactic() == FleetTactic::FocusFire);
}

void DoctrineFightTask::setPilot(PilotRank rank) { m_pilot = PilotProfile::of(rank); }

float DoctrineFightTask::random(float from, float to) const {
    return const_cast<DoctrineFightTask*>(this)->boardComputer()->randomFloat(from, to);
}

void DoctrineFightTask::begin() {
    m_begun = true;
    auto& ship = *boardComputer()->worldObject();
    m_home = ship.position();
    m_startVoxels = static_cast<float>(std::max<std::size_t>(1, ship.voxelCount()));
    m_boldness = random(0.85f, 1.15f);
    m_patience = random(0.85f, 1.15f);
    m_side = random(0, glm::two_pi<float>());
    m_drift = random(0, 1) < 0.5f ? -1.0f : 1.0f;
    m_time = random(0, 10);
    m_retreatBelow = m_pilot.breakOff * (m_fleet ? m_fleet->style().breakOff : 1.0f) * random(0.85f, 1.15f);
    measureGuns();
}

void DoctrineFightTask::measureGuns() {
    auto& components = boardComputer()->worldObject()->components();
    std::vector<std::pair<float, float>> guns;   // range, damage per second
    float total = 0;
    for (const auto& mount : components.hardpoints()) {
        const auto* gun = dynamic_cast<const Gun*>(mount->weapon().get());
        if (!gun) continue;
        const auto& profile = gun->profile();
        const float damage = (profile.normal + profile.shield + profile.armor + 0.01f) *
            static_cast<float>(profile.pellets) / std::max(0.05f, gun->cooldownTime());
        const float flown = gun->bulletSpeed() * gun->bulletLifetime();
        guns.emplace_back(profile.range > 0 ? std::min(profile.range, flown) : flown, damage);
        total += damage;
    }
    std::sort(guns.begin(), guns.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    m_gunRange = 500;
    float reached = 0;
    for (const auto& [range, damage] : guns) {
        reached += damage;
        m_gunRange = range;
        if (reached >= total / 2) break;
    }
    m_range = m_gunRange * m_doctrine.range * m_boldness * (m_fleet ? m_fleet->style().range : 1.0f);
    m_range = glm::clamp(m_range, 50.0f, 0.9f * m_gunRange);
}

float DoctrineFightTask::scoreOf(Ship& enemy, const FleetOrder& order) const {
    auto& self = *static_cast<Ship*>(const_cast<DoctrineFightTask*>(this)->boardComputer()->worldObject());
    const float distance = std::max(0.0f, WorldObjectGeometryHelper::sphereToSphereDistance(&self, &enemy));
    const float closeness = 200.0f / (200.0f + distance);
    float value = m_doctrine.preference[static_cast<std::size_t>(enemy.shipClass())];
    if (shieldsDown(enemy)) value *= 1.3f;
    if (threatens(enemy, self)) value *= 1.3f;
    const auto* ward = order.ward.get();
    if (ward && threatens(enemy, *ward)) value *= 1.6f;
    if (m_fleet) value /= 1.0f + 0.35f * static_cast<float>(m_fleet->attackers(&enemy, self));
    float score = closeness * std::pow(value, m_pilot.judgement);
    // No flickering between targets, and no dropping of a target that is right ahead.
    if (&enemy == m_primaryTarget.get()) score *= 1.25f;
    if (m_obeys && &enemy == order.target.get()) score *= 4.0f;
    return score;
}

void DoctrineFightTask::chooseTarget() {
    std::vector<std::pair<float, Ship*>> scored;
    for (auto& handle : m_targets)
        if (auto* ship = dynamic_cast<Ship*>(handle.get())) scored.emplace_back(scoreOf(*ship, m_order), ship);
    BenchmarkProfiler::instance().addCounter(BenchmarkCounter::PrimaryTargetCandidatesConsidered, scored.size());
    // Stable: equal scores keep the order of the targets, which does not depend on memory addresses.
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    Ship* chosen = scored.empty() ? nullptr : scored.front().second;
    if (!m_primaryTarget.valid() && scored.size() > 1 && scored[1].first > 0.9f * scored[0].first && random(0, 1) < 0.5f)
        chosen = scored[1].second;
    if (chosen != m_primaryTarget.get()) {
        setPrimaryTarget(chosen ? chosen->handle<WorldObject>() : Handle<WorldObject>());
        BenchmarkProfiler::instance().addCounter(BenchmarkCounter::PrimaryTargetSwitches);
        if (m_phase == Phase::Attack) m_phase = Phase::Approach;
    }

    // The guns may use as many targets as the ship has weapons officers; the primary comes first. Out of its reach
    // the single target of a small ship is whoever is in range.
    auto& self = *boardComputer()->worldObject();
    const float reach = componentsInfo().maxBulletRange();
    m_gunTargets.clear();
    const auto take = [&](Ship* ship) {
        if (ship && m_gunTargets.size() < gunTargetLimit() &&
                WorldObjectGeometryHelper::sphereToSphereDistance(&self, ship) < reach)
            m_gunTargets.push_back(ship->handle<WorldObject>());
    };
    take(chosen);
    for (const auto& entry : scored)
        if (entry.second != chosen) take(entry.second);
    if (m_gunTargets.empty() && chosen) m_gunTargets.push_back(chosen->handle<WorldObject>());
}

void DoctrineFightTask::updateThreat(float deltaSec) {
    const auto& self = *boardComputer()->worldObject();
    WorldObject* nearest = nullptr;
    float distance = std::numeric_limits<float>::max();
    for (auto& handle : m_targets) {
        auto* enemy = handle.get();
        if (!enemy || !threatens(*enemy, self)) continue;
        const float d = glm::distance(enemy->position(), self.position());
        if (d < distance) {
            distance = d;
            nearest = enemy;
        }
    }
    if (!nearest) {
        m_threat = Handle<WorldObject>();
        m_threatTime = 0;
        return;
    }
    if (!m_threat.valid()) m_reaction = m_pilot.reaction * random(0.75f, 1.25f);
    m_threat = nearest->handle<WorldObject>();
    m_threatTime += deltaSec;
}

void DoctrineFightTask::enter(Phase phase, float seconds) {
    m_phase = phase;
    m_phaseLeft = seconds;
}

DoctrineFightTask::View DoctrineFightTask::look() const {
    auto& computer = *const_cast<DoctrineFightTask*>(this)->boardComputer();
    View view;
    view.self = static_cast<Ship*>(computer.worldObject());
    view.target = static_cast<Ship*>(const_cast<DoctrineFightTask*>(this)->m_primaryTarget.get());
    view.position = view.self->position();
    view.toTarget = safeNormalize(view.target->position() - view.position, noseOf(*view.self));
    view.distance = WorldObjectGeometryHelper::sphereToSphereDistance(view.self, view.target);
    view.speed = flight::topSpeed(*view.self);
    view.nose = glm::dot(noseOf(*view.self), view.toTarget);
    return view;
}

void DoctrineFightTask::update(float deltaSec) {
    if (!m_begun) begin();
    m_time += deltaSec;
    if (m_fleet) {
        m_fleet->update(m_targets);
        m_order = m_fleet->orderFor(*static_cast<Ship*>(boardComputer()->worldObject()));
        // Whether a pilot follows is decided once per order, so nobody wavers.
        if (m_order.target.valid() && m_order.target.get() != m_ordered.get()) {
            m_ordered = m_order.target;
            m_obeys = random(0, 1) < m_pilot.discipline;
        }
    }
    if (updateTargets(ReviewTicks) || !m_primaryTarget.valid()) {
        measureGuns();
        chooseTarget();
        if (m_fleet) m_fleet->reportTarget(*static_cast<Ship*>(boardComputer()->worldObject()), m_primaryTarget.get());
        if (m_primaryTarget.valid() && m_doctrine.style == FlightStyle::Hauler) {
            auto* cover = findCover(look());
            m_cover = cover ? cover->handle<WorldObject>() : Handle<WorldObject>();
        }
    }
    if (!m_primaryTarget.valid()) {
        boardComputer()->setEngineState(EngineState());
        return;
    }
    updateThreat(deltaSec);
    m_phaseLeft -= deltaSec;
    if ((m_driftLeft -= deltaSec) <= 0) {
        m_driftLeft = random(6, 12) * m_patience;
        if (random(0, 1) < 0.5f) m_drift = -m_drift;
    }

    const View view = look();
    const bool cargo = isCargoClass(view.self->shipClass());
    const bool allOut = m_fleet && m_fleet->tactic() == FleetTactic::Swarm;
    // A damaged ship with friends leaves them the fight for a moment.
    const float hull = static_cast<float>(view.self->voxelCount()) / m_startVoxels;
    if (!cargo && !allOut && m_phase != Phase::Retreat && hull < m_retreatBelow && m_fleet && m_fleet->hasFriends(*view.self)) {
        m_retreatBelow = hull * 0.6f;
        enter(Phase::Retreat, random(6, 10));
    }
    if (m_phase == Phase::Retreat && m_phaseLeft <= 0) enter(Phase::Approach, 0);

    flight::Command command;
    const auto* ward = m_order.ward.get();
    if (!cargo && (m_phase == Phase::Retreat || (m_order.regroup && m_obeys))) {
        command.velocity = m_phase == Phase::Retreat ? flee(view)
            : limited(m_order.rally - view.position, view.speed);
    } else if (!cargo && m_order.formUp && ward && !m_threat.valid()) {
        const auto place = stationOf(m_order, static_cast<const Ship&>(*ward));
        command.velocity = limited(velocityOf(*ward) + (place - view.position) * 0.7f, view.speed);
        if (glm::distance(place, view.position) < 60) command.facing = view.toTarget;
    } else {
        // Cargo ships among themselves have nobody to run from; somebody has to end the fight.
        const bool harmless = cargo && std::all_of(m_targets.begin(), m_targets.end(), [](const auto& handle) {
            const auto* ship = dynamic_cast<const Ship*>(handle.get());
            return !ship || isCargoClass(ship->shipClass());
        });
        switch (harmless ? FlightStyle::HoldRange : m_doctrine.style) {
        case FlightStyle::Dogfight: command = dogfight(view); break;
        case FlightStyle::Passes: command = passes(view); break;
        case FlightStyle::AttackRun: command = attackRun(view); break;
        case FlightStyle::Escort: command = escort(view); break;
        case FlightStyle::HoldRange: command = holdRange(view); break;
        case FlightStyle::Anchor: command = anchor(view); break;
        case FlightStyle::Runner: command = runner(view); break;
        case FlightStyle::Hauler: command = hauler(view); break;
        }
    }
    // Dodging under fire, once the pilot has noticed.
    if (m_threatTime > m_reaction && m_doctrine.jink * m_pilot.jink > 0) {
        if ((m_jinkLeft -= deltaSec) <= 0) {
            m_jinkLeft = random(0.6f, 1.4f);
            m_jink = random(0, glm::two_pi<float>());
        }
        const auto line = safeNormalize(m_threat->position() - view.position, Forward);
        command.velocity += flight::sideOf(line, m_jink) * (0.35f * view.speed * m_doctrine.jink * m_pilot.jink);
    }
    if (glm::length(command.facing) > 0.001f) {
        // Every heading above follows the line to the target.
        const auto offset = view.target->position() - view.position;
        command.turn = glm::cross(offset, velocityOf(*view.target) - velocityOf(*view.self)) /
            std::max(900.0f, glm::dot(offset, offset));
    }
    command.velocity = flight::avoid(*view.self, command.velocity);
    command.bank = m_doctrine.bank;
    command.precision = m_pilot.precision;
    flight::steer(*boardComputer(), command);
}

glm::vec3 DoctrineFightTask::approach(const View& view) const {
    const float cruise = view.speed * m_doctrine.cruise;
    const float time = std::min(2.0f, view.distance / std::max(20.0f, cruise));
    const auto meeting = view.target->position() + velocityOf(*view.target) * time;
    // The detour shrinks on the way, which bends the course. A rookie flies straight in.
    const float side = m_order.flank && m_obeys ? m_order.side : m_side;
    const float detour = std::min(250.0f, 0.5f * std::max(0.0f, view.distance - 0.5f * m_range)) * m_pilot.pursuit;
    auto around = flight::sideOf(view.toTarget, side);
    around.y *= 0.5f;   // mostly in the plane of the fight
    return safeNormalize(meeting + around * detour - view.position, view.toTarget) * cruise;
}

glm::vec3 DoctrineFightTask::keepRange(const View& view, float range, float speed) const {
    return view.toTarget * glm::clamp((view.distance - range) * 0.6f, -speed, speed) +
        velocityOf(*view.target) * 0.5f;
}

glm::vec3 DoctrineFightTask::flee(const View& view) const {
    glm::vec3 away(0);
    for (const auto& handle : m_targets) {
        const auto* enemy = handle.get();
        if (!enemy) continue;
        const auto offset = view.position - enemy->position();
        away += offset / std::max(100.0f, glm::dot(offset, offset));
    }
    auto course = safeNormalize(glm::vec3(away.x, 0.4f * away.y, away.z), -view.toTarget);
    // Near the end of the leash the course bends around the fight instead of leaving it.
    const auto home = m_home - view.position;
    const float pull = glm::clamp((glm::length(home) - 0.6f * Leash) / (0.4f * Leash), 0.0f, 1.0f);
    if (pull > 0) {
        const auto homeward = safeNormalize(home, course);
        auto around = glm::cross(glm::vec3(0, 1, 0), homeward) * m_drift;
        course = safeNormalize(course * (1 - pull) + around * pull + homeward * (pull * pull * 0.8f), around);
    }
    return course * view.speed;
}

glm::vec3 DoctrineFightTask::inArena(const View& view, const glm::vec3& course) const {
    const auto home = m_home - view.position;
    const float pull = glm::clamp(glm::length(home) / Leash - 0.3f, 0.0f, 1.0f);
    return safeNormalize(glm::vec3(course.x, 0.5f * course.y, course.z) + safeNormalize(home, course) * pull, course);
}

glm::vec3 DoctrineFightTask::stationOf(const FleetOrder& order, const Ship& ward) const {
    return ward.position() + order.station;
}

// A turning fight: behind the target if the pilot knows how, then away and back in.
flight::Command DoctrineFightTask::dogfight(const View& view) {
    flight::Command command;
    const auto breakAway = [&] {
        // Across the line to the target, so that the nose leaves it quickly and the next attack comes from elsewhere.
        m_side = random(0, glm::two_pi<float>());
        m_course = safeNormalize(flight::sideOf(view.toTarget, m_side) - view.toTarget * random(0.1f, 0.7f) +
            noseOf(*view.self) * 0.4f, -view.toTarget);
        m_course = inArena(view, m_course);
        enter(Phase::Break, random(1, 2.2f) * m_patience);
    };
    if (m_phase == Phase::Extend || (m_phase == Phase::Break && (m_phaseLeft <= 0 || view.distance > 1.2f * m_range)))
        enter(Phase::Approach, 0);
    if (m_phase == Phase::Approach && view.distance < 1.5f * m_range) enter(Phase::Attack, random(4, 7) * m_patience);
    if (m_phase == Phase::Attack) {
        // Whoever sits behind the other can stay there, and a good pilot does; one under fire gives way.
        const bool timeUp = m_phaseLeft <= 0;
        if (view.distance < 15 || (m_threat.valid() && (timeUp || view.distance < 0.3f * m_range)) ||
                (timeUp && random(0, 1) > m_pilot.pursuit)) breakAway();
        else if (timeUp) m_phaseLeft = random(4, 7) * m_patience;
        else if (view.distance > 2.5f * m_range) enter(Phase::Approach, 0);
    }
    if (m_phase == Phase::Break) {
        command.velocity = m_course * view.speed;
        return command;
    }
    if (m_phase == Phase::Approach) {
        command.velocity = approach(view);
        if (view.distance < m_gunRange) command.facing = safeNormalize(command.velocity, view.toTarget) + view.toTarget;
        return command;
    }
    // Closing in on a curve towards the target's rear: two fighters that both try it end up in a turning fight.
    const auto targetVelocity = velocityOf(*view.target);
    const auto heading = glm::length(targetVelocity) > 15 ? glm::normalize(targetVelocity) : noseOf(*view.target);
    const auto free = flight::sideOf(view.toTarget, m_side);
    auto rear = -heading + view.toTarget * glm::dot(heading, view.toTarget);
    rear = safeNormalize(glm::mix(free, safeNormalize(rear, free), m_pilot.pursuit), free);
    // Behind a target that runs there is time to shoot, ahead of one that charges there is not.
    const float chased = glm::clamp(glm::dot(heading, view.toTarget), 0.0f, 1.0f);
    const float closing = glm::clamp((view.distance - 50 * chased) * 0.5f, 0.3f * view.speed * (1 - 2 * chased), 0.8f * view.speed);
    command.velocity = limited(targetVelocity * (0.3f + 0.7f * chased) + view.toTarget * closing +
        rear * (0.4f * view.speed * m_pilot.pursuit), view.speed);
    command.facing = view.toTarget + rear * (0.3f * m_pilot.pursuit);
    return command;
}

// Head-on at full speed, past the target, a long way out and back.
flight::Command DoctrineFightTask::passes(const View& view) {
    flight::Command command;
    if (m_phase == Phase::Extend && (m_phaseLeft <= 0 || view.distance > (m_range + 200) * m_patience)) {
        m_side = random(0, glm::two_pi<float>());
        enter(Phase::Approach, 0);
    }
    if (m_phase == Phase::Break) enter(Phase::Approach, 0);
    if (m_phase == Phase::Approach && view.distance < m_range) enter(Phase::Attack, 6);
    if (m_phase == Phase::Attack && (view.nose < 0.3f || view.distance < 20 || m_phaseLeft <= 0)) {
        m_course = safeNormalize(velocityOf(*view.self), noseOf(*view.self));
        m_course = inArena(view, m_course);
        enter(Phase::Extend, random(4, 6));
    }
    if (m_phase == Phase::Extend) {
        command.velocity = m_course * view.speed;
        return command;
    }
    if (m_phase == Phase::Approach) {
        command.velocity = approach(view);
        if (view.distance < m_gunRange) command.facing = view.toTarget;
        return command;
    }
    const float radii = flight::radius(*view.self) + flight::radius(*view.target);
    const auto lane = view.target->position() + flight::sideOf(view.toTarget, m_side) * (radii + 30);
    command.velocity = safeNormalize(lane - view.position, view.toTarget) * view.speed;
    command.facing = view.toTarget;
    return command;
}

// Approach, fire with the nose on the target, break off before the hulls meet, extend out of range, return.
flight::Command DoctrineFightTask::attackRun(const View& view) {
    flight::Command command;
    const auto breakOff = [&] {
        m_side = random(0, glm::two_pi<float>());
        m_course = safeNormalize(flight::sideOf(view.toTarget, m_side) - view.toTarget * random(0.4f, 0.9f), -view.toTarget);
        m_course = inArena(view, m_course);
        enter(Phase::Extend, random(2.5f, 4));
    };
    if (m_phase == Phase::Break) enter(Phase::Approach, 0);
    if (m_phase == Phase::Extend && (m_phaseLeft <= 0 || view.distance > 1.1f * m_gunRange)) enter(Phase::Approach, 0);
    if (m_phase == Phase::Approach && view.distance < 1.2f * m_range && view.nose > 0.8f)
        enter(Phase::Attack, random(4, 6) * m_patience);
    if (m_phase == Phase::Attack && (view.distance < 0.35f * m_range || m_phaseLeft <= 0)) breakOff();
    if (m_phase == Phase::Extend) {
        command.velocity = m_course * view.speed;
        return command;
    }
    if (m_phase == Phase::Approach) {
        command.velocity = approach(view);
        if (view.distance < 1.3f * m_range) command.facing = view.toTarget;
        return command;
    }
    command.velocity = view.toTarget * (0.6f * view.speed);
    command.facing = view.toTarget;
    return command;
}

// Between its ward and the enemy; without a ward a slow circle around the target, the side turned to it.
flight::Command DoctrineFightTask::escort(const View& view) {
    flight::Command command;
    if (const auto* ward = m_order.ward.get()) {
        const auto place = ward->position() +
            view.toTarget * (flight::radius(*ward) + flight::radius(*view.self) + 60);
        const bool near = glm::distance(view.target->position(), ward->position()) < WardLeash + m_range;
        if (!near || glm::distance(view.position, ward->position()) > WardLeash) {
            command.velocity = limited(velocityOf(*ward) + (place - view.position) * 0.7f, view.speed);
            if (view.distance < m_gunRange) command.facing = view.toTarget;
            return command;
        }
    }
    if (view.distance > 1.4f * m_range) {
        command.velocity = approach(view);
        if (view.distance < m_gunRange) command.facing = view.toTarget;
        return command;
    }
    const auto around = flight::sideOf(view.toTarget, 0) * m_drift;
    // Sideways engines are weak: to open the range it turns its side further and flies out of the circle.
    const float crowded = glm::clamp(1 - view.distance / m_range, 0.0f, 1.0f);
    command.velocity = keepRange(view, m_range, 0.5f * view.speed) + around * (0.6f * view.speed);
    command.facing = view.toTarget + around * (0.35f + 0.5f * crowded);
    return command;
}

// At its range with the nose on the enemy, drifting a little; backs off when rushed.
flight::Command DoctrineFightTask::holdRange(const View& view) {
    flight::Command command;
    if (view.distance > 1.3f * m_range) {
        command.velocity = approach(view);
        if (view.distance < m_gunRange) command.facing = view.toTarget;
        return command;
    }
    const float off = view.distance - m_range;
    // Inside a band around its range it only drifts.
    const float band = 0.12f * m_range;
    const float correction = off > band ? off - band : off < -band ? off + band : 0;
    command.velocity = view.toTarget * glm::clamp(correction * 0.5f, -view.speed, view.speed) +
        flight::sideOf(view.toTarget, 0) * (m_drift * 0.15f * view.speed);
    command.facing = view.toTarget;
    return command;
}

// Forward until the guns reach, then a fortress that only turns.
flight::Command DoctrineFightTask::anchor(const View& view) {
    flight::Command command;
    if (view.distance > m_range) command.velocity = view.toTarget * (m_doctrine.cruise * view.speed);
    command.facing = view.toTarget;
    return command;
}

// Runs on a weaving course. Now and then it turns on a pursuer, which also brings it back into reach.
flight::Command DoctrineFightTask::runner(const View& view) {
    flight::Command command;
    if (m_phase == Phase::Approach || m_phase == Phase::Break) enter(Phase::Extend, random(9, 15) * m_patience);
    else if (m_phase == Phase::Extend && m_phaseLeft <= 0) enter(Phase::Attack, random(5, 8));
    else if (m_phase == Phase::Attack && (m_phaseLeft <= 0 || view.distance < 60)) enter(Phase::Extend, random(9, 15) * m_patience);
    if (m_phase == Phase::Attack) {
        command.velocity = view.distance > m_range ? approach(view)
            : view.toTarget * (0.5f * view.speed) + flight::sideOf(view.toTarget, 0) * (m_drift * 0.25f * view.speed);
        command.facing = view.toTarget;
        return command;
    }
    const auto course = flee(view);
    const auto weave = flight::sideOf(safeNormalize(course, Forward), 0.5f * std::sin(0.7f * m_time));
    command.velocity = safeNormalize(course + weave * (0.7f * view.speed * std::sin(2.2f * m_time)), course) * view.speed;
    return command;
}

// Leaves steadily. Whoever gets into range meets the guns while the ship keeps backing away.
flight::Command DoctrineFightTask::hauler(const View& view) {
    flight::Command command;
    if (view.distance < m_range) {
        command.facing = view.toTarget;
        command.velocity = flee(view) * 0.3f;
        return command;
    }
    if (const auto* cover = m_cover.get()) {
        const auto behind = safeNormalize(cover->position() - view.target->position(), -view.toTarget);
        const auto place = cover->position() + behind * (flight::radius(*cover) + flight::radius(*view.self) + 30);
        command.velocity = limited(place - view.position, m_doctrine.cruise * view.speed);
        if (glm::length(command.velocity) < 15) command.facing = view.toTarget;
        return command;
    }
    command.velocity = flee(view) * m_doctrine.cruise;
    return command;
}

WorldObject* DoctrineFightTask::findCover(const View& view) const {
    CollisionFilter filter(view.self, 0);
    filter.setCollideableWith(WorldObjectType::Other, true);
    const Sphere area(view.position, CoverSearch);
    WorldObject* best = nullptr;
    float nearest = std::numeric_limits<float>::max();
    for (auto* geode : WorldTreeQuery(&view.self->world()->worldTree(), &area, WorldTreeHint(), &filter).nearGeodes()) {
        auto* object = geode->worldObject();
        if (!object || flight::radius(*object) < SmallestCover) continue;
        const float distance = glm::distance(object->position(), view.position);
        // Not one that lies towards the enemy.
        if (distance > CoverSearch || distance > glm::distance(object->position(), view.target->position())) continue;
        if (distance < nearest) {
            nearest = distance;
            best = object;
        }
    }
    return best;
}
