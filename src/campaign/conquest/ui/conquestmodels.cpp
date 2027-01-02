#include "conquestmodels.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

#include <glow/logging.h>

#include "procedural/covergenerator.h"
#include "resource/clusterloader.h"
#include "voxel/voxel.h"

namespace conquest::models {

std::uint32_t hash(std::uint32_t value) {
    value ^= value >> 16; value *= 0x7feb352dU;
    value ^= value >> 15; value *= 0x846ca68bU;
    return value ^ (value >> 16);
}

std::uint32_t scale(std::uint32_t color, float factor) {
    std::uint32_t result = 0;
    for (int shift = 0; shift <= 16; shift += 8)
        result |= static_cast<std::uint32_t>(std::clamp(float((color >> shift) & 0xff) * factor, 0.0f, 255.0f)) << shift;
    return result;
}

namespace {
    // How a planet is painted: banded gas giants and patchy rocky worlds, each with several colours,
    // optional polar caps and an optional ring. The first four colours make up the surface.
    struct Look {
        std::uint32_t colors[5];
        bool bands;
        bool ring;
        std::uint32_t cap;   // 0 = none
    };
    const Look Looks[] = {
        {{0x2f67b5, 0x3a78c8, 0x4e8f3d, 0x8c7b4b, 0xf2f6fa}, false, false, 0xf2f6fa},   // Earth
        {{0xd9a066, 0xf1dfb8, 0xa86a3d, 0xe8c48a, 0xc0482e}, true, false, 0},          // Jupiter
        {{0x7a6f66, 0x5f5750, 0x948a80, 0x4a423c, 0xff7a1a}, false, false, 0},         // Mercury, lava veins
        {{0xb5502e, 0xd08a4a, 0x6b3a2a, 0x3a2d2a, 0xe8d8c8}, false, false, 0xe8d8c8},   // Mars
        {{0xf0e2a0, 0xe8d58a, 0x3f9a7a, 0x2f7f5f, 0xfff3c0}, true, false, 0},          // Venus jungle
        {{0x23378f, 0x3050b8, 0x161f66, 0x7088e0, 0xf0f4ff}, true, false, 0},          // Neptune
        {{0xe3d6a0, 0xb8dfe8, 0xd9b45a, 0xf4ecc8, 0x9cc8d6}, true, true, 0},          // Saturn
        {{0x8a6a4f, 0xb89b78, 0x5e4630, 0xe8dcc0, 0xf3ece0}, false, false, 0}};        // Pluto

    Cells cellsOf(const std::vector<procedural::CoverVoxel>& voxels) {
        Cells cells;
        for (const auto& voxel : voxels) cells.add(voxel.cell, voxel.color);
        return cells;
    }

    Cells station() {
        Cells cells;
        const std::uint32_t hull = 0xaab4c0, panel = 0x3d5f8f, light = 0xffd86b;
        for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y) for (int z = -1; z <= 1; ++z) cells.add({x, y, z}, hull);
        for (int i = 2; i <= 5; ++i)
            for (const int sign : {-1, 1}) {
                cells.add({sign * i, 0, 0}, hull);
                cells.add({0, 0, sign * i}, hull);
            }
        for (const int sign : {-1, 1}) {
            for (int a = -1; a <= 1; ++a) for (int b = -1; b <= 1; ++b) {
                cells.add({sign * 6 + a, 0, b}, panel);
                cells.add({a, 0, sign * 6 + b}, panel);
            }
            cells.add({sign * 4, 1, 0}, light);
            cells.add({0, 1, sign * 4}, light);
        }
        return cells;
    }
}

