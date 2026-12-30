#include <bandit/bandit.h>

#include <string>

#include "equipment/weapontuning.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"

using namespace bandit;

go_bandit([]() {
    describe("Weapon tuning", []() {
        before_each([]() {
            PropertyManager::instance()->load("data/config.ini");
            PropertyDirectory("data/equipment/weapons").read();
            PropertyDirectory("data/equipment/projectiles").read();
        });

        it("offers every field of a gun", []() {
            const WeaponTuning tuning("pulselaser");
            AssertThat(tuning.fields()[0].label, Equals(std::string("VELOCITY U/S")));
            AssertThat(tuning.fields().size(), Equals(11u));
        });
    });
});
