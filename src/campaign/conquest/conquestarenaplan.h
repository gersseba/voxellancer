#pragma once

#include <cstdint>
#include <vector>

#include "conquestcombatscenario.h"
#include "conquestloadout.h"
#include "conquestwire.h"

namespace conquest {

// The byte form of a combat plan: everything a separate combat process needs to set up a fight. Crews stay
// behind: it carries the AI that stands for them.
// decode throws std::runtime_error on truncated or invalid data.
std::vector<std::uint8_t> encodePlan(const ConquestCombatScenario::Plan& plan);
ConquestCombatScenario::Plan decodePlan(const std::vector<std::uint8_t>& bytes);

// Ships that join a running fight.
void putForce(wire::Writer& out, const Force& force);
Force getForce(wire::Reader& in);

// The ships of a player or a plan (conquestsessionwire.cpp).
void putOwnedShips(wire::Writer& out, const std::vector<OwnedShip>& ships);
void getOwnedShips(wire::Reader& in, std::vector<OwnedShip>& ships);

}
