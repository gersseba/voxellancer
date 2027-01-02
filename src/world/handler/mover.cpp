#include "mover.h"
#include "hullpenetration.h"
#include "physics/impactfeel.h"
#include "damageimpactgenerator.h"
#include "splash.h"
#ifndef VOXELLANCER_HEADLESS_SERVER
#include "voxeleffect/combateffects.h"
#endif

#include <vector>
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <unordered_set>
#include <glow/logging.h>

#include "benchmark/benchmarkprofiler.h"
#include "collision/collisiondetector.h"
#include "collision/collisionfilter.h"
#include "equipment/gear.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/weapons/projectile.h"
#include "geometry/sphere.h"
#include "geometry/aabb.h"
#include "utils/cellorder.h"
#include "voxel/voxel.h"
#include "voxel/voxelclusterbounds.h"
#include "world/god.h"
#include "world/world.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/ship.h"
#include "physics/physics.h"
#include "worldtree/worldtreegeode.h"
#include "worldtree/worldtreequery.h"
#include "geometry/capsule.h"
#include "geometry/segment.h"
#include "voxel/voxeltreequery.h"
#include "world/worldlogic.h"
#include "world/helper/damageimpact.h"

namespace {
    // Pushes and turns the target by an impulse that acts at the point.
    // spin scales how much of the push turns the target.
    void applyImpulse(WorldObject& target, const glm::vec3& impulse, const glm::vec3& point, float spin = 1) {
        const auto old = target.physics().speed();
        const float radius = target.bounds().sphere(target.transform()).radius();
        const float inertia = target.physics().mass() * std::max(1.0f, radius * radius);
        target.physics().setSpeed(
            Speed(old.directional() + impulse / target.physics().mass(),
                  old.angular() + glm::cross(point - target.position(), impulse) / inertia * spin));
    }
}

Mover::Mover(World& world):
    m_world(world)
{
}

void Mover::moveWorldObjects(float deltaSec) {
    m_voxelCollisions.clear();
    m_previousShieldContacts.swap(m_currentShieldContacts);
    m_currentShieldContacts.clear();
    m_tickAccelerations.clear();
    m_shieldHullImpacts.clear();
    m_tickDuration = deltaSec;
    // By id: who moves first must not depend on where the objects lie in memory.
    std::vector<WorldObject*> objects;
    objects.reserve(m_world.worldObjects().size());
    for (const auto& entry : m_world.worldObjectsById()) objects.push_back(entry.second);
    for (auto* object : objects) {
        m_tickAccelerations.emplace(object,object->physics().acceleration().directional());
        if (object->objectType() != WorldObjectType::Bullet)
            object->physics().prepareMove(deltaSec);
    }
    std::vector<std::pair<WorldObject*, glm::vec3>> projectileStartPositions;

    for (WorldObject *worldObject : objects) {
        if (worldObject->objectType() == WorldObjectType::Bullet) {
            continue;
        }
        if (worldObject->objectType() == WorldObjectType::Rocket) {
            projectileStartPositions.emplace_back(
                worldObject, worldObject->transform().position());
        }
        std::list<VoxelCollision>* collisionsPointer = nullptr;
        if (worldObject->objectType() == WorldObjectType::Rocket) {
            BenchmarkCpuScope scope(BenchmarkMetric::ProjectileMovement);
            collisionsPointer = &worldObject->physics().movePrepared(deltaSec,this);
        } else {
            collisionsPointer = &worldObject->physics().movePrepared(deltaSec,this);
        }
        std::list<VoxelCollision>& collisions = *collisionsPointer;
        m_voxelCollisions.splice(m_voxelCollisions.end(), collisions);
    }

    interceptShieldHits(projectileStartPositions);
}

Mover::ContactPair Mover::contactPair(WorldObject& a, WorldObject& b) const {
    return std::minmax(entityIdKey(m_world.entityId(&a).value()), entityIdKey(m_world.entityId(&b).value()));
}

