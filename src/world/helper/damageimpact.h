#pragma once

#include <glm/glm.hpp>


class Voxel;
class WorldObject;

class DamageImpact {
public:
    DamageImpact(WorldObject* worldObject, Voxel* voxel, const glm::vec3& damageVec,
        float fieldOfDamage, bool resolvedProjectile = false);
    bool resolvedProjectile() const { return m_resolvedProjectile; }
    // A splash impact already spread its damage, so its dead voxels do not forward any leftover.
    bool noForward() const { return m_noForward; }
    void setNoForward() { m_noForward = true; }
    // Damage over time is no new hit: it neither holds up a broken shield nor triggers what reacts to hits.
    bool lingering() const { return m_lingering; }
    void setLingering() { m_lingering = true; }

    WorldObject* worldObject();
    const WorldObject* worldObject() const;

    Voxel* voxel();
    const Voxel* voxel() const;

    glm::vec3 damageVec() const;

    float damage() const;
    void setDamage(float damage);

    float fieldOfDamage() const;

    void add(const DamageImpact& damageImpact);


protected:
    WorldObject* m_worldObject;
    Voxel* m_voxel;
    glm::vec3 m_direction;
    float m_damage;
    float m_fieldOfDamage;
    bool m_resolvedProjectile;
    bool m_noForward = false;
    bool m_lingering = false;

    void makeUniform();
};

