#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <glm/glm.hpp>

#include "procedural/coverlayout.h"

// What a combat looks like around the ships. Everything here is plain data that whoever sets up the fight fills in
// (the campaign from data/campaign/biomes.ini and the place on the map). Only the cover touches the simulation; the
// rest is drawn by the client and the same for a seed.
struct CombatEnvironment {
    // Rocks or wreckage between the fleets that ships can hide behind or run into.
    struct Cover {
        procedural::CoverLayout layout = procedural::CoverLayout::Empty;
        float density = 1.0f;   // how many pieces, 1 = as the layout was made
        float size = 1.0f;
    };
    // See-through clouds of voxels that the fight takes place in.
    struct Cloud {
        float density = 0.0f;   // share of space they fill (0..1); 0 = none
        float opacity = 0.1f;   // of one voxel
        float scale = 1.0f;     // size of the billows
        float lightning = 0.0f; // strikes per minute
        std::array<glm::vec3, 3> colors{};   // dark, main, bright
    };
    // Rocks or wreckage that drift far outside the fight, and fine grains all around the camera.
    enum class Drift : std::uint8_t { Rocks, Wreckage };
    struct Debris {
        Drift kind = Drift::Rocks;
        float density = 0.0f;   // of the far pieces; 0 = none
        float spread = 1.0f;    // thickness of the field: 0 is a flat disc, 1 reaches all around
        float dust = 0.0f;      // amount of grains; 0 = none
        glm::vec3 dustColor{0.5f};
    };
    // Something large in the distance. The fight cannot reach it.
    enum class BodyKind : std::uint8_t { Sun, Planet, Moon, Station };
    struct Body {
        BodyKind kind = BodyKind::Planet;
        std::uint8_t look = 0;        // palette of a planet or moon, layout of a station
        std::uint32_t variant = 0;    // tells bodies with the same look apart
        glm::vec3 position{0.0f};
        float radius = 1.0f;
    };
    // No body comes closer to the middle of the fight than this.
    static constexpr float ClearRadius = 1800.0f;
    static constexpr std::size_t MaxBodies = 16;

    std::uint64_t seed = 0;
    Cover cover;
    Cloud cloud;
    Debris debris;
    std::vector<Body> bodies;
};
