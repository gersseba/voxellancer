#pragma once

#include <glm/glm.hpp>

#include "property/property.h"

#include "display/rendering/visuals.h"


class VoxelCluster;
class VoxelTreeNode;
class WorldObject;
class Sphere;

class Voxel {
public:
    Voxel(const glm::ivec3& cell, uint32_t color = 0xFFFFFF, float density = defaultDensity(), float hp = defaultHp(), float emissiveness = 0);
    Voxel(const Voxel& other);
    virtual ~Voxel();

    const glm::ivec3 &cell() const;

    glm::vec3 position() const;

    VoxelTreeNode *voxelTreeNode();
    void setVoxelTreeNode(VoxelTreeNode* voxelTreeNode);

    virtual void addToCluster(VoxelCluster *cluster);
    virtual void addToObject(WorldObject *object);

    virtual Visuals visuals() const;

    float hp() const;
    float maxHP() const;
    void applyDamage(float deltaHp);
    // Rescales the current and maximum hit points, e.g. to tune a whole ship's durability.
    void scaleHP(float factor);

    virtual float damageForwardingDestructionDamage();

    float density() const;
    void setColor(uint32_t color) { m_visuals.setColor(color); }
    bool armored() const { return m_armored; }
    void setArmored(bool armored) { m_armored = armored; }

    // These hooks apply only for WorldObjects and do not need to be called by pure VoxelClusters
    virtual void onRemoval();
    virtual void onDestruction();



protected:
    // Tells the object this voxel belongs to, if any, that its hit points changed.
    void onHPChanged();

    glm::ivec3 m_gridCell;
    VoxelTreeNode *m_voxelTreeNode;
    Visuals m_visuals;
    float m_hp;
    float m_maxHp;
    float m_density;
    bool m_armored = false;

    static Property<float>* s_defaultDensity;
    static Property<float>* s_defaultHp;

    static float defaultDensity();
    static float defaultHp();
};