std::optional<std::pair<WorldObject*,ShieldContact>> Mover::findShieldContact(
    WorldObject& moving, const Transform& start, const Transform& end,
    const std::vector<WorldTreeGeode*>& candidates) {
    if (moving.objectType() == WorldObjectType::Bullet ||
        moving.objectType() == WorldObjectType::Rocket) return std::nullopt;
    std::optional<std::pair<WorldObject*,ShieldContact>> first;
    for (auto* candidate : candidates) {
        auto* other = candidate->worldObject();
        if (other->objectType() == WorldObjectType::Bullet ||
            other->objectType() == WorldObjectType::Rocket) continue;
        const auto contact = sweepShieldContact(moving,start,end,*other);
        if (!contact) continue;
        if (!first || contact->time < first->second.time ||
            (contact->time == first->second.time &&
             contactPair(moving,*other) < contactPair(moving,*first->first)))
            first = std::make_pair(other,*contact);
    }
    return first;
}

void Mover::resolveShieldContact(WorldObject& moving, WorldObject& other, const ShieldContact& contact) {
    const auto pair = contactPair(moving,other);
    const auto key = entityIdKey(m_world.entityId(&moving).value());
    const unsigned signature = key == pair.first
        ? (contact.movingShield ? 1u : 0u) | (contact.otherShield ? 2u : 0u)
        : (contact.movingShield ? 2u : 0u) | (contact.otherShield ? 1u : 0u);
    if (!m_currentShieldContacts.emplace(pair,signature).second) return;
    const float massA = moving.physics().mass(), massB = other.physics().mass();
    if (massA <= 0 || massB <= 0) return;
    const auto normal = contact.normal;
    const auto speedA = moving.physics().speed(), speedB = other.physics().speed();
    const auto armA = contact.point-moving.position(), armB = contact.point-other.position();
    const auto pointSpeedA = speedA.directional()+glm::cross(speedA.angular(),armA);
    const auto pointSpeedB = speedB.directional()+glm::cross(speedB.angular(),armB);
    const float closing = std::max(0.0f,glm::dot(pointSpeedA-pointSpeedB,normal));
    const float elasticity = glm::clamp(Property<float>("physics.elasticity").get(),0.0f,1.0f);
    const float radiusA = moving.bounds().sphere(moving.transform()).radius();
    const float radiusB = other.bounds().sphere(other.transform()).radius();
    const float inertiaA = 0.4f*massA*std::max(radiusA*radiusA,1e-4f);
    const float inertiaB = 0.4f*massB*std::max(radiusB*radiusB,1e-4f);
    const auto torqueA = glm::cross(armA,normal), torqueB = glm::cross(armB,normal);
    const float reducedMass = 1.0f/(1.0f/massA+1.0f/massB+
        glm::dot(torqueA,torqueA)/inertiaA+glm::dot(torqueB,torqueB)/inertiaB);
    const auto previous = m_previousShieldContacts.find(pair);
    const float impact = previous != m_previousShieldContacts.end() && previous->second == signature ? 0.0f :
        0.5f*reducedMass*closing*closing*(1-elasticity*elasticity)*0.5f;
    const float pressure = 0.5f*m_tickDuration*(
        massA*std::max(0.0f,glm::dot(m_tickAccelerations.at(&moving),normal)) +
        massB*std::max(0.0f,-glm::dot(m_tickAccelerations.at(&other),normal)));
    const float damage = impact+pressure;
    const float impulse = (1+elasticity)*reducedMass*closing;
    moving.physics().setSpeed(Speed(speedA.directional()-normal*(impulse/massA),
        speedA.angular()-torqueA*(impulse/inertiaA)));
    other.physics().setSpeed(Speed(speedB.directional()+normal*(impulse/massB),
        speedB.angular()+torqueB*(impulse/inertiaB)));
    if (contact.movingShield)
        m_world.worldLogic().damageShieldContact(moving,damage,contact.point);
    else if (contact.movingVoxel && damage > 0)
        m_shieldHullImpacts.push_back({&moving,contact.movingVoxel->cell(),-normal,damage,other.collisionFieldOfDamage()});
    if (contact.otherShield)
        m_world.worldLogic().damageShieldContact(other,damage,contact.point);
    else if (contact.otherVoxel && damage > 0)
        m_shieldHullImpacts.push_back({&other,contact.otherVoxel->cell(),normal,damage,moving.collisionFieldOfDamage()});
}

