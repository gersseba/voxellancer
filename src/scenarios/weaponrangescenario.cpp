#include "weaponrangescenario.h"

#include <algorithm>
#include <memory>
#include <stdexcept>

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

#include "ai/character.h"
#include "equipment/hardpoint.h"
#include "equipment/weapon.h"
#include "factions/factionmatrix.h"
#include "factions/factionrelation.h"
#include "resource/weaponbuilder.h"
#include "resource/worldobjectbuilder.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "world/god.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/worldobjectinfo.h"

#ifndef VOXELLANCER_HEADLESS_SERVER
#include "player.h"
#include "voxeleffect/voxelparticleengine.h"
#endif

WeaponRangeScenario::WeaponRangeScenario(World& world) : BaseScenario(world) {
}

void WeaponRangeScenario::populateWorld() {
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (m_world->hasPresentation()) m_world->particleEngine().clear();
#endif
    auto& factions = m_world->factionMatrix();
    factions.getRelationToPlayer(factions.pirateFaction()).setFriendliness(-100);

    auto* target = worldObjectBuilder("capital").buildShip();
    target->transform().setPosition(glm::vec3(0, 0, -300));
    target->transform().setOrientation(
        glm::angleAxis(glm::half_pi<float>(), glm::vec3(0, 1, 0)));
    target->info().setName("CAPITAL practice target");
    target->info().setShowOnHud(true);
    target->info().setCanLockOn(true);
    target->character()->setFaction(factions.pirateFaction());
    for (const auto& mount : target->components().hardpoints()) mount->setWeapon(nullptr);
    m_target = target->handle<Ship>();
    m_world->god().scheduleSpawn(target);

    auto* player = worldObjectBuilder("bolt").buildShip();
    player->info().setName("Weapon range fighter");
    player->info().setInvulnerable(true);
    player->character()->setFaction(factions.playerFaction());
    player->components().configureWeaponEnergy(0, 0, 0);
    for (const auto& mount : player->components().hardpoints()) mount->setWeapon(nullptr);
    m_player = player->handle<Ship>();
    m_world->god().scheduleSpawn(player);
    selectGun(0);
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (m_world->hasPresentation()) {
        m_world->player().setShip(player);
        m_world->player().setTarget(nullptr);
    }
#endif
}

void WeaponRangeScenario::selectGun(std::size_t index) {
    if (index >= GunCount) throw std::out_of_range("Unknown weapon range gun.");
    auto* player = m_player.get();
    if (!player) throw std::logic_error("Weapon range player ship is unavailable.");
    const std::string key = gunKey(index);
    const std::string name = gunName(index);
    const auto& hardpoints = player->components().hardpoints();
    // Prefer the forward mount of the original test hull; otherwise use the player's first hardpoint.
    auto mount = std::find_if(hardpoints.begin(), hardpoints.end(),
        [](const auto& candidate) { return candidate->voxel()->cell() == glm::ivec3(3, 2, 6); });
    if (mount == hardpoints.end()) mount = hardpoints.begin();
    if (mount == hardpoints.end()) throw std::logic_error("Weapon range fighter has no hardpoint.");
    (*mount)->setMountable(key, true);
    (*mount)->setWeapon(std::shared_ptr<Weapon>(WeaponBuilder(key).build()));
    m_selectedGun = index;
    m_selectedName = name;
    m_noticeRemaining = 3.0f;
}

std::string WeaponRangeScenario::gunKey(std::size_t index) {
    if (index >= GunCount) throw std::out_of_range("Unknown weapon range gun.");
    return catalogWeaponKey(static_cast<std::uint8_t>(index + 1));
}

std::string WeaponRangeScenario::gunName(std::size_t index) {
    if (index >= GunCount) throw std::out_of_range("Unknown weapon range gun.");
    return catalogWeapon(static_cast<std::uint8_t>(index + 1)).name;
}

void WeaponRangeScenario::selectNumber(unsigned number) {
    if (number < 1 || number > GunCount) throw std::out_of_range("Unknown weapon range key.");
    selectGun(number - 1);
}

void WeaponRangeScenario::update(float deltaSec) {
    m_noticeRemaining = std::max(0.0f, m_noticeRemaining - deltaSec);
}
