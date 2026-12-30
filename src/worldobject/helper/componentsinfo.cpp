#include "componentsinfo.h"

#include <iostream>

#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"

#include "equipment/hardpoint.h"
#include "equipment/weapons/gun.h"
#include "equipment/engine.h"
#include "equipment/enginepower.h"


ComponentsInfo::ComponentsInfo(WorldObjectComponents* components) :
    m_components(components),
    m_maxBulletRange(0.0f),
    m_maxForwardSpeed(0.0f)
{
    components->addObserver(this);
    updateInfo();
}

void ComponentsInfo::updateInfo() {
    for (std::shared_ptr<Hardpoint> hardpoint : m_components->hardpoints()) {
        if (hardpoint->weapon()) {
            Gun* gun = static_cast<Gun*>(hardpoint->weapon().get());
            m_maxBulletRange = glm::max(gun->bulletSpeed() * gun->bulletLifetime(), m_maxBulletRange);
        }
    }

    m_maxForwardSpeed = m_components->enginePower().directional().x;
}

float ComponentsInfo::maxBulletRange() const {
    return m_maxBulletRange;
}

float ComponentsInfo::maxForwardSpeed() const {
    return m_maxForwardSpeed;
}

void ComponentsInfo::updateObserver() {
    updateInfo();
}

