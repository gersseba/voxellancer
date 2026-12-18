#pragma once

#include "voxel/specialvoxel.h"

// One unit of hold space; losing the voxel loses the capacity.
class CargoVoxel : public SpecialVoxel {
public:
    CargoVoxel(const glm::ivec3& cell, int index);
    void addToObject(WorldObject* object) override;
    void onRemoval() override;

private:
    WorldObject* m_object = nullptr;
};
