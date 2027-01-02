#include "damager.h"

#include <algorithm>
#include <limits>

#include <glow/logging.h>

#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "geometry/sphere.h"

#include "voxel/voxel.h"
#include "voxel/voxelclusterbounds.h"

#include "worldobject/ship.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"

#include "utils/cellorder.h"
#include "world/world.h"
#include "world/worldlogic.h"
#include "world/helper/damageimpact.h"

#ifndef VOXELLANCER_HEADLESS_SERVER
#include "player.h"
#include "voxeleffect/combateffects.h"
#endif


Damager::Damager(World& world) :
    m_world(world),
    m_playerShipUndestroyable("general.playerShipUndestroyable")
{
}

bool Damager::canDamage(WorldObject& object) const {
    if (object.info().invulnerable()) return false;
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (m_playerShipUndestroyable && m_world.hasPresentation() &&
        m_world.player().ship() == &object) return false;
#endif
    return true;
}

void Damager::applyDamages(std::list<DamageImpact> &damageImpacts) {
    m_deadlyDamageImpacts.clear();
    m_deadVoxels.clear();

    for(DamageImpact &damageImpact : damageImpacts) {
        if (!canDamage(*damageImpact.worldObject())) continue;

        const float incomingDamage = damageImpact.damage();
        if (!damageImpact.resolvedProjectile()) applyShields(damageImpact);
        if (incomingDamage > 0 && !damageImpact.lingering())
            damageImpact.worldObject()->components().noteShipHit(m_world.deltaSec());
        const float absorbedDamage = incomingDamage - damageImpact.damage();
        if (absorbedDamage > 0.0f && m_world.worldLogic().shieldHitEventReplicationEnabled()) {
            const glm::vec3 localCell(
                damageImpact.voxel()->cell());
            const Sphere boundsSphere =
                damageImpact.worldObject()->bounds().sphere(
                    damageImpact.worldObject()->transform());
            const glm::vec3 localCenter =
                damageImpact.worldObject()->transform().inverseApplyTo(
                    boundsSphere.position());
            glm::vec3 localImpactPosition = localCell;
            Ship* ship = dynamic_cast<Ship*>(damageImpact.worldObject());
            glm::vec3 localNormal = localCell - localCenter;
            if (glm::length(localNormal) < 0.001f) {
                localNormal = glm::vec3(0.0f, 1.0f, 0.0f);
            } else {
                localNormal = glm::normalize(localNormal);
            }
            if (ship != nullptr &&
                ship->shieldType() == ShieldType::Sphere) {
                localImpactPosition = localCenter + localNormal *
                    (boundsSphere.radius() /
                        damageImpact.worldObject()->transform().scale() +
                     0.08f);
            } else {
                localImpactPosition += localNormal * 0.8f;
            }
            m_world.worldLogic().recordShieldHit(*damageImpact.worldObject(), damageImpact.voxel()->cell(),
                localImpactPosition, 0xffffff, absorbedDamage);
        }
        if(damageImpact.damage() == 0) {
            continue;
        }

#ifndef VOXELLANCER_HEADLESS_SERVER
        if (m_world.hasPresentation() && m_world.player().ship() == damageImpact.worldObject())
            m_world.combatEffects().kick(std::min(0.6f,damageImpact.damage()/80.0f) * m_world.combatEffects().settings.value(
                CombatEffectSettings::Global,CombatEffectSettings::HullKick));
#endif
        Voxel *voxel = damageImpact.voxel();

        voxel->applyDamage(damageImpact.damage());

        if(voxel->hp() <= 0) {
            m_deadlyDamageImpacts.push_back(damageImpact);
            m_deadVoxels.push_back(voxel);

            auto& modification = m_modificationByObject[damageImpact.worldObject()];
            if (!modification) {
                m_worldObjectModifications.emplace_back(damageImpact.worldObject());
                modification = &m_worldObjectModifications.back();
            }
            modification->removedVoxel(voxel->cell());
        }
    }
}

void Damager::applyShieldContact(WorldObject& object, float damage, glm::vec3 position) {
    if (damage <= 0 || !canDamage(object)) return;
    const float overflow = object.components().compensateDamage(damage);
    object.components().noteShipHit(m_world.deltaSec());
    const float absorbed = damage-overflow;
    if (absorbed <= 0 || !m_world.worldLogic().shieldHitEventReplicationEnabled()) return;
    const auto local = object.transform().inverseApplyTo(position);
    glm::ivec3 cell(0);
    float nearest = std::numeric_limits<float>::max();
    for (const auto& entry : object.voxelMap()) {
        const auto offset = glm::vec3(entry.first)-local;
        const float distance = glm::dot(offset,offset);
        if (distance < nearest || (distance == nearest && cellLess(entry.first, cell))) {
            nearest = distance;
            cell = entry.first;
        }
    }
    m_world.worldLogic().recordShieldHit(object, cell, local, 0xffffff, absorbed);
}

std::list<DamageImpact> &Damager::deadlyDamageImpacts() {
    return m_deadlyDamageImpacts;
}

std::list<Voxel*> &Damager::deadVoxels() {
    return m_deadVoxels;
}

std::list<WorldObjectModification>& Damager::worldObjectModifications() {
    return m_worldObjectModifications;
}

void Damager::reset() {
    m_modificationByObject.clear();
    m_worldObjectModifications.clear();
}

void Damager::applyShields(DamageImpact& damageImpact) {
    const Ship* ship = dynamic_cast<const Ship*>(damageImpact.worldObject());
    if (ship != nullptr && ship->shieldType() == ShieldType::None) {
        return;
    }
    damageImpact.setDamage(damageImpact.worldObject()->components().compensateDamage(damageImpact.damage()));
}
