#pragma once

#include "display/rendering/skybox.h"
#include "player.h"
#include "voxeleffect/combateffects.h"
#include "voxeleffect/voxelparticleengine.h"

class World;

// What only a graphical client's world has: the local player, the sky and the visual effects. A server
// world has none of it (and the headless server does not even compile it).
struct ClientPresentation {
    explicit ClientPresentation(World& world): player(world), particles(world) {}

    Player player;
    Skybox skybox;
    VoxelParticleEngine particles;
    CombatEffects effects;
};
