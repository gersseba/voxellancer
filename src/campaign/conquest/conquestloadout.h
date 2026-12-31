#pragma once

#include <string>

#include "campaign/conquest/conquesteconomy.h"
#include "combat/shiploadout.h"

namespace conquest {

// What the combat layer builds for a ship of the campaign: its fitted gear and crew resolved to factors.
ShipLoadout toLoadout(const OwnedShip& ship);
// A new ship of the roster hull as the shipyard delivers it; for scenarios that need a stock fit.
ShipLoadout stockLoadout(const std::string& hullKey);

}
