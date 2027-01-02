#pragma once

#include <map>
#include <string>

#include <glm/glm.hpp>

#include "campaign/conquest/conquesteconomy.h"
#include "campaign/conquest/conquestworld.h"

namespace conquest {

class ConquestSession;

/**
 * How fleets are shown on the map: the size of their ship, and where it is drawn. The voxel scene, the
 * overlay and mouse picking share this, so a marker, a click and the ship itself always agree.
 */
namespace mapfleets {

// The length of an ordinary ship in screen heights; it grows a little as the map zooms in.
float shipSpan(float zoom);
// Ships of a bigger class are drawn bigger than that, fighters a little smaller.
float classFactor(const std::string& archetype);
// 1 with ships, 0 when the map is too far out to recognise one and the emblem stands for the fleet.
float shipFade(float zoom);
// The ship that stands for a fleet: its flagship, the first one.
const HullInfo& leadHull(const ConquestSession& session, FleetId id);
// Where each visible fleet is drawn, in map units. Fleets that would cover each other are spread out
// around their true positions; the player's own fleet stays where it is.
std::map<FleetId, glm::vec2> places(const ConquestSession& session);

}
}
