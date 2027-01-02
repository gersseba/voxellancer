#pragma once

#include <array>
#include <list>
#include <memory>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "equipment/enginepower.h"
#include "equipment/gear.h"
#include "equipment/rocketbay.h"
#include "equipment/enginestate.h"

#include "crewrole.h"
#include "worldobjectinfo.h"

#include "utils/observer.h"
#include "utils/observable.h"


class EngineSlot;
class Hardpoint;
class HardpointVoxel;
class ShieldSlot;
class WorldObject;
class ComponentsInfo;
class Voxel;
class ShieldGeneratorVoxel;
class EnergyGeneratorVoxel;
class CargoVoxel;
class CrewVoxel;

/**
 * Module of the WorldObject that is responsible for managing all
 * the components of a WorldObject (Engines, Weapons) and their respective
 * slots.
 * Also provides functions to trigger actions or retrieve values from
 * a whole category of components. (like, fire all weapons, set all engines)
 */
class WorldObjectComponents : public Observable, public Observer {
public:
    WorldObjectComponents(WorldObject* worldObject);
    ~WorldObjectComponents();

    WorldObject* worldObject();
    const WorldObject* worldObject() const;

    void addEngineSlot(std::shared_ptr<EngineSlot> engineSlot);
    void removeEngineSlot(EngineSlot* engineSlot);

    /**
     * Access EngineSlots either by index in the model or all of them
     * at a time
     */
    std::shared_ptr<EngineSlot> engineSlot(int index);
    std::list<std::shared_ptr<EngineSlot>>& engineSlots();

    /**
     * Poll all installed engines for accumulated power
     */
    EnginePower enginePower() const;

    /**
     * Base handling of the hull (see ShipHandling) and the number of engine slots
     * it was authored for; engines then only contribute their thrust rating.
     */
    void setHandling(const ShipHandling& handling, std::size_t engineSlots);
    const ShipHandling& handling() const { return m_handling; }
    std::size_t handlingEngineSlots() const { return m_handlingEngineSlots; }

    /**
     * Acceleration of all engines accumulated;
     */
    Acceleration currentAcceleration() const;

    /**
     * Set relative state on all installed engines,
     * the value returned by engineState() is the last set and doesn't react on
     * possible indivdual changes of engines;
     */
    const EngineState& engineState() const;
    void setEngineState(const EngineState& engineState);


    void addHardpoint(std::shared_ptr<Hardpoint> hardpoint);
    void removeHardpoint(Hardpoint* hardpoint);

    /**
     * Access Hardpoints either by index in the model or all of them
     * at a time
     */
    std::shared_ptr<Hardpoint> hardpoint(int index);
    std::list<std::shared_ptr<Hardpoint>>& hardpoints();

    /**
     * Fire all installed weapons either at a point or a WorldObject
     * What of both will actually trigger an action depends on the weapons
     * aimType
     */
    void fireAtPoint(const glm::vec3& point, bool checkFriendlyFire);
    void fireGunsAtCrosshair(const glm::vec3& point, bool checkFriendlyFire);
    // Every gun computes its own intercept, so guns of different speeds all meet the same voxel:
    // the given one (or the survivor nearest to it), otherwise the one nearest the center of mass.
    void fireGunsWithLead(WorldObject& target, bool checkFriendlyFire,
        const std::optional<glm::ivec3>& cell = std::nullopt);

    // The rocket launcher mount: a bay of rockets fired from the ship's nose, the target optional.
    // launchRocket fires the next rocket in inventory order (false while cooling down or empty);
    // launchRocketAi only fires when the AI judges the shot worth it, judging worse with low accuracy.
    rockets::Bay& rocketBay() { return m_rocketBay; }
    const rockets::Bay& rocketBay() const { return m_rocketBay; }
    bool launchRocket(WorldObject* target);
    bool launchRocketAi(WorldObject* target, float accuracy);
    void configureWeaponEnergy(float capacity, float regeneration, float delay);
    float weaponEnergy() const;
    float weaponEnergyCapacity() const;
    float weaponEnergyRegeneration() const;
    float weaponEnergyRechargeRemaining() const;
    float weaponEnergyDelay() const { return m_weaponEnergyDelay; }
    bool hasFiniteWeaponEnergy() const { return m_weaponEnergyCapacity > 0; }
    bool consumeWeaponEnergy(float amount);
    // Field Shunt: the shield pays for the energy of a shot, down to breaking; false without a working shield.
    bool canShuntShield() const;
    bool shuntShield(float energy);
    // Hits of disrupting warheads (gear::disruption): drained weapon energy, and engines that are off for a moment.
    void drainWeaponEnergy(float amount);
    void scrambleEngines(float disruption);
    bool enginesScrambled() const { return m_scrambled > 0; }
    // The voxel nearest to the point (world space) of the kind a seeker mod looks for.
    std::optional<glm::ivec3> nearestModule(gear::Mod seeker, const glm::vec3& from) const;
    float effectiveGunEnergyCost(float amount) const;
    void setWeaponEnergyUpgradeBonuses(float regenerationMultiplier, float shieldedDiscount);
    void refillWeaponEnergy();
    // Reactor mod with a risk: drain per hit taken and blackouts while in a fight.
    void setReactorMod(gear::Mod mod, std::uint32_t seed);
    bool blackedOut() const { return m_blackoutRemaining > 0; }
    // Queues enough damage to destroy one energy core voxel, picked by the seed.
    void breakEnergyCore(std::uint32_t seed);
    float energyGeneratorFraction() const;
    const std::vector<Voxel*>& energyGenerators() const;
    // Cargo voxels still alive; a ship's hold is made of them.
    std::size_t cargoVoxels() const;

