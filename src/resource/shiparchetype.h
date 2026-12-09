#pragma once

#include <string>
#include <vector>

// Ship archetypes tell the player at a glance what a hull is for. Ships name theirs
// with `archetype` in [general].
namespace shiparchetype {
    // Display order: from small combat hulls up to transports and capital ships.
    const std::vector<std::string>& all();
    bool valid(const std::string& archetype);
}
