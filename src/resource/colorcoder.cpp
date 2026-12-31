#include "colorcoder.h"

#include <stdexcept>
#include <string>

#include "property/property.h"
#include "voxel/specialvoxels/engineslotvoxel.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/specialvoxels/cockpitvoxel.h"
#include "voxel/specialvoxels/fuelvoxel.h"
#include "voxel/specialvoxels/crucialvoxel.h"
#include "voxel/specialvoxels/cargovoxel.h"
#include "voxel/specialvoxels/shieldgeneratorvoxel.h"
#include "voxel/specialvoxels/energygeneratorvoxel.h"


TypedVoxel::TypedVoxel(const glm::ivec3& cell, uint32_t color, uint32_t type, int group):
    Voxel(cell, color),
    m_type(type),
    m_group(group)
{
}

Voxel* ColorCoder::newCodedVoxel(const Voxel& voxel) {
    if (const auto* typed = dynamic_cast<const TypedVoxel*>(&voxel)) {
        return newTypedVoxel(typed->cell(), typed->type(), typed->group(), typed->visuals().color());
    }
    return new Voxel(voxel);
}

Voxel* ColorCoder::newTypedVoxel(const glm::ivec3& cell, uint32_t type, int group, uint32_t color) {
    const auto is = [type](const char* role) {
        return type == Property<uint32_t>(std::string("voxels.") + role + ".type");
    };
    Voxel* voxel = nullptr;
    if (is("default")) {
        return new Voxel(cell, color);
    } else if (is("armor")) {
        voxel = new Voxel(cell, color, Property<float>("voxels.armor.density"), Property<float>("voxels.armor.hp"));
        voxel->setArmored(true);
        return voxel;
    } else if (is("energyGenerator")) {
        voxel = new EnergyGeneratorVoxel(cell, group);
    } else if (is("engineSlot")) {
        voxel = new EngineSlotVoxel(cell, group);
    } else if (is("hardpoint")) {
        voxel = new HardpointVoxel(cell, group);
    } else if (is("cockpit")) {
        voxel = new CockpitVoxel(cell, group);
    } else if (is("fuel")) {
        voxel = new FuelVoxel(cell, group);
    } else if (is("crucial")) {
        voxel = new CrucialVoxel(cell, group);
    } else if (is("cargo")) {
        voxel = new CargoVoxel(cell, group);
    } else if (is("shieldGenerator")) {
        voxel = new ShieldGeneratorVoxel(cell, group);
    } else {
        throw std::runtime_error("unknown voxel type " + std::to_string(type));
    }
    voxel->setColor(color);
    return voxel;
}
