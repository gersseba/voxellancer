#include "voxelcollisionaccumulator.h"

#include <map>
#include <unordered_set>

#include "worldobject/worldobject.h"


struct WorldObjectPair {
    WorldObjectPair(WorldObject *a, WorldObject *b) {
        if(a < b) {
            this->a = a;
            this->b = b;
        }
        else {
            this->a = b;
            this->b = a;
        }
    }

    bool operator<(const WorldObjectPair& other) const {
        return a < other.a ? true : other.a < a ? false : b < other.b;
    }

    WorldObject *a;
    WorldObject *b;
};


void VoxelCollisionAccumulator::parse(std::list<VoxelCollision>& voxelCollisions) {
    std::map<WorldObjectPair, WorldObjectCollision*> collisionByPair;
    std::unordered_set<WorldObject*> known;

    m_worldObjectCollisions.clear();
    m_worldObjects.clear();

    for (VoxelCollision& voxelCollision : voxelCollisions) {
        const WorldObjectPair pair(voxelCollision.a().worldObject(), voxelCollision.b().worldObject());
        WorldObjectCollision*& collision = collisionByPair[pair];
        if (!collision) {
            // As the collision names them: the pair itself is ordered by address, which differs between runs.
            m_worldObjectCollisions.emplace_back(
                voxelCollision.a().worldObject(), voxelCollision.b().worldObject());
            collision = &m_worldObjectCollisions.back();
        }
        collision->addVoxelCollision(voxelCollision);

        for (WorldObject* object : {voxelCollision.a().worldObject(), voxelCollision.b().worldObject()})
            if (known.insert(object).second) m_worldObjects.push_back(object);
    }
}

void VoxelCollisionAccumulator::applyOnCollsionHooks(){
    for (WorldObject* object : m_worldObjects){
        object->onCollision();
    }
}

std::list<WorldObjectCollision>& VoxelCollisionAccumulator::worldObjectCollisions() {
    return m_worldObjectCollisions;
}