Cells planet(std::uint32_t id, int lookIndex, int radius) {
    const auto& look = Looks[lookIndex % LookCount];
    Cells cells;
    for (int x = -radius; x <= radius; ++x)
        for (int y = -radius; y <= radius; ++y)
            for (int z = -radius; z <= radius; ++z) {
                const float distance = std::sqrt(float(x * x + y * y + z * z));
                if (distance > radius || distance < radius - 2.0f) continue;
                const auto noise = hash(static_cast<std::uint32_t>(x * 73856093 ^ y * 19349663 ^ z * 83492791 ^ int(id)));
                const float shade = 0.9f + 0.2f * float(noise & 0xff) / 255.0f;
                std::uint32_t color;
                if (look.cap && std::abs(float(y)) > 0.82f * float(radius)) color = look.cap;
                else if (look.bands) color = look.colors[std::abs(int(std::floor(float(y) * 0.5f))) % 4];
                else {
                    // Continents and craters: coarse cells pick the colour, a few fine ones add sparkle.
                    const int cell = std::max(2, radius / 3);
                    const auto patch = hash(static_cast<std::uint32_t>((x + 64) / cell * 73856093 ^ (y + 64) / cell * 19349663 ^ (z + 64) / cell * 83492791 ^ int(id)));
                    color = look.colors[patch % 4];
                    if (noise % 23 == 0) color = look.colors[4];
                }
                cells.add({x, y, z}, scale(color, shade));
            }
    if (look.ring)
        for (int x = -radius * 2; x <= radius * 2; ++x)
            for (int z = -radius * 2; z <= radius * 2; ++z) {
                const float distance = std::sqrt(float(x * x + z * z));
                if (distance < 1.35f * radius || distance > 1.95f * radius) continue;
                const int lane = int((distance - 1.35f * radius) / (0.2f * radius));
                cells.add({x, 0, z}, scale(look.colors[(lane % 2) ? 1 : 3], 0.9f));
            }
    return cells;
}

const Cells& rock(int radius, std::uint32_t shape) {
    static std::map<std::pair<int, std::uint32_t>, Cells> cache;
    const auto key = std::make_pair(radius, shape % 4);
    const auto found = cache.find(key);
    if (found != cache.end()) return found->second;
    auto voxels = procedural::generateAsteroid(radius * 131u + key.second * 17u + 5u, radius);
    // They are made for the light of a fight, and far too dark for the map.
    for (auto& voxel : voxels) {
        const auto brightest = std::max({(voxel.color >> 16) & 0xff, (voxel.color >> 8) & 0xff, voxel.color & 0xff});
        // Veins of ore are bright enough as they are.
        voxel.color = scale(voxel.color, brightest > 0x8f ? 0.95f : 1.5f);
    }
    return cache[key] = cellsOf(voxels);
}

const Cells& wreckage(std::uint32_t shape) {
    using procedural::CoverKind;
    static const CoverKind kinds[] = {CoverKind::HullPlate, CoverKind::Girder, CoverKind::HullPlate, CoverKind::WreckSection};
    static std::map<std::uint32_t, Cells> cache;
    shape %= 8;
    const auto found = cache.find(shape);
    if (found != cache.end()) return found->second;
    return cache[shape] = cellsOf(procedural::generateDebris(shape * 7u + 3u, kinds[shape % 4]));
}

Cells sun(int radius) {
    static const std::uint32_t colors[3] = {0xffe066, 0xffb347, 0xfff1a8};
    Cells cells;
    for (int x = -radius; x <= radius; ++x)
        for (int y = -radius; y <= radius; ++y)
            for (int z = -radius; z <= radius; ++z) {
                if (std::sqrt(float(x * x + y * y + z * z)) > radius) continue;
                const auto noise = hash(static_cast<std::uint32_t>(x * 73856093 ^ y * 19349663 ^ z * 83492791));
                cells.add({x, y, z}, colors[noise % 3]);
            }
    return cells;
}

Cells baseLayout(BaseType type) {
    static std::map<BaseType, Cells> cache;
    const auto found = cache.find(type);
    if (found != cache.end()) return found->second;
    Cells cells;
    std::vector<Voxel*> voxels;
    try {
        ClusterLoader().load(std::string("data/voxelcluster/bases/") + baseLayoutKey(type) + ".vxl", &voxels);
        for (const Voxel* voxel : voxels) cells.add(voxel->cell(), voxel->visuals().color());
    } catch (const std::exception& exception) {
        glow::warning("Could not load the base layout: %;", exception.what());
        cells = Cells();
    }
    for (Voxel* voxel : voxels) delete voxel;
    if (cells.voxels.empty()) cells = station();
    return cache[type] = cells;
}

}
