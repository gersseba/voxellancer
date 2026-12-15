#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "equipment/shieldtype.h"
#include "protocol/serverprotocol.h"

class EventPoller;
class FactionMatrix;
class God;
class MissionSystem;
class Player;
class Ship;
class Skybox;
class ScriptEngine;
class VoxelParticleEngine;
class CombatEffects;
struct ClientPresentation;
class WorldObject;
class WorldLogic;
class WorldTree;

struct WorldUpdateTimings {
    double playerMs = 0.0;
    double worldLogicMs = 0.0;
    double scriptsMs = 0.0;
    double eventPollerMs = 0.0;
    double particleEngineMs = 0.0;
    double missionSystemMs = 0.0;
    double worldObjectsMs = 0.0;
};

class World {
public:
    enum class Mode {
        Client,
        Server
    };

    World();
    explicit World(Mode mode);
    virtual ~World();

    Mode mode() const;
    bool hasPresentation() const;
    Player& player();
    Skybox& skybox();
    WorldLogic& worldLogic();
    God& god();
    WorldTree& worldTree();
    ScriptEngine& scriptEngine();
    VoxelParticleEngine& particleEngine();
#ifndef VOXELLANCER_HEADLESS_SERVER
    CombatEffects& combatEffects();
#endif
    FactionMatrix& factionMatrix();
    EventPoller& eventPoller();
    MissionSystem& missionSystem();

    std::unordered_set<WorldObject*>& worldObjects();
    std::unordered_set<Ship*>& ships();
    std::optional<voxellancer::protocol::EntityId> entityId(
        const WorldObject* worldObject
    ) const;
    WorldObject* worldObject(voxellancer::protocol::EntityId id) const;

    void printStatus();

    void update(float deltaSecs);
    // Called at the end of every update() until it returns false. The observer must not outlive what it
    // touches without saying so by returning false.
    void addUpdateObserver(std::function<bool()> observer);
    void clear();
    std::uint64_t simulationTickIndex() const;
    const WorldUpdateTimings& lastUpdateTimings() const;

    float deltaSec() const;
    ShieldType shieldShape() const;
    void setShieldShape(const std::string& value);

    static World* instance();
    static World* instance(Mode mode);
    static void reset(bool showWarning=true);
    

protected:
#ifndef VOXELLANCER_HEADLESS_SERVER
    ClientPresentation& presentation(const char* what);
#endif
    friend class God;

    void addWorldObject(WorldObject* worldObject);
    void removeWorldObject(WorldObject* worldObject);
    void destroyWorldObjects();

protected:
    static World* s_instance;

    float m_deltaSec;
    std::uint64_t m_simulationTickIndex;
    std::vector<std::function<bool()>> m_updateObservers;
    Mode m_mode;
    ShieldType m_shieldShape = ShieldType::Sphere;
    WorldUpdateTimings m_lastUpdateTimings;

    std::unique_ptr<ClientPresentation> m_presentation;
    std::unique_ptr<ScriptEngine> m_scriptEngine;
    std::unique_ptr<WorldTree> m_worldTree;
    std::unique_ptr<WorldLogic> m_worldLogic;
    std::unique_ptr<God> m_god;
    std::unique_ptr<FactionMatrix> m_factionMatrix;
    std::unique_ptr<EventPoller> m_eventPoller;
    std::unique_ptr<MissionSystem> m_missionSystem;

    std::unordered_set<WorldObject*> m_worldObjects;
    std::unordered_set<Ship*> m_ships;
    voxellancer::protocol::EntityIdAllocator m_entityIdAllocator;
    std::unordered_map<const WorldObject*, voxellancer::protocol::EntityId> m_entityIds;
    std::unordered_map<std::uint64_t, WorldObject*> m_worldObjectsByEntityId;
};
