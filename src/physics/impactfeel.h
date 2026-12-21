#pragma once

// How hard shots push what they hit. Projectiles that carry their own momentum (physical ones) are not
// counted twice. The values are edited live in the developer menu (see CombatEffectSettings::Impact).
struct ImpactFeel {
    float hullPush = 3.0f;      // momentum per point of hull damage
    float shieldPush = 1.5f;    // momentum per point of damage a shield absorbs
    float spin = 1.0f;          // share of the off-centre torque that turns the target
    float maxPush = 12.0f;      // largest change of speed a single hit may cause
    float minDamage = 1.0f;     // weaker hits do not push

    static ImpactFeel& get() {
        static ImpactFeel feel;
        return feel;
    }
};