void Mover::applyShieldHullImpacts() {
    for (const auto& impact : m_shieldHullImpacts) {
        if (auto* voxel = impact.object->voxel(impact.cell)) {
            std::list<DamageImpact> impacts;
            impacts.emplace_back(impact.object,voxel,impact.direction*impact.damage,impact.fieldOfDamage);
            m_world.worldLogic().processDamageImpacts(std::move(impacts));
        }
    }
    m_shieldHullImpacts.clear();
}

void Mover::moveProfiledProjectiles(float deltaSec) {
    BenchmarkCpuScope scope(BenchmarkMetric::BulletMovement);
    std::vector<Projectile *> projectiles;
    for (const auto &entry : m_world.worldObjectsById()) {
        if (entry.second->objectType() == WorldObjectType::Bullet)
            projectiles.push_back(static_cast<Projectile *>(entry.second));
    }
    // The bounds enclose each voxel's half-width of 0.5; a hull shield is 0.75 wide on every axis.
    m_shieldMargin = 0;
    for (auto *ship : m_world.ships())
        m_shieldMargin = std::max(m_shieldMargin, 0.5f * ship->transform().scale());
    for (auto *projectile : projectiles)
        moveProfiledProjectile(*projectile, deltaSec);
}

std::vector<Mover::ProjectileContact> Mover::projectileContacts(
    Projectile &projectile, const glm::vec3 &start, const glm::vec3 &end) {
    const IAABB broadphase(glm::ivec3(glm::floor(glm::min(start, end) - m_shieldMargin)),
                           glm::ivec3(glm::ceil(glm::max(start, end) + m_shieldMargin)));
    const auto candidates = WorldTreeQuery(&m_world.worldTree(), &broadphase,
                                           projectile.collisionDetector().geode()->hint(),
                                           &projectile.collisionFilter())
                                .nearGeodes();
    std::vector<ProjectileContact> contacts;
    for (auto *candidate : candidates) {
        auto *object = candidate->worldObject();
        if (object->objectType() == WorldObjectType::Bullet ||
            object->objectType() == WorldObjectType::Rocket || object->voxelCount() == 0)
            continue;
        if (object->objectType() == WorldObjectType::Ship) {
            auto *ship = static_cast<Ship *>(object);
            for (const auto &slot : ship->components().shieldSlots()) {
                if (!slot->shield())
                    continue;
                glm::ivec3 cell(0);
                float t = 0;
                if (slot->shield()->intersectsSegment(*ship, ship->shieldType(), start, end, 0,
                                                      cell, t))
                    contacts.push_back({t, object, cell, slot->shield().get()});
            }
        }
        const auto localStart = object->transform().inverseApplyTo(start);
        const auto localEnd = object->transform().inverseApplyTo(end);
        const auto ray = Capsule::fromTo(start, end, 0.001f);
        const auto voxels =
            VoxelTreeQuery(&object->collisionDetector().voxelTree(), &ray).intersectingVoxels();
        for (auto *voxel : voxels) {
            float t = 0;
            if (segmentIntersectsVoxel(localStart, localEnd, voxel->cell(), 0.5f, t))
                contacts.push_back({t, object, voxel->cell(), nullptr});
        }
    }
    std::stable_sort(contacts.begin(), contacts.end(), [&](const ProjectileContact &a, const ProjectileContact &b) {
        if (a.time != b.time)
            return a.time < b.time;
        if (a.object != b.object)
            return entityIdKey(m_world.entityId(a.object).value()) <
                entityIdKey(m_world.entityId(b.object).value());
        if (a.shield != nullptr || b.shield != nullptr)
            return a.shield != nullptr && b.shield == nullptr;
        return cellLess(a.cell, b.cell);
    });
    return contacts;
}

