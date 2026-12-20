#include <bandit/bandit.h>

#include <filesystem>

#include "equipment/rocketcatalog.h"
#include "scenarios/weaponrangescenario.h"
#include "settings/settingsstore.h"
#include "ui/tuningmodel.h"
#include "voxeleffect/combateffects.h"

using namespace bandit;

go_bandit([]() {
    describe("virtual base tuning", []() {
        it("steps through the guns, rockets and effect groups of its section", []() {
            SettingsStore store(std::filesystem::temp_directory_path() / "voxellancer-tuning-model-test.ini");
            CombatEffects effects;
            World* none = nullptr;
            TuningModel model(store, effects, [&]() -> World& { return *none; });
            model.setActive(true);
            AssertThat(model.effectsVisible(), IsFalse());
            AssertThat(model.itemName(), Equals(WeaponRangeScenario::gunName(0)));
            model.step(-1);
            AssertThat(model.itemName(), Equals(WeaponRangeScenario::gunName(WeaponRangeScenario::GunCount - 1)));
            model.setSection(TuningModel::Section::Rockets);
            AssertThat(model.itemCount(), Equals<std::size_t>(rockets::TypeCount));
            model.setSection(TuningModel::Section::Effects);
            AssertThat(model.effectsVisible(), IsTrue());
            model.selectEffectGroup(CombatEffectSettings::GroupCount + 1);
            AssertThat(model.effectGroup(), Equals<std::size_t>(1));
            model.setActive(false);
            AssertThat(model.effectsVisible(), IsFalse());
        });
    });
});
