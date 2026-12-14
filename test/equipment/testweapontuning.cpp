#include <bandit/bandit.h>

#include <string>

#include "equipment/weapontuning.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"

using namespace bandit;

go_bandit([]() {
    describe("Weapon tuning for rocket launchers", []() {
        before_each([]() {
            PropertyManager::instance()->load("data/config.ini");
            PropertyDirectory("data/equipment/weapons").read();
            PropertyDirectory("data/equipment/projectiles").read();
        });

        it("tunes only the interval and the energy per trigger", []() {
            const WeaponTuning tuning("hornetlauncher");
            AssertThat(tuning.splash(), IsFalse());
            AssertThat(tuning.fields().size(), Equals(2u));
            AssertThat(tuning.fields()[0].label, Equals(std::string("INTERVAL SEC")));
            AssertThat(tuning.fields()[1].label, Equals(std::string("ENERGY / TRIGGER")));
        });

        it("starts from the launcher's authored interval", []() {
            const WeaponTuning tuning("hornetlauncher");
            AssertThat(tuning.value(0), EqualsWithDelta(2.0f, 1e-4f));
        });

        it("keeps the gun fields unchanged", []() {
            const WeaponTuning tuning("pulselaser");
            AssertThat(tuning.fields()[0].label, Equals(std::string("VELOCITY U/S")));
            AssertThat(tuning.fields().size() > 2u, IsTrue());
        });
    });
});
