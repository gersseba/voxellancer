#pragma once

#include <memory>
#include <optional>

#include <vector>

#include "campaign/conquest/conquesteconomy.h"
#include "combat/combat.h"
#include "scenarios/basescenario.h"
#include "utils/handle/handle.h"

class Ship;
class WorldObject;

// Plays one conquest fight with the combat layer: the player's ship, allies from the same
// fleet and the opposing fleet's ships. It only reports ship counts back.
class ConquestCombatScenario : public BaseScenario {
public:
    static constexpr int ScenarioId = 20;

    struct Plan {
        unsigned hostiles = 1;
        // The player's fleet; the first ship is the flagship the player flies.
        std::vector<conquest::OwnedShip> fleet{conquest::newShip(0)};
        // The opposing ships when they are known (then `hostiles` is ignored); otherwise
        // `hostiles` generic raiders.
        std::vector<conquest::OwnedShip> hostileShips;
        // The flagship takes no damage (the player's invulnerability setting).
        bool invulnerable = false;
    };

    ConquestCombatScenario(World& world, Plan plan);
    void update();
    bool finished() const { return m_runner && m_runner->finished(); }
    bool playerAlive() const;
    unsigned alliesSurvived() const;
    unsigned hostilesRemaining() const;
    unsigned alliesTotal() const { return m_plan.fleet.empty() ? 0 : static_cast<unsigned>(m_plan.fleet.size() - 1); }
    unsigned hostilesTotal() const {
        return m_plan.hostileShips.empty() ? m_plan.hostiles : static_cast<unsigned>(m_plan.hostileShips.size());
    }
    Ship* playerShip() const { return m_player; }
    // The fighting wingman of the player's fleet (index 1 and up) while it is alive, otherwise nothing.
    std::optional<voxellancer::protocol::EntityId> wingman(std::size_t fleetIndex) const;
    // Another player's fleet joins the fight beside the first one; returns its index. The ships fly under
    // AI until a player takes the flagship over (fleetActors()[0]).
    std::size_t addFleet(const std::vector<conquest::OwnedShip>& fleet);
    // An enemy fleet arrives from beyond the arena and closes in on the fight.
    void addHostiles(const std::vector<conquest::OwnedShip>& ships);
    std::vector<voxellancer::protocol::EntityId> fleetActors(std::size_t joined) const;
    // Which ships of a joined fleet are still alive, and what rockets they have left (in fleet order).
    std::vector<bool> fleetAlive(std::size_t joined) const;
    std::vector<std::vector<rockets::Stack>> fleetRockets(std::size_t joined) const;
    void resumeAi(voxellancer::protocol::EntityId actor);
    // The rockets each ship of the player's fleet has left (in plan order); a ship that is gone keeps its stock.
    std::vector<std::vector<rockets::Stack>> rocketsLeft() const;
    // True for the opposing ships; the server marks them hostile for the client.
    bool isHostile(voxellancer::protocol::EntityId actor) const { return m_runner && m_runner->isHostile(actor); }

protected:
    void populateWorld() override;

private:
    Plan m_plan;
    std::unique_ptr<CombatRunner> m_runner;
    Ship* m_player = nullptr;
    std::vector<Handle<WorldObject>> m_fleetHandles;
    struct Joined {
        std::vector<conquest::OwnedShip> fleet;
        std::vector<Handle<WorldObject>> handles;
        std::vector<voxellancer::protocol::EntityId> actors;
    };
    std::vector<Joined> m_joined;
    unsigned m_arrivals = 0;
};
