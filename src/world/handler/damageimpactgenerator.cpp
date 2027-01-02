#include "damageimpactgenerator.h"
#include "splash.h"

#include "collision/voxelcollision.h"

#include "physics/physics.h"

#include "voxel/voxel.h"

#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/worldobjectinfo.h"

#include "equipment/weapons/projectile.h"

#include "world/world.h"
#include "world/worldlogic.h"


void disrupt(WorldObject& target, gear::Mod mod, float disruption) {
    if (target.world() && !target.world()->worldLogic().canDamage(target)) return;
    if (mod == gear::Mod::IonWarhead) target.components().drainWeaponEnergy(disruption);
    else if (mod == gear::Mod::DriveScrambler) target.components().scrambleEngines(disruption);
}


DamageImpactGenerator::DamageImpactGenerator():
    m_elasticity("physics.elasticity")
{
}

void DamageImpactGenerator::parse(std::list<WorldObjectCollision>& worldObjectCollisions) {
    m_damageImpactAccumulator.clear();

    for(WorldObjectCollision& worldObjectCollision : worldObjectCollisions) {
        WorldObject* worldObjectA = worldObjectCollision.worldObjectA();
        WorldObject* worldObjectB = worldObjectCollision.worldObjectB();

        float m1 = worldObjectA->physics().mass() / worldObjectCollision.voxelCollisions().size();
        float m2 = worldObjectB->physics().mass() / worldObjectCollision.voxelCollisions().size();

        Transform targetTransformA = worldObjectA->physics().speed().moved(worldObjectA->transform(), 1.0f);
        Transform targetTransformB = worldObjectB->physics().speed().moved(worldObjectB->transform(), 1.0f);

        for(VoxelCollision& voxelCollision :  worldObjectCollision.voxelCollisions()) {
            glm::vec3 v1 = targetTransformA.applyTo(glm::vec3(voxelCollision.a().voxel()->cell())) - voxelCollision.a().voxel()->position();
            glm::vec3 v2 = targetTransformB.applyTo(glm::vec3(voxelCollision.b().voxel()->cell())) - voxelCollision.b().voxel()->position();

            float speedDiff = glm::length(v1 - v2);
            float freedEnergy = ((m1 * m2) / (2*(m1 + m2))) * (speedDiff * speedDiff) * (1.0f - m_elasticity * m_elasticity);

            // A warhead splashes instead of dealing collision energy (see below).
            const float warheadA = voxelCollision.b().worldObject()->warheadDamage();
            const float warheadB = voxelCollision.a().worldObject()->warheadDamage();
            const float energyA = freedEnergy/2;
            const float energyB = freedEnergy/2;

            if (warheadA <= 0 && voxelCollision.a().worldObject()->spawnState() != SpawnState::RemovalScheduled) {
                m_damageImpactAccumulator.parse(DamageImpact(voxelCollision.a().worldObject(),
                                                             voxelCollision.a().voxel(),
                                                             glm::normalize(v2 - v1) * energyA,
                                                             voxelCollision.b().worldObject()->collisionFieldOfDamage()));
            }
            if (warheadB <= 0 && voxelCollision.b().worldObject()->spawnState() != SpawnState::RemovalScheduled) {
                m_damageImpactAccumulator.parse(DamageImpact(voxelCollision.b().worldObject(),
                                                             voxelCollision.b().voxel(),
                                                             glm::normalize(v1 - v2) * energyB,
                                                             voxelCollision.a().worldObject()->collisionFieldOfDamage()));
            }
        }

        // One splash per struck object, centred on the first voxel the warhead touched.
        const auto splashOnto = [&](VoxelCollision& voxelCollision, bool onA) {
            auto& victim = onA ? voxelCollision.a() : voxelCollision.b();
            auto& striker = onA ? voxelCollision.b() : voxelCollision.a();
            const WorldObject* warhead = striker.worldObject();
            if (warhead->warheadDamage() <= 0 || victim.worldObject()->spawnState() == SpawnState::RemovalScheduled) return;
            const auto* rocket = warhead->objectType() == WorldObjectType::Rocket ? static_cast<const Projectile*>(warhead) : nullptr;
            // Disrupting warheads take something other than hull hit points.
            if (rocket && gear::disrupts(rocket->mod)) {
                disrupt(*victim.worldObject(), rocket->mod, rocket->disruption);
                return;
            }
            splash::Params blast;
            blast.point = victim.voxel()->position();
            blast.direction = warhead->physics().speed().directional() - victim.worldObject()->physics().speed().directional();
            blast.hitCell = victim.voxel()->cell();
            blast.damage = warhead->warheadDamage();
            blast.radius = warhead->splashRadius();
            if (rocket && rocket->mod == gear::Mod::BurrowFuse) splash::burrow(*victim.worldObject(), blast, gear::BurrowDepth);
            auto impacts = splash::spread(victim.worldObject(), blast, false, false);
            parse(impacts);
        };
        auto& first = worldObjectCollision.voxelCollisions().front();
        splashOnto(first, true);
        splashOnto(first, false);
    }
}

void DamageImpactGenerator::parse(std::list<DamageImpact>& damageImpacts) {
    for (DamageImpact& damageImpact : damageImpacts) {
          m_damageImpactAccumulator.parse(damageImpact);
    }
}

std::list<DamageImpact>& DamageImpactGenerator::damageImpacts() {
    return m_damageImpactAccumulator.accumulatables();
}

