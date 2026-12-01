#pragma once

#include "voxel/specialvoxel.h"

class EnergyGeneratorVoxel : public SpecialVoxel {
public:
    EnergyGeneratorVoxel(const glm::ivec3& cell, int index);
    void addToObject(WorldObject* object) override;
    void onRemoval() override;

private:
    WorldObject* m_object = nullptr;
};
