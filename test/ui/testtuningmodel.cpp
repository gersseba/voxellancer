#include <bandit/bandit.h>

#include <filesystem>

#include "equipment/rocketcatalog.h"
#include "scenarios/weaponrangescenario.h"
#include "settings/settingsstore.h"
#include "campaign/conquest/ui/conquestmapeffects.h"
#include "ui/tuningmodel.h"
#include "voxeleffect/combateffects.h"

using namespace bandit;

go_bandit([]() {
    describe("virtual base tuning", []() {
        it("steps through the guns, rockets and effect groups of its section", []() {
            SettingsStore store(std::filesystem::temp_directory_path() / "voxellancer-tuning-model-test.ini");
            CombatEffects effects;
            conquest::MapEffectSettings mapEffects;
            World* none = nullptr;
            TuningModel model(store, effects, mapEffects, [&]() -> World& { return *none; });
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

        it("edits the campaign map effects live and keeps them when its group changes", []() {
            using conquest::MapEffectSettings;
            SettingsStore store(std::filesystem::temp_directory_path() / "voxellancer-tuning-map-test.ini");
            CombatEffects effects;
            MapEffectSettings mapEffects;
            World* none = nullptr;
            TuningModel model(store, effects, mapEffects, [&]() -> World& { return *none; });
            model.setActive(true);
            model.setSection(TuningModel::Section::Map);
            AssertThat(model.mapVisible(), IsTrue());
            AssertThat(model.effectsVisible(), IsFalse());
            AssertThat(model.itemCount(), Equals<std::size_t>(MapEffectSettings::GroupCount));
            AssertThat(model.itemName(), Equals(mapEffects.name(MapEffectSettings::SunFlares)));
            model.configuration().set(MapEffectSettings::FlareSize, 6.0f);
            AssertThat(mapEffects.value(MapEffectSettings::SunFlares, MapEffectSettings::FlareSize), Equals(6.0f));
            model.step(1);
            AssertThat(model.mapGroup(), Equals(MapEffectSettings::SunSparks));
            AssertThat(model.itemName(), Equals(mapEffects.name(MapEffectSettings::SunSparks)));
            model.step(1);
            AssertThat(model.mapGroup(), Equals(MapEffectSettings::Lightning));
            model.step(1);
            AssertThat(model.mapGroup(), Equals(MapEffectSettings::SunFlares));
            model.configuration().reset();
            AssertThat(mapEffects.value(MapEffectSettings::SunFlares, MapEffectSettings::FlareSize),
                Equals(mapEffects.fields(MapEffectSettings::SunFlares)[MapEffectSettings::FlareSize].initial));
            model.setActive(false);
            AssertThat(model.mapVisible(), IsFalse());
        });
    });
});