    /**
     * The crew. Everybody has a station (a crew voxel); what they do is lost with it:
     * the captain flies the ship, and without gunners aboard also fires its guns; each gunner engages one
     * enemy; the engineers keep shields and energy regenerating; the navigator keeps the ship agile.
     */
    std::size_t crew(CrewRole role) const { return m_crew[static_cast<std::size_t>(role)].size(); }
    // Stations the object was built with.
    std::size_t crewPosts(CrewRole role) const { return m_crewPosts[static_cast<std::size_t>(role)]; }
    const std::vector<CrewVoxel*>& crewStations(CrewRole role) const { return m_crew[static_cast<std::size_t>(role)]; }
    // Objects without a captain's station fly by themselves.
    bool hasCaptain() const { return crewPosts(CrewRole::Captain) == 0 || crew(CrewRole::Captain) > 0; }
    // How many enemies the guns can engage at once.
    std::size_t gunTargetLimit() const { return startedWithGunners() ? crew(CrewRole::Gunner) : 1; }
    // Takes out a station nobody serves at, before the fight: what it does is missing from the start. A ship that
    // starts without any gunner is fired by its captain like a small one.
    void removeEmptyStation(CrewVoxel* station);
    // A bit per crew station that is there, by CrewVoxel::station().
    std::uint32_t stationBits() const;
    // The same for the stations nobody was sent to (removeEmptyStation): they were never lost.
    std::uint32_t emptyStations() const { return m_emptyStations; }
    bool startedWithGunners() const { return m_startedWithGunners; }
    // Whether the object had guns or energy generators and has none left.
    bool lostAllGuns() const;
    bool lostAllEnergy() const { return m_totalEnergyGenerators > 0 && m_energyGenerators.empty(); }

    /**
     * Add and query shields
     */
    void addShieldSlot(std::shared_ptr<ShieldSlot>& shieldSlot);

    std::list<std::shared_ptr<ShieldSlot>>& shieldSlots();
    float shieldGeneratorFraction() const;
    const std::vector<Voxel*>& shieldGenerators() const;

    /**
     * Make shield absorb damage. Return damage that couldn't be absorbed
     * and thus is to be applied to the voxels.
     */
    float compensateDamage(float damage);
    void noteShipHit(float tickDuration);


    /**
     * Update all components
     */
    void update(float deltaSec);

    const ComponentsInfo& componentsInfo() const;

private:
    friend class ShieldGeneratorVoxel;
    friend class EnergyGeneratorVoxel;
    friend class CargoVoxel;
    friend class CrewVoxel;
    void addShieldGenerator(Voxel* voxel);
    void removeShieldGenerator(Voxel* voxel);
    void addCargo(Voxel* voxel);
    void removeCargo(Voxel* voxel);
    void addCrew(CrewRole role, CrewVoxel* voxel);
    void removeCrew(CrewRole role, CrewVoxel* voxel);
    float crewFraction(CrewRole role) const;
    void addEnergyGenerator(Voxel* voxel);
    void removeEnergyGenerator(Voxel* voxel);

protected:
    void fireGuns(const glm::vec3& point, WorldObject* leadTarget, bool checkFriendlyFire,
        bool compensateVelocity = false, const std::optional<glm::ivec3>& leadCell = std::nullopt);
    WorldObject* m_worldObject;

    std::list<std::shared_ptr<EngineSlot>> m_engineSlots;
    std::list<std::shared_ptr<Hardpoint>> m_hardpoints;
    rockets::Bay m_rocketBay;
    unsigned m_rocketShots = 0;
    std::list<std::shared_ptr<ShieldSlot>> m_shieldSlots;
    std::vector<Voxel*> m_shieldGenerators;
    std::size_t m_totalShieldGenerators = 0;
    std::vector<Voxel*> m_energyGenerators;
    std::size_t m_totalEnergyGenerators = 0;
    std::vector<Voxel*> m_cargo;
    std::array<std::vector<CrewVoxel*>, CrewRoleCount> m_crew;
    std::array<std::size_t, CrewRoleCount> m_crewPosts{};
    bool m_startedWithGunners = false;
    std::uint32_t m_emptyStations = 0;
    bool m_lostGun = false;

    std::unique_ptr<ComponentsInfo> m_componentsInfo;
    ShipHandling m_handling;
    std::size_t m_handlingEngineSlots = 0;

    EngineState m_engineState;
    float m_weaponEnergy = 0, m_weaponEnergyCapacity = 0, m_weaponEnergyRegeneration = 0;
    float m_weaponEnergyDelay = 0, m_weaponEnergyRechargeRemaining = 0;
    float m_energyRegenerationMultiplier = 1, m_shieldedEnergyDiscount = 0;
    std::size_t m_fireOffset = 0;
    gear::ReactorModifier m_reactorRisk;
    std::uint32_t m_reactorSeed = 0, m_reactorRolls = 0;
    float m_fightSeconds = 0, m_blackoutRemaining = 0;
    float m_scrambled = 0, m_scrambleImmunity = 0;


    virtual void updateObserver();
};

