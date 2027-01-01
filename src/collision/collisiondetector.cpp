#include "collisiondetector.h"

#include <vector>

#include "voxel/voxeltreenode.h"

#include "worldtree/worldtree.h"
#include "worldtree/worldtreegeode.h"
#include "worldtree/worldtreequery.h"

#include "worldobject/worldobject.h"
#include "geometry/sphere.h"
#include "voxel/voxeltree.h"
#include "collisionfilter.h"
#include "voxel/voxelclusterbounds.h"
#include "equipment/weapons/projectile.h"
#include "shieldcontact.h"


CollisionDetector::CollisionDetector(WorldObject& worldObject) :
    m_voxelTree(new VoxelTree(&worldObject)),
    m_worldTree(nullptr),
    m_geode(nullptr),
    m_worldObject(worldObject)
{
}

CollisionDetector::~CollisionDetector() {
    delete m_geode;
}

void CollisionDetector::addVoxel(Voxel* voxel) {
    m_voxelTree->insert(voxel);
}

void CollisionDetector::removeVoxel(Voxel* voxel) {
    m_voxelTree->remove(voxel);
}

VoxelTree& CollisionDetector::voxelTree() {
    return *m_voxelTree;
}

WorldTreeGeode *CollisionDetector::geode() {
    return m_geode;
}

void CollisionDetector::setGeode(WorldTreeGeode *geode) {
    m_geode = geode;
}

void CollisionDetector::setWorldTree(WorldTree* worldTree) {
    m_worldTree = worldTree;
}

WorldTree* CollisionDetector::worldTree() {
    return m_worldTree;
}

void CollisionDetector::updateGeode() {
    if(m_geode != nullptr) {
        assert(m_worldTree);

        m_geode->setAABB(m_worldObject.bounds().aabb());
        m_worldTree->aabbChanged(m_geode);
    }
}

std::list<VoxelCollision>& CollisionDetector::checkCollisions() {
    assert(m_geode != nullptr);

    m_collisions.clear();

    IAABB worldObjectAABB = m_worldObject.bounds().aabb();
    std::vector<WorldTreeGeode*> possibleColliders = WorldTreeQuery(m_worldTree, &worldObjectAABB, m_geode->hint(), &m_worldObject.collisionFilter()).nearGeodes();

    checkCollisions(possibleColliders);

    return m_collisions;
}


std::list<VoxelCollision>& CollisionDetector::checkCollisions(const std::vector<WorldTreeGeode*>& possibleColliders) {
    const Sphere ownSphere = m_worldObject.bounds().sphere(m_worldObject.transform());
    for (WorldTreeGeode* possibleCollider : possibleColliders) {
        assert(possibleCollider->worldObject() != nullptr);
        WorldObject* other = possibleCollider->worldObject();
        // These spheres enclose all voxels tightly, unlike the ones at the root of the voxel trees.
        const Sphere otherSphere = other->bounds().sphere(other->transform());
        constexpr float RoundingMargin = 0.01f;
        if (glm::distance(ownSphere.position(), otherSphere.position()) >
            ownSphere.radius() + otherSphere.radius() + RoundingMargin) continue;
        const auto* projectile = dynamic_cast<const Projectile*>(other);
        const auto* selfProjectile = dynamic_cast<const Projectile*>(&m_worldObject);
        // Bullets are traced by Mover::moveProfiledProjectiles instead.
        if (other->objectType() == WorldObjectType::Bullet ||
            m_worldObject.objectType() == WorldObjectType::Bullet) continue;
        if ((selfProjectile && hasSphericalShield(*other)) ||
            (projectile && hasSphericalShield(m_worldObject))) continue;

        assert(m_worldObject.collisionFilter().isCollideableWith(&other->collisionFilter()));
        checkCollisions(m_voxelTree->root(), other->collisionDetector().voxelTree().root());
    }

    return m_collisions;
}

std::list<VoxelCollision>& CollisionDetector::lastCollisions() {
    return m_collisions;
}

void CollisionDetector::reset() {
    m_collisions.clear();
}

void CollisionDetector::checkCollisions(VoxelTreeNode* nodeA, VoxelTreeNode* nodeB) {
    const Sphere& sphereA = nodeA->sphere();
    const Sphere& sphereB = nodeB->sphere();
    if (sphereA.intersects(sphereB)) descendIntersecting(nodeA, sphereA, nodeB, sphereB);
}

void CollisionDetector::descendIntersecting(
    VoxelTreeNode* nodeA, const Sphere& sphereA, VoxelTreeNode* nodeB, const Sphere& sphereB) {
    if (nodeA->isLeaf() && nodeB->isLeaf()) {
        if (nodeA->isVoxel() && nodeB->isVoxel()) {
            m_collisions.push_back(VoxelCollision(VoxelCollisionParticipant(nodeA->voxelTree()->worldObject(), nodeA->voxel()), VoxelCollisionParticipant(nodeB->voxelTree()->worldObject(), nodeB->voxel())));
        }
        return;
    }

    const bool splitB = nodeA->isLeaf() || (!nodeB->isLeaf() && sphereA.radius() < sphereB.radius());
    VoxelTreeNode* nodeToSplit = splitB ? nodeB : nodeA;
    VoxelTreeNode* otherNode = splitB ? nodeA : nodeB;
    const Sphere& otherSphere = splitB ? sphereA : sphereB;

    for (VoxelTreeNode* subnode : nodeToSplit->subnodes()) {
        const Sphere& subnodeSphere = subnode->sphere();
        if (subnodeSphere.intersects(otherSphere)) {
            descendIntersecting(subnode, subnodeSphere, otherNode, otherSphere);
        }
    }
}
