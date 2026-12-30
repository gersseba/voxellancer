#pragma once

#include <vector>

#include "protocol/serverprotocol.h"

class WorldObject;
class WorldObjectComponents;

// World objects in the form the protocol sends them. The server replicates these; the combat HUD
// reads the same form for ships that are simulated locally.
voxellancer::protocol::EntitySnapshot entitySnapshot(
    voxellancer::protocol::EntityId id, WorldObject& worldObject);
std::vector<voxellancer::protocol::EntityEquipmentState> equipmentState(WorldObjectComponents& components);
// The voxels are in no particular order.
voxellancer::protocol::EntityContentSnapshot entityContent(
    voxellancer::protocol::EntityId id, WorldObject& worldObject);
