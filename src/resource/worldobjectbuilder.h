#pragma once

#include <string>


class Bullet;
class Rocket;
class Ship;
class VoxelCluster;
class World;
class WorldObject;
class WorldObjectComponents;

/**
 *  Sets up WorldObject by the settings provided by properties
 */
class WorldObjectBuilder {
public:
    WorldObjectBuilder(const std::string& name);
    WorldObjectBuilder(const std::string& name, World& world);

    WorldObject* build();

    Bullet* buildBullet();
    Rocket* buildRocket();
    Ship* buildShip();

    /**
     * Path of the voxel cluster file a definition refers to. Ships keep their cluster
     * in data/worldobjects/ships/<name>/; other objects use data/voxelcluster/.
     */
    static std::string clusterPath(const std::string& definition);
    // Faction roster a ship belongs to (`faction` in [general]). "legacy" marks ships
    // outside every roster; the conquest campaign must not use them.
    static std::string faction(const std::string& definition);
    // Purpose of a ship (`archetype` in [general], see shiparchetype.h); empty if unset.
    static std::string archetype(const std::string& definition);
    WorldObject* buildWorldObject();
    void restoreMissingVoxels(WorldObject& object);



protected:
    std::string m_name;
    World* m_world = nullptr;

    template<typename T, typename... Args>
    T* makeWorldObject(Args&&... args);

    void setupVoxelCluster(WorldObject* worldObject);
    void setupComponents(WorldObjectComponents& components);
    void setupHardpoints(WorldObjectComponents& components);
    void setupEngineSlots(WorldObjectComponents& components);
    void setupShieldSlots(WorldObjectComponents& components);


    /**
     * Little hack method that ensures all hardpoints and engine-points are equipped
     * with something
     */
    void equipSomehow(WorldObject* worldObject);
};
