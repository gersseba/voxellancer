#pragma once

#include <functional>
#include <unordered_set>
#include <vector>
#include <set>

#include "worldtreehint.h"


class AbstractShape;
class CollisionFilter;
class Voxel;
class WorldObject;
class WorldTree;
class WorldTreeNode;
class WorldTreeGeode;

class WorldTreeQuery {
public:
    WorldTreeQuery(WorldTree* worldTree, const AbstractShape* shape, const WorldTreeHint& hint = WorldTreeHint(), const CollisionFilter* collisionFilter = nullptr);

    bool areGeodesNear();

    // Every geode once, in the order of the tree: what follows from it must not depend on memory addresses.
    std::vector<WorldTreeGeode*> nearGeodes();

    bool areVoxelsIntersecting();
    std::unordered_set<Voxel*> intersectingVoxels();

    std::unordered_set<WorldObject*> intersectingWorldObjects();
    bool anyIntersectingWorldObject(const std::function<bool(WorldObject*)>& predicate);


protected:
    WorldTree* m_worldTree;
    WorldTreeHint m_hint;
    const CollisionFilter* m_collisionFilter;
    const AbstractShape* m_shape;
    bool m_queryInterrupted;

    WorldTreeNode* getQueryRoot(WorldTreeNode* node = nullptr) const;
    void query(WorldTreeNode* node, const std::function<void(WorldTreeGeode*)>& onGeodeInteraction);
};
