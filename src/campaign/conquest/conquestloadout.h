#pragma once

#include <string>
#include <vector>

#include "campaign/conquest/conquesteconomy.h"
#include "combat/combatscenario.h"
#include "combat/shiploadout.h"

namespace conquest {

// What the combat layer builds for a ship of the campaign: its fitted gear resolved to factors.
ShipLoadout toLoadout(const OwnedShip& ship);
// What the combat layer learns about the crew: how the ship is flown, and for every station whether it is manned and how
// well the gunner there shoots. The player always finds a way to fly, so their station counts as manned.
CombatAi toAi(const OwnedShip& ship);

// A fleet as a fight gets it: the ships without the people aboard, and the AI that stands for them.
struct Force {
    Force() = default;
    Force(std::vector<OwnedShip> campaignShips);
    std::vector<OwnedShip> ships;
    std::vector<CombatAi> ai;
};
// Completes `ai` from the crews and takes these off the ships.
void reduceToAi(std::vector<OwnedShip>& ships, std::vector<CombatAi>& ai);

// A new ship of the roster hull as the shipyard delivers it; for scenarios that need a stock fit.
ShipLoadout stockLoadout(const std::string& hullKey);

}