void Mover::moveProfiledProjectile(Projectile &projectile, float deltaSec, unsigned impacts) {
    if (impacts >= 32) {
        glow::warning("Projectile traversal capped at 32 impacts in one tick.");
        projectile.onShieldImpact();
        return;
    }
    if (projectile.lifetime() <= 0 ||
        projectile.distanceTraveled >= projectile.profile.range - 1e-4f) {
        m_world.god().scheduleRemoval(&projectile);
        return;
    }
    deltaSec = std::min(deltaSec, projectile.lifetime());
    if (deltaSec <= 0)
        return;
    const auto &profile = projectile.profile;
    const auto start = projectile.position();
    const auto velocity = projectile.physics().speed().directional();
    if (glm::dot(velocity, velocity) < 1e-10f)
        return;
    const float relativeDistance = glm::length(velocity - projectile.launchVelocity) * deltaSec;
    const float remainingRange = std::max(0.0f, profile.range - projectile.distanceTraveled);
    const float portion =
        relativeDistance > 0 ? std::min(1.0f, remainingRange / relativeDistance) : 1;
    const auto end = start + velocity * (deltaSec * portion);
    const auto direction = glm::normalize(velocity);
    const auto contacts = projectileContacts(projectile, start, end);
    bool stopped = false;
    float finalParameter = 1;
    glm::vec3 remainingVelocity = velocity;
    glm::vec3 finalPosition = end;
    for (const auto &contact : contacts) {
        auto *target = contact.object;
        auto found = target->voxelMap().find(contact.cell);
        if (!contact.shield && found == target->voxelMap().end())
            continue;
        if (projectile.shotRecord) projectile.shotRecord->recordHit(target);
        const auto point = glm::mix(start, end, contact.time);
        if (!projectile.impactCalibrated) {
            if (profile.physical) {
                const auto relative = velocity - target->physics().speed().directional();
                projectile.impactBudget *=
                    glm::dot(relative, relative) / (profile.speed * profile.speed);
            }
            projectile.impactBudget *= gear::rangeDamage(projectile.mod, profile.range > 0
                ? (projectile.distanceTraveled + relativeDistance * portion * contact.time) / profile.range : 0);
            projectile.impactCalibrated = true;
        }
        const float incomingBudget = projectile.impactBudget;
        const auto targetVelocity = target->physics().speed().directional();
        const auto transferMomentum = [&](float outgoingBudget) {
            if (!profile.physical || target->physics().mass() <= 0 || incomingBudget <= 0)
                return;
            const auto nextVelocity =
                targetVelocity + (remainingVelocity - targetVelocity) *
                                     std::sqrt(std::max(0.0f, outgoingBudget / incomingBudget));
            applyImpulse(*target, profile.mass * (remainingVelocity - nextVelocity), point);
            remainingVelocity = nextVelocity;
        };
        // The push of a hit, by what it did: the harder the shot, the further the target is shoved along it.
        const auto push = [&](float damage, float scale) {
            const auto& feel = ImpactFeel::get();
            const float mass = target->physics().mass();
            if (profile.physical || mass <= 0 || scale <= 0 || damage < feel.minDamage) return;
            auto impulse = glm::normalize(direction) * (damage * scale);
            const float change = glm::length(impulse) / mass;
            if (change > feel.maxPush) impulse *= feel.maxPush / change;
            applyImpulse(*target, impulse, point, feel.spin);
        };
        if (!m_world.worldLogic().canDamage(*target)) {
            stopped = true;
        } else if (contact.shield && projectile.mod == gear::Mod::BurrowFuse) {
            stopped = true;     // it only works inside a hull
        } else if (contact.shield) {
            const float incoming = profile.shield * projectile.impactBudget;
            const float overflow = contact.shield->compensate(incoming);
            if (incoming > 0) target->components().noteShipHit(m_world.deltaSec());
            projectile.impactBudget = overflow / profile.shield;
            push(incoming - overflow, ImpactFeel::get().shieldPush);
            if (incoming > overflow)
                m_world.worldLogic().recordShieldHit(*target, contact.cell,
                    target->transform().inverseApplyTo(point), projectile.impactColor(), incoming - overflow);
            stopped = projectile.impactBudget <= 1e-6f;
            transferMomentum(stopped ? 0 : projectile.impactBudget);
        } else {
            const float budgetBefore = projectile.impactBudget;
            push(profile.normal * budgetBefore, ImpactFeel::get().hullPush);
            m_world.worldLogic().recordProjectileImpact(projectile,point,-direction,
                target->transform().scale()*gear::tierSize(projectile.mk));
#ifndef VOXELLANCER_HEADLESS_SERVER
            if (m_world.hasPresentation()) {
                if (const auto effect = CombatEffectSettings::gun(projectile.info().definitionKey()))
                    m_world.combatEffects().impact(*effect,point,-direction,
                        target->transform().scale()*gear::tierSize(projectile.mk));
            }
#endif
            std::list<DamageImpact> impacts;
            if (gear::disrupts(projectile.mod)) {
                disrupt(*target, projectile.mod, projectile.disruption);
            } else if (profile.isBlast) {
                // Area damage: one shared splash, see splash.h.
                splash::Params blast;
                blast.point = point;
                blast.direction = direction;
                blast.hitCell = contact.cell;
                blast.damage = profile.normal * budgetBefore;
                blast.armorScale = profile.normal > 0 ? profile.armor / profile.normal : 1.0f;
                blast.radius = profile.radius;
                blast.coneDegrees = profile.propagationAngle;
                blast.carry = profile.propagationFraction;
                if (projectile.mod == gear::Mod::BurrowFuse) splash::burrow(*target, blast, gear::BurrowDepth);
                impacts = splash::spread(target, blast, true, false);
            } else {
                impacts = penetrateHull(*target, *found->second, profile, budgetBefore, point, direction);
            }
            auto& afflictions = m_world.worldLogic().afflictions();
            for (auto& impact : impacts) {
                const auto cell = impact.voxel()->cell();
                if (projectile.mod == gear::Mod::Painter) {
                    if (afflictions.painted(*target, cell))
                        impact.setDamage(std::min(impact.damage() * gear::PaintBonus, impact.voxel()->hp()));
                    afflictions.paint(*target, cell);
                } else if (projectile.mod == gear::Mod::Corrosive) {
                    afflictions.corrode(*target, cell, impact.damage() * gear::CorrosionShare);
                }
            }
            projectile.impactBudget = 0;
            stopped = true;
            transferMomentum(0);
            m_world.worldLogic().processDamageImpacts(std::move(impacts));
        }
        if (stopped) {
            finalPosition = point;
            finalParameter = contact.time;
            break;
        }
        if (profile.physical) {
            projectile.distanceTraveled += relativeDistance * portion * contact.time;
            projectile.updateTransformAndGeode(point, projectile.orientation());
            projectile.physics().setSpeed(
                Speed(remainingVelocity, projectile.physics().speed().angular()));
            moveProfiledProjectile(projectile, deltaSec * (1 - portion * contact.time),
                                   impacts + 1);
            return;
        }
    }
    projectile.distanceTraveled += relativeDistance * portion * finalParameter;
    projectile.updateTransformAndGeode(finalPosition, projectile.orientation());
    if (profile.physical && !stopped) {
        projectile.physics().setSpeed(
            Speed(remainingVelocity, projectile.physics().speed().angular()));
    }
    if (stopped)
        projectile.onShieldImpact();
    else if (projectile.distanceTraveled >= profile.range - 1e-4f)
        m_world.god().scheduleRemoval(&projectile);
}

