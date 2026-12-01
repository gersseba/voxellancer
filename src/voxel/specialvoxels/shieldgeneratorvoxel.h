#pragma once

#include "voxel/specialvoxel.h"

class ShieldGeneratorVoxel : public SpecialVoxel {
public:
    ShieldGeneratorVoxel(const glm::ivec3& cell, int index);
    void addToObject(WorldObject* object) override;
    void onRemoval() override;

private:
    WorldObject* m_object = nullptr;
};
