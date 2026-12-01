#include "shieldslot.h"

#include <cassert>

#include "equipmentchanger.h"
#include "shield.h"
#include "worldobject/worldobjectcomponents.h"


ShieldSlot::ShieldSlot(WorldObjectComponents* components, int group):
    EquipmentSlot(components, group)
{

}

std::shared_ptr<Shield>& ShieldSlot::shield() {
    return m_shield;
}

void ShieldSlot::setShield(const std::shared_ptr<Shield>& shield) {
    if (shield) shield->setCapacityFraction(m_components->shieldGeneratorFraction());
    EquipmentChanger<ShieldSlot, Shield>(*this, m_shield, shield).change();
}

void ShieldSlot::update(float deltaSec) {
    if (m_shield) {
        m_shield->update(deltaSec);
    }
}

