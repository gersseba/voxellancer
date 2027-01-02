#pragma once

#include <cstdint>
#include <vector>

#include "gear.h"
#include "rocketcatalog.h"

namespace rockets {

struct Stack {
    std::uint8_t type = 0;
    std::uint16_t count = 0;
    bool operator==(const Stack& o) const { return type == o.type && count == o.count; }
};

// The rocket store and launcher state of one ship: an ordered list of stacks (purchase order unless
// reordered), a capacity measured in rocket sizes, and one shared cooldown after each launch.
class Bay {
public:
    Bay() = default;
    Bay(unsigned launcherMk, unsigned capacity): m_mk(launcherMk), m_capacity(capacity) {}

    unsigned launcherMk() const { return m_mk; }
    unsigned capacity() const { return m_capacity; }
    // The launcher's mod, which shapes every rocket it fires.
    gear::Mod mod() const { return m_mod; }
    void setMod(gear::Mod mod) { m_mod = mod; }
    unsigned used() const;
    bool installed() const { return m_mk > 0; }
    const std::vector<Stack>& stacks() const { return m_stacks; }
    unsigned total() const;

    // Adds as many rockets as fit; returns how many were added. Starts a new stack at the end of the order.
    unsigned add(std::uint8_t type, unsigned count);
    // Moves a stack by one place (-1 up, +1 down); false at the ends.
    bool move(std::size_t index, int direction);

    // The stack the next launch takes from: the first with rockets that the launcher fires. -1 if none.
    int next() const;
    bool ready() const { return m_cooldown <= 0; }
    // Seconds left of the cooldown and the length of the last one.
    float cooldownLeft() const { return m_cooldown > 0 ? m_cooldown : 0; }
    float cooldownLength() const { return m_cooldownLength; }
    // Takes the next rocket and starts its cooldown. Returns the type, or TypeCount if nothing can fire.
    std::uint8_t launch();
    void update(float seconds) { if (m_cooldown > 0) m_cooldown -= seconds; }

private:
    unsigned m_mk = 0, m_capacity = 0;
    gear::Mod m_mod = gear::Mod::None;
    std::vector<Stack> m_stacks;
    float m_cooldown = 0, m_cooldownLength = 0;
};

// What the AI knows about a target when it judges a shot.
struct Situation {
    float distance = 0;
    float angle = 0;            // degrees between the nose and the target
    float targetRadius = 0;     // size of the target
    bool allyInBlast = false;
};

// Whether the AI would fire this rocket now. Its perception of distance and angle is off by an
// error that shrinks with accuracy (0..1); `noise` is a deterministic value in -1..1.
bool worthFiring(const Type& rocket, const Situation& situation, float accuracy, float noise);
// The first stack index the AI wants to fire in this situation, or -1. Unlike next() this may skip a
// rocket that does not suit the target (e.g. a Torpedo against a small fighter).
int choose(const Bay& bay, const Situation& situation, float accuracy, float noise);

}
