#pragma once

#include <string>

class World;
class GamePlay;
class WorldObjectBuilder;

class BaseScenario {
public:
    // The empty scene behind the Conquest map and the main menu.
    static constexpr int ScenarioId = 99;

    explicit BaseScenario(World& world);
    virtual ~BaseScenario() = default;

    void load();
    void clear();
    void reset();


protected:
    World* m_world;

    virtual void populateWorld();
    WorldObjectBuilder worldObjectBuilder(const std::string& name) const;
};
