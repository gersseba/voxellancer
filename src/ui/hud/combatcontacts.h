#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "protocol/serverprotocol.h"
#include "worldobject/helper/hardpointaimhelper.h"

class Ship;
class World;

// The combat HUD's view of the fight. Networked games fill it from server snapshots, local ones
// from the world; markers, lead cue, module legend and target list only use this form.
struct CombatContact {
    voxellancer::protocol::EntitySnapshot snapshot;
    std::string definitionKey; // Empty until the ship's content arrived.
    float radius = 0;
    unsigned pilotMarks = 0; // See EntityContentSnapshot.
};

struct CombatContacts {
    CombatContact own;
    std::vector<CombatContact> hostiles;
    std::vector<CombatContact> allies;
};

// The costlier part, only needed for the own ship and the selected target.
struct CombatShipDetails {
    std::shared_ptr<const voxellancer::protocol::EntityContentSnapshot> content;
    glm::vec3 center{0.0f}; // Cell that sits at the snapshot's position.
    bool hasEnergy = true;

    glm::vec3 cellPosition(const voxellancer::protocol::EntitySnapshot& ship, const glm::ivec3& cell) const;
};

// A mounted gun, in world space.
struct CombatGun {
    glm::vec3 muzzle{0.0f}, direction{0, 0, -1};
    float fieldOfAim = 0;
    float speed = 0, lifetime = 0, range = 0, spawnOffset = 0;
};

// Name shown for a ship of this type.
std::string combatContactName(const std::string& definitionKey);

// Where and when the first gun that can reach it hits the target, at a world space offset from its position.
std::optional<HardpointAimHelper::Intercept> combatLead(const std::vector<CombatGun>& guns,
    const voxellancer::protocol::EntitySnapshot& own,
    const voxellancer::protocol::EntitySnapshot& target, const glm::vec3& offset);

// Sources for a locally simulated world; nothing without a player ship.
std::optional<CombatContacts> localCombatContacts(World& world);
std::optional<CombatShipDetails> localCombatShipDetails(World& world, voxellancer::protocol::EntityId id);
// Reads the fitted guns, so developer console tuning counts.
std::vector<CombatGun> localCombatGuns(Ship& ship);
