#pragma once

#include <cstdint>
#include <vector>

#include "conquestcombatscenario.h"
#include "conquestwire.h"

namespace conquest {

// The byte form of a combat plan: everything a separate combat process needs to set up a fight.
// decode throws std::runtime_error on truncated or invalid data.
std::vector<std::uint8_t> encodePlan(const ConquestCombatScenario::Plan& plan);
ConquestCombatScenario::Plan decodePlan(const std::vector<std::uint8_t>& bytes);

// The ship list of the plan, also used for ships that join a running fight.
void putOwnedShips(wire::Writer& out, const std::vector<OwnedShip>& ships);
void getOwnedShips(wire::Reader& in, std::vector<OwnedShip>& ships);

}
