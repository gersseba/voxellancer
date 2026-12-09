#pragma once

#include <cstdint>

class Voxel;

// Colour that identifies the voxel's role (armor, shield generator, engine...) instead of its paint.
uint32_t functionalVoxelColor(const Voxel& voxel);
