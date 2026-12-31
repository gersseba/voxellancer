#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// The rockets of the single rocket launcher mount, authored in data/equipment/projectiles/rocket_<key>.ini. A launcher of Mk N fires every rocket of tier <= N.
// See the rocket concept: each rocket type has its own cooldown, range and homing; the launcher Mk
// only speeds the cooldown up and adds capacity.
namespace rockets {

constexpr std::uint8_t TypeCount = 6;

// Warhead damage is hull damage in voxel HP (a voxel has 50, a Pulse Laser shot 25) that the splash
// walk gives each voxel within one cell of the impact and that falls off to 0 one cell beyond the
// blast radius. A rocket costs about 3 % (Mk I) to 12 % (Mk IV) of the launcher per 250 damage, like
// Freelancer's ammunition, so the heavier the warhead the more each point of damage costs.
struct Type {
    std::string key;
    std::string name;
    std::uint8_t tier = 0;          // lowest launcher Mk that fires it
    float damage = 0;               // total warhead damage (hull HP), shared over the voxels of its blast sphere
    float range;
    float speed;
    float turnRate = 0;             // multiplies the rocket engine's angular acceleration; 0 = unguided
    float seekerCone = 0;           // half angle in degrees within which it acquires a target; 0 = unguided
    std::uint8_t size = 0;          // capacity it takes
    float cooldown = 0;             // seconds
    std::uint32_t price = 0;        // per rocket
    std::string projectile;     // projectile INI key
    bool foundOnly = false;             // never sold (none yet)
    float blast = 0;                // splash radius in voxel cells; the damage falls off to 0 one cell beyond it
};

const Type& type(std::uint8_t id);
// The authored values, and a developer override of one type (the tuning menu) that resetTuning() drops.
const Type& defaults(std::uint8_t id);
void tune(std::uint8_t id, const Type& rocket);
void resetTuning();
// Id of a key, or TypeCount if unknown.
std::uint8_t idOf(const std::string& key);
inline bool homing(const Type& rocket) { return rocket.turnRate > 0 && rocket.seekerCone > 0; }

constexpr std::uint8_t MaxTier = 5;

// Cooldown factor of a launcher Mk (1..5).
float cooldownScale(unsigned launcherMk);
// Extra capacity of a launcher Mk, as a factor.
float capacityBonus(unsigned launcherMk);
// Price of a launcher of a Mk (follows gear::price).
std::uint32_t launcherPrice(unsigned mk);
// Every launcher holds the same number of rocket spaces; a rocket takes 1 (barrage) to 5 (torpedo) of them.
constexpr unsigned LauncherCapacity = 50;
// Kept per hull archetype and Mk for callers; the capacity no longer depends on either.
unsigned capacity(const std::string& archetype, unsigned launcherMk);
// Whether the rocket fits the launcher.
inline bool fires(unsigned launcherMk, const Type& rocket) { return launcherMk >= rocket.tier; }

}
