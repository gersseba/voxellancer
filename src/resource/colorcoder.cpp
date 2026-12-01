#include "colorcoder.h"

#include "voxel/specialvoxels/engineslotvoxel.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/specialvoxels/cockpitvoxel.h"
#include "voxel/specialvoxels/fuelvoxel.h"
#include "voxel/specialvoxels/crucialvoxel.h"
#include "voxel/specialvoxels/shieldgeneratorvoxel.h"
#include "voxel/specialvoxels/energygeneratorvoxel.h"


ColorCoder::ColorCoder():
    m_engineSlotPrefix("voxels.engineSlot.prefix"),
    m_hardpointPrefix("voxels.hardpoint.prefix"),
    m_cockpitPrefix("voxels.cockpit.prefix"),
    m_fuelPrefix("voxels.fuel.prefix"),
    m_crucialPrefix("voxels.crucial.prefix"),
    m_shieldGeneratorPrefix("voxels.shieldGenerator.prefix")
{
}

Voxel* ColorCoder::newCodedVoxel(const Voxel& voxel) {
    uint32_t color = voxel.visuals().color();
    uint32_t prefixBits = (color & 0xFFFF00) >> 8;
    int index = color & 0x0000FF;
    if (prefixBits == Property<uint32_t>("voxels.energyGenerator.prefix"))
        return new EnergyGeneratorVoxel(voxel.cell(), index);
    if (prefixBits == Property<uint32_t>("voxels.armor.prefix")) {
        auto* armor = new Voxel(voxel.cell(), Property<uint32_t>("voxels.armor.color"),
            Property<float>("voxels.armor.density"), Property<float>("voxels.armor.hp"));
        armor->setArmored(true);
        return armor;
    }

    if(prefixBits == m_engineSlotPrefix) {
        return new EngineSlotVoxel(voxel.cell(), index);
    }
    if(prefixBits == m_hardpointPrefix) {
        return new HardpointVoxel(voxel.cell(), index);
    }
    if(prefixBits == m_cockpitPrefix) {
        return new CockpitVoxel(voxel.cell(), index);
    }
    if(prefixBits == m_fuelPrefix) {
        return new FuelVoxel(voxel.cell(), index);
    }
    if(prefixBits == m_crucialPrefix) {
        return new CrucialVoxel(voxel.cell(), index);
    }
    if (prefixBits == m_shieldGeneratorPrefix) {
        return new ShieldGeneratorVoxel(voxel.cell(), index);
    }

    return new Voxel(voxel);
}

