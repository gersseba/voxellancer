#include "combatcontacts.h"

#include <cmath>

#include "ai/character.h"
#include "equipment/hardpoint.h"
#include "equipment/weapons/gun.h"
#include "factions/factionmatrix.h"
#include "factions/factionrelation.h"
#include "player.h"
#include "property/property.h"
#include "simulation/entitystate.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/voxelaimselection.h"
#include "voxel/voxelclusterbounds.h"
#include "world/world.h"
#include "worldobject/helper/hardpointaimhelper.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/worldobjectinfo.h"

using voxellancer::protocol::EntityId;
using voxellancer::protocol::EntitySnapshot;

glm::vec3 CombatShipDetails::cellPosition(const EntitySnapshot& ship, const glm::ivec3& cell) const {
    return ship.position + ship.orientation * ((glm::vec3(cell) - center) * ship.scale);
}

std::string combatContactName(const std::string& definitionKey) {
    return definitionKey.empty() ? "ENEMY" :
        Property<std::string>::get(definitionKey + ".general.contactName", "ENEMY");
}

std::optional<glm::vec3> combatLeadPoint(const std::vector<CombatGun>& guns,
    const EntitySnapshot& own, const EntitySnapshot& target, const CombatShipDetails& targetDetails) {
    if (!targetDetails.content) return std::nullopt;
    VoxelAimSelection selection(targetDetails.center);
    for (const auto& voxel : targetDetails.content->voxels) selection.consider(voxel.cell);
    if (!selection.cell()) return std::nullopt;
    const glm::vec3 targetPoint = targetDetails.cellPosition(target, *selection.cell());
    for (const auto& gun : guns) {
        const auto point = HardpointAimHelper::interceptPoint(gun.muzzle, targetPoint,
            target.directionalVelocity - own.directionalVelocity,
            gun.speed, gun.lifetime, gun.range, gun.spawnOffset);
        if (point && glm::dot(glm::normalize(*point - gun.muzzle), gun.direction) >=
            std::cos(gun.fieldOfAim)) return point;
    }
    return std::nullopt;
}

std::optional<CombatContacts> localCombatContacts(World& world) {
    Ship* ownShip = world.player().ship();
    const auto ownId = ownShip ? world.entityId(ownShip) : std::nullopt;
    if (!ownId) return std::nullopt;
    const auto contact = [](EntityId id, Ship& ship) {
        return CombatContact{entitySnapshot(id, ship), ship.info().definitionKey(),
            ship.bounds().sphere().radius()};
    };
    CombatContacts contacts{contact(*ownId, *ownShip), {}};
    for (Ship* ship : world.ships()) {
        if (ship == ownShip || world.factionMatrix().getRelationToPlayer(
                ship->character()->faction()).type() != FactionRelationType::Enemy) continue;
        const auto id = world.entityId(ship);
        if (!id) continue;
        contacts.hostiles.push_back(contact(*id, *ship));
        contacts.hostiles.back().snapshot.hostile = true;
    }
    return contacts;
}

std::optional<CombatShipDetails> localCombatShipDetails(World& world, EntityId id) {
    WorldObject* object = world.worldObject(id);
    if (!object) return std::nullopt;
    return CombatShipDetails{
        std::make_shared<voxellancer::protocol::EntityContentSnapshot>(entityContent(id, *object)),
        object->transform().center(), object->components().hasFiniteWeaponEnergy()};
}

std::vector<CombatGun> localCombatGuns(Ship& ship) {
    std::vector<CombatGun> guns;
    for (const auto& hardpoint : ship.components().hardpoints()) {
        const auto* gun = dynamic_cast<const Gun*>(hardpoint->weapon().get());
        if (!gun || !hardpoint->voxel()) continue;
        guns.push_back({hardpoint->voxel()->position(),
            ship.orientation() * glm::normalize(hardpoint->direction()), hardpoint->fieldOfAim(),
            gun->bulletSpeed(), gun->bulletLifetime(), gun->profile().range, gun->bulletSpawnOffset()});
    }
    return guns;
}
