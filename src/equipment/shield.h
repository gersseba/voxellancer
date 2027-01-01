#pragma once

#include "equipment.h"

#include <glm/glm.hpp>

#include "shieldtype.h"

class ShieldSlot;
class WorldObject;

class Shield : public Equipment {
public:
    Shield(const std::string& key);
    virtual ~Shield();

    ShieldSlot* shieldSlot();
    void setShieldSlot(ShieldSlot* shieldSlot);

    float hp() const;
    void setHP(float hp);

    float maxHP() const;
    void setMaxHP(float maxHP);
    void setCapacityFraction(float fraction);

    int maxHits() const;
    void setMaxHits(int maxHits);

    float regeneration() const;
    void setRegeneration(float regeneration);
    // Share of the regeneration that is in effect, e.g. after engineers were lost.
    void setRegenerationFactor(float factor);
    float rechargeDelay() const;
    float rechargeRemaining() const;
    void setRechargeDelay(float delay);
    void refill();
    void noteShipHit(float tickDuration = 0);

    bool depleted() const;
    bool registerHit();
    bool intersectsSegment(
        WorldObject& protectedObject,
        ShieldType shieldType,
        const glm::vec3& start,
        const glm::vec3& end,
        float projectileRadius,
        glm::ivec3& impactCell,
        float& hitParameter
    ) const;

    float compensate(float damage);

    virtual void update(float deltaSec);


protected:
    float m_hp;
    float m_regeneration;
    float m_maxHP;
    float m_fullMaxHP = 0;
    float m_capacityFraction = 1;
    float m_regenerationFactor = 1;
    ShieldSlot* m_shieldSlot;
    unsigned int m_hitCount;
    int m_maxHits;
    float m_rechargeDelay = 0, m_rechargeRemaining = 0;
    bool m_broken = false;

    virtual void onDamageTaken(float damage);
};
