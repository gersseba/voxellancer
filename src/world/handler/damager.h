#pragma once

#include <list>
#include <unordered_map>

#include "world/helper/damageimpact.h"
#include "world/helper/worldobjectmodification.h"

#include "property/property.h"


class WorldObject;
class World;

class Damager
{
public:
    explicit Damager(World& world);

    bool canDamage(WorldObject& object) const;
    void applyDamages(std::list<DamageImpact> &damageImpacts);
    void applyShieldContact(WorldObject& object, float damage, glm::vec3 position);
    void reset();

    std::list<DamageImpact> &deadlyDamageImpacts();
    std::list<Voxel*>& deadVoxels();
    std::list<WorldObjectModification>& worldObjectModifications();


protected:
    World& m_world;
    std::list<DamageImpact> m_deadlyDamageImpacts;
    std::list<Voxel*> m_deadVoxels;
    // One entry per damaged object, in the order they were first hit.
    std::list<WorldObjectModification> m_worldObjectModifications;
    std::unordered_map<WorldObject*, WorldObjectModification*> m_modificationByObject;

    void applyShields(DamageImpact& damageImpact);

    Property<bool> m_playerShipUndestroyable;
};
