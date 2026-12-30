#include "battlescenario.h"

#include <algorithm>
#include <random>

#include <glm/glm.hpp>

#include "ai/character.h"
#include "factions/factionmatrix.h"
#include "factions/factionrelation.h"
#include "ai/basictasks/fighttask.h"

#include "resource/worldobjectbuilder.h"

#include "equipment/hardpoint.h"
#include "equipment/engineslot.h"
#include "equipment/engine.h"
#include "equipment/weapon.h"
#include "equipment/weapons/gun.h"
#include "worldobject/ship.h"

#include "world/world.h"
#include "world/god.h"

#include "worldobject/worldobject.h"

#include "utils/randvec3.h"
#include "utils/handle/handle.h"
#ifndef VOXELLANCER_HEADLESS_SERVER
#include "player.h"
#endif
#include "worldobject/worldobjectinfo.h"


BattleScenario::BattleScenario(World& world):
    BaseScenario(world)
{
}

Ship* BattleScenario::playerShip() const {
    return m_playerShip;
}

void BattleScenario::populateWorld() {

    glow::debug("Create WorldObjects");

    Ship *playerShip = worldObjectBuilder("bolt").buildShip();
    m_playerShip = playerShip;
    playerShip->transform().setPosition(glm::vec3(0, 0, 10));
    playerShip->info().setName("BOLT");
    playerShip->info().setShowOnHud(false);
    playerShip->info().setCanLockOn(false);

    // Two forces fight each other and the player.
    auto& factions = m_world->factionMatrix();
    factions.getRelationToPlayer(factions.pirateFaction()).setFriendliness(-100);
    factions.getRelationToPlayer(factions.unknownFaction()).setFriendliness(-100);
    factions.getRelation(factions.pirateFaction(), factions.unknownFaction()).setFriendliness(-100);
    playerShip->character()->setFaction(factions.playerFaction());

    m_world->god().scheduleSpawn(playerShip);
#ifndef VOXELLANCER_HEADLESS_SERVER
    if (m_world->hasPresentation()) {
        m_world->player().setShip(playerShip);
    }
#endif

    // create enemy ai driven ship
    Ship *aitester = worldObjectBuilder("scrapper").buildShip();
    aitester->transform().setPosition(glm::vec3(0, 0, 10));

    aitester->info().setName("BOLT");
    aitester->info().setShowOnHud(false);
    aitester->character()->setTask(std::make_shared<FightTask>(aitester->boardComputer(), std::vector<Handle<WorldObject>>{ playerShip->handle<WorldObject>() }));

    //m_world->god().scheduleSpawn(aitester);


    // create two opposing enemy forces
    populateBattle(3, 3);

    glow::debug("Initial spawn");
    m_world->god().spawn();
}

void BattleScenario::populateBattle(int numberOfEnemies1, int numberOfEnemies2) {
    std::vector<Ship*> fleet1;
    std::vector<Ship*> fleet2;
    for (int e = 0; e < numberOfEnemies1; e++) {
        Ship *ship = worldObjectBuilder("scrapper").buildShip();
        float r = 600;
        ship->transform().move(RandVec3::rand(0.0f, r) + glm::vec3(-200, 0, -200));

        ship->info().setName("enemy2");
        ship->character()->setFaction(m_world->factionMatrix().pirateFaction());
        ship->info().setShowOnHud(true);
        ship->info().setCanLockOn(true);

        m_world->god().scheduleSpawn(ship);
        fleet2.push_back(ship);
    }
    for (int e = 0; e < numberOfEnemies2; e++) {
        Ship *ship = worldObjectBuilder("scrapper").buildShip();
        float r = 600;
        ship->transform().move(RandVec3::rand(0.0f, r) + glm::vec3(200, 0, -200));
        ship->info().setName("enemy1");
        ship->character()->setFaction(m_world->factionMatrix().unknownFaction());
        ship->info().setShowOnHud(true);

        m_world->god().scheduleSpawn(ship);
        fleet1.push_back(ship);
    }

    spawnCapital(fleet1);

    setTargets(fleet1, fleet2);
    setTargets(fleet2, fleet1);
}

void BattleScenario::spawnCapital(const std::vector<Ship*>& enemies) {
    Ship *ship = worldObjectBuilder("liberator").buildShip();
    ship->info().setShowOnHud(true);
    ship->info().setCanLockOn(true);

    ship->transform().move(glm::vec3(-200, 300, -200));
    ship->character()->setFaction(m_world->factionMatrix().pirateFaction());

    std::vector<Handle<WorldObject>> enemyHandles;
    for (Ship* enemy : enemies) {
        Handle<WorldObject> handle = enemy->handle<WorldObject>();
        enemyHandles.push_back(handle);
    }
    ship->character()->setTask(std::make_shared<FightTask>(ship->boardComputer(), enemyHandles));
    m_world->god().scheduleSpawn(ship);
}

void BattleScenario::setTargets(const std::vector<Ship*>& fleet, const std::vector<Ship*>& enemies) {
    static std::mt19937 randomEngine(std::random_device{}());
    std::vector<Handle<WorldObject>> enemyHandles;
    for (Ship* enemy : enemies) {
        enemyHandles.push_back(enemy->handle<WorldObject>());
    }
    if (m_playerShip) {
        enemyHandles.push_back(m_playerShip->handle<WorldObject>());
    }
    for (Ship* ship : fleet) {
        std::shuffle(enemyHandles.begin(), enemyHandles.end(), randomEngine);
        ship->character()->setTask(std::make_shared<FightTask>(ship->boardComputer(), enemyHandles));
    }
}
