#pragma once

#include <vector>

#include <glm/glm.hpp>

namespace conquest {

class ConquestSession;

/**
 * How the campaign map is lit, in map units: the sun at the heart of the system is the main light,
 * a constant ambient glow keeps the rest readable, and every base the player can see lights its surroundings.
 * Pure data derived from the session, so it can be tested without a renderer; ConquestMapView turns
 * it into the renderer's lighting for the current camera.
 */
struct MapLamp {
    glm::vec2 position{0};
    float radius = 0;      // how far the light reaches
    glm::vec3 color{1};
};

struct MapLighting {
    // The shader's lamp array is this long; of more bases the ones nearest the view's centre shine.
    static constexpr std::size_t MaxLamps = 24;

    glm::vec2 sun{0};
    glm::vec3 sunColor{1.15f, 1.07f, 0.92f};
    // How high above the horizon the sun stands, in radians: lower means a longer, darker night side.
    float sunElevation = 0.35f;
    glm::vec3 ambient{0.22f, 0.24f, 0.30f};
    std::vector<MapLamp> lamps;
};

// Bases that are on the map and not secret (or found) light their surroundings.
MapLighting mapLighting(const ConquestSession& session);

}
