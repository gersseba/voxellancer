#include "ship.h"

#include "ai/boardcomputer.h"
#include "ai/aitask.h"
#include "ai/character.h"
#include "ai/squadlogic.h"

#include "factions/factionmatrix.h"

#include "worldobject/worldobjectinfo.h"

#include "world/world.h"
#include "physics/physics.h"
#include "utils/flightplane.h"
#include "worldobject/worldobjectcomponents.h"


Ship::Ship(World& world):
    WorldObject(),
    m_character(new Character(*this, world.factionMatrix().unknownFaction())),
    m_boardComputer(new BoardComputer(this, world)),
    m_world(&world),
    m_squadLogic(new SquadLogic(*this)),
    m_aiUpdatePhase(0),
    m_shipType(ShipType::Fighter),
    m_shieldType(ShieldType::None)
{
    setWorld(world);
    m_info->setShowOnHud(true);
    m_info->setCanLockOn(true);
}

Ship::~Ship() = default;

WorldObjectType Ship::objectType() const {
    return WorldObjectType::Ship;
}

void Ship::update(float deltaSec) {
    if (m_playerControlled) {
        m_components->setEngineState(FlightPlane::playerInput(
            m_components->engineState(), orientation(), physics().speed(),
            m_components->enginePower(), physics().maxMass(),
            physics().angularDampening(), m_autoLevelSuspended));
    }
    WorldObject::update(deltaSec);

    if (m_world->simulationTickIndex() % AiUpdateIntervalTicks ==
        m_aiUpdatePhase) {
        m_character->update(deltaSec * AiUpdateIntervalTicks);
    }
    m_boardComputer->update(deltaSec);
    const auto task = m_character->task();
    if (!m_playerControlled && (!task || !task->inCombat())) {
        m_components->setEngineState(FlightPlane::cruiseInput(
            m_components->engineState(), position(), orientation(),
            physics().speed(), m_components->enginePower(), physics().maxMass(),
            physics().directionalDampening(), physics().angularDampening()));
    }
}

DefeatCause Ship::defeat() const {
    const auto& parts = *m_components;
    const bool large = parts.startedWithGunners();
    // A player is the captain of the ship they fly, so it is beaten with them whatever its size.
    const bool needsCaptain = !large || m_playerControlled;
    if (lostVoxelFraction() >= Property<float>::get("gameplay.defeatVoxelLoss", 0.7f)) return DefeatCause::Hull;
    if (large && parts.crew(CrewRole::Gunner) == 0) return DefeatCause::Gunners;
    if (needsCaptain && !parts.hasCaptain()) return DefeatCause::Captain;
    if (parts.lostAllGuns()) return DefeatCause::Guns;
    if (parts.lostAllEnergy()) return DefeatCause::Energy;
    return DefeatCause::None;
}

void Ship::setPlayerControlled(bool controlled) {
    m_playerControlled = controlled;
}

void Ship::setAutoLevelSuspended(bool suspended) {
    m_autoLevelSuspended = suspended;
}

void Ship::setTargetObject(WorldObject* target) {
    m_targetObjectHandle = target ? makeHandle(target) : Handle<WorldObject>();
}

WorldObject* Ship::targetObject() {
    return m_targetObjectHandle.get();
}

void Ship::setCharacter(Character* character) {
    m_character.reset(character);
}

Character* Ship::character() {
    return m_character.get();
}

BoardComputer* Ship::boardComputer() {
    return m_boardComputer.get();
}

void Ship::setAiUpdatePhase(std::uint32_t phase) {
    m_aiUpdatePhase = phase % AiUpdateIntervalTicks;
}

SquadLogic* Ship::squadLogic() {
    return m_squadLogic.get();
}

ShipType Ship::shipType() const {
    return m_shipType;
}

void Ship::setShipType(ShipType shipType) {
    m_shipType = shipType;
}

ShipClass Ship::shipClass() const {
    return m_shipClass;
}

void Ship::setShipClass(ShipClass shipClass) {
    m_shipClass = shipClass;
}

ShieldType Ship::shieldType() const {
    return m_shieldType;
}

void Ship::setShieldType(ShieldType shieldType) {
    m_shieldType = shieldType;
}
