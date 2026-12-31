#pragma once

#include <cstddef>
#include <string>

#include "combat/combatscenario.h"
#include "combat/shiploadout.h"
#include "equipment/weaponcatalog.h"

// A single-gun fighter with unlimited energy against a passive, unarmed cruiser: one combat setup.
class WeaponRangeScenario : public CombatScenario {
public:
    static constexpr int ScenarioId = 10;
    static constexpr std::size_t GunCount = WeaponCatalogSize;
    static std::string gunKey(std::size_t index);
    static std::string gunName(std::size_t index);

    explicit WeaponRangeScenario(World& world);
    // The fighter flies with the fit chosen in the virtual base instead of one test gun.
    WeaponRangeScenario(World& world, ShipLoadout fighter);
    void selectGun(std::size_t index);
    void selectNumber(unsigned number);
    void update(float deltaSec);
    std::size_t selectedGun() const { return m_selectedGun; }
    const std::string& selectedName() const { return m_selectedName; }
    bool showSelection() const { return m_noticeRemaining > 0; }
    Ship* targetShip() { return ship(0); }

protected:
    void populateWorld() override;

private:
    std::size_t m_selectedGun = 0;
    std::string m_selectedName;
    float m_noticeRemaining = 0;
    bool m_fitted = false;
};
