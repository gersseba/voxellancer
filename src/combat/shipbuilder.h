#pragma once

#include <memory>
#include <string>
#include <vector>

#include <glm/vec3.hpp>

#include "ai/basictasks/fighttask.h"
#include "combat/shiploadout.h"

class Ship;
class World;

namespace combat {

// A ship of the loadout's hull with its guns, shield, weapon energy, rockets and hull strength fitted,
// named and placed at `position`, not yet spawned.
std::unique_ptr<Ship> buildShip(World& world, const ShipLoadout& loadout, const std::string& name, glm::vec3 position);

// Numbers the crew stations of a ship (stationBefore) and takes out those nobody serves at. Stations beyond the list
// are manned.
void manStations(Ship& ship, const std::vector<StationAi>& stations);

// A V behind `z`: ships alternate left and right, each pair a little deeper than the last, and every
// ship is kept clear of its neighbour by their spacings (ShipLoadout::spacing).
std::vector<glm::vec3> formation(const std::vector<float>& spacings, float z, float step);

}
