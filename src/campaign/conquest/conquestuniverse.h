#pragma once

#include <cstdint>
#include <map>

#include "conquestworld.h"

namespace conquest {

// Builds the conquest map into an empty world: the sun, eight planets, their stations and moons, the
// freeports and alien colonies in open space, the biomes, wrecks and the patrols of every base.
// Returns the player's home station. `generation` varies which hulls the wrecks hold.
// Motion of a node follows from its orbit: around the sun or a planet with a period (SO, PO), with
// period 0 and a parent (FX, a fixed offset that travels with it) or with period 0 around the origin (ST).
NodeId buildUniverse(ConquestWorld& world, std::uint32_t generation, std::map<NodeId, std::uint8_t>& wrecks);

// The number of dockable bases the map aims for.
constexpr unsigned UniverseBaseCount = 53;

}
