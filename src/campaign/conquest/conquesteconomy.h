#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace conquest {

enum class Good : std::uint8_t { Ore, Fuel, Food, Electronics, Medicine };
constexpr std::size_t GoodCount = 5;

struct GoodInfo {
    const char* name;
    std::uint32_t basePrice;
};
const GoodInfo& goodInfo(Good good);

// Per-station trade. Stock drifts back to a target; a high target means the station
// produces the good (cheap), a low one means it needs it (expensive).
struct Market {
    std::array<float, GoodCount> stock{};
    std::array<float, GoodCount> target{};

    static constexpr float MaxStock = 100;
    std::uint32_t buyPrice(Good good) const;
    std::uint32_t sellPrice(Good good) const;
    unsigned available(Good good) const;
    void add(Good good, unsigned amount);
    bool take(Good good, unsigned amount);
    void relax();
};

struct HullInfo {
    const char* key;   // data/worldobjects definition
    const char* name;
    std::uint32_t price;
    unsigned cargo;
    unsigned hardpoints;
};
constexpr std::size_t HullCount = 5;
const HullInfo& hullInfo(std::uint8_t hull);

// One ship of the player's fleet. Weapon ids index the weapon catalog (0 = empty) in
// hardpoint order (sorted by voxel cell); the shield id indexes the shield catalog.
struct OwnedShip {
    std::uint8_t hull = 0;
    std::vector<std::uint8_t> weapons;
    std::uint8_t shield = 0;
};

OwnedShip newShip(std::uint8_t hull);
// Hull price plus fitted equipment, at the catalog prices.
std::uint32_t shipValue(const OwnedShip& ship);

enum class JobKind : std::uint8_t { Deliver, Bounty };

struct Job {
    std::uint32_t id = 0;
    JobKind kind = JobKind::Deliver;
    std::uint32_t offeredAt = 0;
    // Deliver: bring `amount` of `good` to `destination`. Bounty: destroy `amount` ships of the major faction `faction`.
    Good good = Good::Ore;
    unsigned amount = 0;
    std::uint32_t destination = 0;
    std::uint32_t faction = 0;
    // Who offers the job: its faction thinks better of the player for finishing it.
    std::uint32_t issuer = 0;
    std::uint32_t reward = 0;
    bool accepted = false;
    unsigned progress = 0;
};

}