std::list<VoxelCollision> &Mover::voxelCollisions() {
    return m_voxelCollisions;
}

void Mover::interceptShieldHits(
    const std::vector<std::pair<WorldObject*, glm::vec3>>&
        projectileStartPositions
) {
    if (projectileStartPositions.empty()) {
        return;
    }

    float maximumShieldRadius = 0.0f;
    for (Ship* object : m_world.ships()) {
        if (object->shieldType() == ShieldType::None) {
            continue;
        }
        for (const std::shared_ptr<ShieldSlot>& slot :
            object->components().shieldSlots()) {
            if (slot && slot->shield() && !slot->shield()->depleted()) {
                const Sphere boundSphere =
                    object->bounds().sphere(object->transform());
                maximumShieldRadius = std::max(maximumShieldRadius,
                    glm::length(
                        boundSphere.position() - object->transform().position()) +
                        boundSphere.radius());
                break;
            }
        }
    }

    std::unordered_set<WorldObject*> interceptedProjectiles;
    for (const auto& startEntry : projectileStartPositions) {
        WorldObject* projectileObject = startEntry.first;
        WorldTreeGeode* projectileGeode =
            projectileObject->collisionDetector().geode();
        if (projectileGeode == nullptr || maximumShieldRadius <= 0.0f) {
            continue;
        }

        const glm::vec3 start = startEntry.second;
        const glm::vec3 end = projectileObject->transform().position();
        const float projectileRadius =
            projectileObject->bounds().sphere(projectileObject->transform()).radius();
        const float broadphaseRadius = maximumShieldRadius + projectileRadius;
        const glm::vec3 lower = glm::min(start, end) -
            glm::vec3(broadphaseRadius);
        const glm::vec3 upper = glm::max(start, end) +
            glm::vec3(broadphaseRadius);
        const IAABB phaseAABB(
            glm::ivec3(glm::floor(lower)),
            glm::ivec3(glm::ceil(upper)));
        const auto candidates = WorldTreeQuery(
            projectileObject->collisionDetector().worldTree(),
            &phaseAABB,
            projectileGeode->hint(),
            &projectileObject->collisionFilter()).nearGeodes();

        Shield* hitShield = nullptr;
        WorldObject* protectedObject = nullptr;
        glm::ivec3 impactCell(0);
        float earliestHit = std::numeric_limits<float>::max();
        for (WorldTreeGeode* candidate : candidates) {
            WorldObject* object = candidate->worldObject();
            Ship* ship = dynamic_cast<Ship*>(object);
            if (ship == nullptr ||
                ship->shieldType() == ShieldType::None ||
                !projectileObject->collisionFilter().isCollideableWith(
                    &object->collisionFilter())) {
                continue;
            }
            for (const std::shared_ptr<ShieldSlot>& slot :
                object->components().shieldSlots()) {
                if (!slot || !slot->shield()) {
                    continue;
                }
                glm::ivec3 candidateCell(0);
                float hitParameter = 0.0f;
                Shield& shield = *slot->shield();
                if (shield.intersectsSegment(
                        *ship,
                        ship->shieldType(),
                        start,
                        end,
                        projectileRadius,
                        candidateCell,
                        hitParameter) &&
                    hitParameter < earliestHit) {
                    hitShield = &shield;
                    protectedObject = object;
                    impactCell = candidateCell;
                    earliestHit = hitParameter;
                }
            }
        }
        if (hitShield == nullptr) {
            continue;
        }

        const bool damageable = m_world.worldLogic().canDamage(*protectedObject);
        // A burrowing rocket only works inside a hull: the shield stops it and takes nothing.
        const bool harmless = static_cast<Projectile*>(projectileObject)->mod == gear::Mod::BurrowFuse;
        if (damageable && !harmless && !hitShield->registerHit()) continue;
        if (damageable && !harmless) protectedObject->components().noteShipHit(m_world.deltaSec());
        interceptedProjectiles.insert(projectileObject);
        const glm::vec3 impactPosition = glm::mix(start, end, earliestHit);
        const glm::vec3 localImpactPosition =
            protectedObject->transform().inverseApplyTo(impactPosition);
        Projectile* projectile =
            static_cast<Projectile*>(projectileObject);
        if (projectile->shotRecord) projectile->shotRecord->recordHit(protectedObject);
        const auto impactColor = projectile->impactColor();
        projectileObject->updateTransformAndGeode(
            impactPosition,
            projectileObject->orientation());
        projectile->onShieldImpact();
        if (damageable)
            m_world.worldLogic().recordShieldHit(
                *protectedObject, impactCell, localImpactPosition, impactColor, 1.0f);
    }

    if (!interceptedProjectiles.empty()) {
        m_voxelCollisions.remove_if(
            [&interceptedProjectiles](VoxelCollision& collision) {
                return interceptedProjectiles.count(
                        collision.a().worldObject()) != 0 ||
                    interceptedProjectiles.count(
                        collision.b().worldObject()) != 0;
            });
    }
}
