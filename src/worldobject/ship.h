#pragma once

#include <cstdint>
#include <list>
#include <memory>

#include "equipment/shieldtype.h"
#include "shipclass.h"
#include "worldobject.h"
#include "property/property.h"


class World;
class God;
class Hardpoint;
class Engine;
class Character;
class Sound;
class SquadLogic;
class BoardComputer;

enum class ShipType {
    Fighter,
    Cruiser
};

/**
 * A Ship is a WorldObject with a Pilot (Character), thus can have an AiTask and a Squad membership
 */
class Ship: public WorldObject {
public:
    static constexpr std::uint32_t AiUpdateIntervalTicks = 6;

    explicit Ship(World& world);
    virtual ~Ship();

    virtual WorldObjectType objectType() const override;

    virtual void update(float deltaSec) override;

    // A ship is beaten when it has lost most of its voxels or cannot fire any more, see doc/18_combat_ai_concept.md.
    DefeatCause defeat() const override;

    void setTargetObject(WorldObject* target);
    WorldObject* targetObject();

    BoardComputer* boardComputer();
    void setAiUpdatePhase(std::uint32_t phase);
    void setPlayerControlled(bool controlled);
    void setAutoLevelSuspended(bool suspended);
    SquadLogic* squadLogic();

    ShipType shipType() const;
    void setShipType(ShipType shipType);

    ShipClass shipClass() const;
    void setShipClass(ShipClass shipClass);

    // The AI pilot's rank as shown to players: 1 (Rookie) to 4 (Ace), 0 when nobody has a rank.
    std::uint8_t pilotMarks() const { return m_pilotMarks; }
    void setPilotMarks(std::uint8_t marks) { m_pilotMarks = marks; }

    ShieldType shieldType() const;
    void setShieldType(ShieldType shieldType);

    void setCharacter(Character* character);
    Character* character();


protected:
    std::unique_ptr<Character> m_character;
    std::unique_ptr<BoardComputer> m_boardComputer;
    World* m_world;
    std::uint32_t m_aiUpdatePhase;
    ShipType m_shipType;
    ShipClass m_shipClass = ShipClass::Fighter;
    ShieldType m_shieldType;
    std::uint8_t m_pilotMarks = 0;
    bool m_playerControlled = false;
    bool m_autoLevelSuspended = false;

    std::unique_ptr<SquadLogic> m_squadLogic;

    Handle<WorldObject> m_targetObjectHandle;


    void updateEnginePosition();
};
