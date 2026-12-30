#include "entitystate.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <tuple>

#include <glm/glm.hpp>

#include "equipment/engine.h"
#include "equipment/engineslot.h"
#include "equipment/enginestate.h"
#include "equipment/hardpoint.h"
#include "equipment/shield.h"
#include "equipment/shieldslot.h"
#include "equipment/weapon.h"
#include "physics/physics.h"
#include "voxel/specialvoxels/engineslotvoxel.h"
#include "voxel/specialvoxels/hardpointvoxel.h"
#include "voxel/voxel.h"
#include "worldobject/ship.h"
#include "worldobject/worldobject.h"
#include "worldobject/worldobjectcomponents.h"
#include "worldobject/worldobjectinfo.h"

namespace {
    voxellancer::protocol::EntitySnapshot::Kind entityKind(
        const WorldObject& worldObject
    ) {
        using Kind = voxellancer::protocol::EntitySnapshot::Kind;
        switch (worldObject.objectType()) {
        case WorldObjectType::Ship:
            return Kind::Ship;
        case WorldObjectType::Bullet:
            return Kind::Bullet;
        case WorldObjectType::Rocket:
            return Kind::Rocket;
        default:
            return Kind::Other;
        }
    }

    float shieldFraction(WorldObject& worldObject) {
        float current = 0.0f;
        float maximum = 0.0f;
        for (const std::shared_ptr<ShieldSlot>& slot :
            worldObject.components().shieldSlots()) {
            if (slot && slot->shield()) {
                current += slot->shield()->hp();
                maximum += slot->shield()->maxHP();
            }
        }
        if (!std::isfinite(current) || !std::isfinite(maximum)) {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return maximum > 0.0f
            ? glm::clamp(current / maximum, 0.0f, 1.0f)
            : 0.0f;
    }

    std::uint8_t rocketRounds(WorldObject& worldObject) {
        return static_cast<std::uint8_t>(std::min(255u, worldObject.components().rocketBay().total()));
    }

    float rocketReady(WorldObject& worldObject) {
        const auto& bay = worldObject.components().rocketBay();
        if (bay.ready() || bay.cooldownLength() <= 0) return 1.0f;
        return glm::clamp(1.0f - bay.cooldownLeft() / bay.cooldownLength(), 0.0f, 1.0f);
    }

    float energyFraction(WorldObject& worldObject) {
        const auto& components = worldObject.components();
        const float capacity = components.weaponEnergyCapacity();
        return capacity > 0.0f && std::isfinite(capacity)
            ? glm::clamp(components.weaponEnergy() / capacity, 0.0f, 1.0f) : 0.0f;
    }

    // Of the whole ship: voxels that were shot off count as zero.
    float hullFraction(WorldObject& worldObject) {
        float current = 0.0f;
        float maximum = worldObject.lostHull();
        for (const auto& entry : worldObject.voxelMap()) {
            const Voxel* voxel = entry.second;
            if (voxel == nullptr) {
                return std::numeric_limits<float>::quiet_NaN();
            }
            current += voxel->hp();
            maximum += voxel->maxHP();
        }
        if (!std::isfinite(current) || !std::isfinite(maximum)) {
            return std::numeric_limits<float>::quiet_NaN();
        }
        return maximum > 0.0f
            ? glm::clamp(current / maximum, 0.0f, 1.0f)
            : 0.0f;
    }

    std::uint16_t equipmentGroup(const EquipmentSlot& slot) {
        const int group = slot.group();
        if (group < 0 ||
            group > std::numeric_limits<std::uint16_t>::max()) {
            throw std::runtime_error("World object has an unsupported equipment slot group.");
        }
        return static_cast<std::uint16_t>(group);
    }
}

voxellancer::protocol::EntitySnapshot entitySnapshot(
    voxellancer::protocol::EntityId id, WorldObject& worldObject) {
    const Speed& speed = worldObject.physics().speed();
    const glm::vec3 engineState = worldObject.objectType() == WorldObjectType::Ship
        ? glm::clamp(worldObject.components().engineState().directional(),
            glm::vec3(-1.0f), glm::vec3(1.0f))
        : glm::vec3(0.0f);
    return {
        id,
        worldObject.position(),
        worldObject.orientation(),
        speed.directional(),
        speed.angular(),
        entityKind(worldObject),
        shieldFraction(worldObject),
        hullFraction(worldObject),
        worldObject.transform().scale(),
        worldObject.physics().maxMass(),
        engineState,
        energyFraction(worldObject),
        rocketRounds(worldObject),
        rocketReady(worldObject)
    };
}

std::vector<voxellancer::protocol::EntityEquipmentState> equipmentState(WorldObjectComponents& components) {
    std::vector<voxellancer::protocol::EntityEquipmentState> equipment;
    equipment.reserve(
        components.engineSlots().size() +
        components.hardpoints().size() +
        components.shieldSlots().size() +
        components.shieldGenerators().size() + components.energyGenerators().size());
    for (const auto& slot : components.engineSlots()) {
        if (!slot || slot->voxel() == nullptr) {
            throw std::runtime_error("World object has an invalid engine slot.");
        }
        const auto& engine = slot->engine();
        equipment.push_back({
            voxellancer::protocol::EquipmentSlotKind::Engine,
            equipmentGroup(*slot),
            slot->voxel()->cell(),
            engine ? engine->equipmentKey() : std::string()
        });
    }
    for (const auto& slot : components.hardpoints()) {
        if (!slot || !slot->voxel()) {
            throw std::runtime_error("World object has an invalid hardpoint.");
        }
        const auto& weapon = slot->weapon();
        equipment.push_back({
            voxellancer::protocol::EquipmentSlotKind::Weapon,
            equipmentGroup(*slot),
            slot->voxel()->cell(),
            weapon ? weapon->equipmentKey() : std::string()
        });
    }
    for (const auto& slot : components.shieldSlots()) {
        if (!slot) {
            throw std::runtime_error("World object has an invalid shield slot.");
        }
        const auto& shield = slot->shield();
        equipment.push_back({
            voxellancer::protocol::EquipmentSlotKind::Shield,
            equipmentGroup(*slot),
            glm::ivec3(0),
            shield ? shield->equipmentKey() : std::string()
        });
    }
    for (const auto* generator : components.shieldGenerators()) {
        if (!generator) throw std::runtime_error("World object has an invalid shield generator.");
        equipment.push_back({
            voxellancer::protocol::EquipmentSlotKind::ShieldGenerator,
            0,
            generator->cell(),
            {}
        });
    }
    for (const auto* generator : components.energyGenerators()) {
        if (!generator) throw std::runtime_error("World object has an invalid energy generator.");
        equipment.push_back({voxellancer::protocol::EquipmentSlotKind::EnergyGenerator,
            0, generator->cell(), {}});
    }
    std::sort(
        equipment.begin(),
        equipment.end(),
        [](const auto& left, const auto& right) {
            return std::tie(
                left.kind,
                left.group,
                left.cell.x,
                left.cell.y,
                left.cell.z
            ) < std::tie(
                right.kind,
                right.group,
                right.cell.x,
                right.cell.y,
                right.cell.z
            );
        });
    return equipment;
}

voxellancer::protocol::EntityContentSnapshot entityContent(
    voxellancer::protocol::EntityId id, WorldObject& worldObject) {
    voxellancer::protocol::EntityContentSnapshot content;
    content.id = id;
    content.definitionKey = worldObject.info().definitionKey();
    if (worldObject.objectType() == WorldObjectType::Ship)
        content.shieldType = static_cast<Ship&>(worldObject).shieldType();
    content.voxels.reserve(worldObject.voxelMap().size());
    for (const auto& entry : worldObject.voxelMap()) {
        const Voxel* voxel = entry.second;
        if (voxel == nullptr) {
            throw std::runtime_error("World object contains a null voxel.");
        }
        content.voxels.push_back({entry.first, voxel->visuals().color(), voxel->density(),
            voxel->hp(), voxel->maxHP()});
    }
    content.equipment = equipmentState(worldObject.components());
    return content;
}
