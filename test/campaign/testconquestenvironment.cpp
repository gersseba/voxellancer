#include <bandit/bandit.h>

#include <algorithm>
#include <limits>
#include <stdexcept>

#include "campaign/conquest/conquestenvironment.h"
#include "campaign/conquest/conquestsession.h"
#include "campaign/conquest/ui/combatbackdrop.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"

using namespace bandit;
using namespace conquest;
using Body = CombatEnvironment::BodyKind;
using procedural::CoverLayout;

namespace {
    void loadData() {
        PropertyManager::instance()->load("data/config.ini");
        PropertyManager::instance()->load("data/voxels.ini", "voxels");
        PropertyDirectory("data/worldobjects").read();
        PropertyDirectory("data/equipment/engines").read();
        PropertyDirectory("data/equipment/shields").read();
        PropertyDirectory("data/equipment/weapons").read();
        PropertyDirectory("data/equipment/projectiles").read();
    }

    const Node& named(const ConquestWorld& world, const std::string& name) {
        for (const auto& entry : world.nodes())
            if (entry.second.name == name) return entry.second;
        throw std::runtime_error("no node " + name);
    }

    bool shows(const CombatEnvironment& environment, Body kind, NodeId node) {
        return std::any_of(environment.bodies.begin(), environment.bodies.end(),
            [&](const auto& body) { return body.kind == kind && body.variant == node; });
    }
}

go_bandit([] {
    describe("Conquest combat environment", [] {
        before_each([] { loadData(); });

        it("has a look for every biome", [] {
            for (std::uint8_t i = 0; i < BiomeTypeCount; ++i) {
                const auto type = static_cast<BiomeType>(i);
                AssertThat(*biomeByKey(biomeKey(type)) == type, IsTrue());
                // The map has no gravity well, so there is nothing around it.
                const auto shown = decodeEnvironment(encodeEnvironment(showcaseEnvironment(biomeKey(type))));
                AssertThat(shown.bodies.empty(), Equals(type == BiomeType::GravityWell));
            }
            AssertThat(biomeByKey("swamp").has_value(), IsFalse());
            AssertThrows(std::invalid_argument, showcaseEnvironment("swamp"));
            AssertThat(biomeEnvironment(BiomeType::Nebula).cloud.density > 0, IsTrue());
            AssertThat(biomeEnvironment(BiomeType::IonStorm).cloud.lightning > biomeEnvironment(BiomeType::Nebula).cloud.lightning, IsTrue());
            AssertThat(biomeEnvironment(BiomeType::AsteroidField).cover.layout == CoverLayout::AsteroidField, IsTrue());
            AssertThat(biomeEnvironment(BiomeType::DebrisField).cover.layout == CoverLayout::DebrisCluster, IsTrue());
            AssertThat(biomeEnvironment(BiomeType::DebrisField).debris.kind == CombatEnvironment::Drift::Wreckage, IsTrue());
            AssertThat(biomePalette(BiomeType::Nebula, 0)[1] == biomePalette(BiomeType::Nebula, 1)[1], IsFalse());
        });

        it("follows the place of the fight on the map", [] {
            const ConquestSession session;
            const auto& world = session.world();
            const auto& nebula = named(world, "RIM NEBULA");
            const auto heart = environmentAt(world, nebula.position, 3);
            const auto rim = environmentAt(world, nebula.position - glm::vec2(nebula.extent * 0.95f, 0), 3);
            AssertThat(rim.cloud.density, IsGreaterThan(0.0f));
            AssertThat(heart.cloud.density, IsGreaterThan(rim.cloud.density * 1.5f));
            AssertThat(heart.cloud.colors == biomePalette(BiomeType::Nebula, nebula.look), IsTrue());
            // Open space now and then has a stray line of rocks.
            AssertThat(environmentAt(world, glm::vec2(40.0f), 4).cover.layout == CoverLayout::AsteroidLine, IsTrue());
            AssertThat(environmentAt(world, glm::vec2(40.0f), 5).cover.layout == CoverLayout::Empty, IsTrue());
        });

        it("shows the worlds and bases nearby, beyond the fight", [] {
            const ConquestSession session;
            const auto& world = session.world();
            const auto& haven = named(world, "HAVEN");
            const auto& station = named(world, "HAVEN STATION");
            const auto environment = environmentAt(world, station.position + glm::vec2(0.05f, 0), 9);
            AssertThat(shows(environment, Body::Planet, haven.id), IsTrue());
            AssertThat(shows(environment, Body::Station, station.id), IsTrue());
            AssertThat(shows(environment, Body::Planet, named(world, "NADIR").id), IsFalse());
            for (const auto& entry : world.nodes()) {
                const auto place = environmentAt(world, entry.second.position + glm::vec2(entry.second.radius + 0.02f, 0), entry.first);
                AssertThat(std::any_of(place.bodies.begin(), place.bodies.end(), [](const auto& b) { return b.kind == Body::Sun; }), IsTrue());
                for (const auto& body : place.bodies)
                    AssertThat(glm::length(body.position) - body.radius >= CombatEnvironment::ClearRadius - 1.0f, IsTrue());
            }
        });

        it("does not give away a hidden base", [] {
            const ConquestSession session;
            const auto& dock = named(session.world(), "GUTTER DOCK");
            AssertThat(dock.hidden && !dock.revealed, IsTrue());
            AssertThat(shows(environmentAt(session.world(), dock.position + glm::vec2(0.05f, 0), 1), Body::Station, dock.id), IsFalse());
        });

        it("survives the byte form and rejects what cannot be drawn", [] {
            const auto original = showcaseEnvironment("debris_field");
            const auto bytes = encodeEnvironment(original);
            const auto copy = decodeEnvironment(bytes);
            AssertThat(encodeEnvironment(copy) == bytes, IsTrue());
            AssertThat(copy.cover.density, Equals(original.cover.density));
            AssertThat(copy.bodies.size(), Equals(original.bodies.size()));
            auto cut = bytes;
            cut.pop_back();
            AssertThrows(std::runtime_error, decodeEnvironment(cut));
            auto broken = original;
            broken.cloud.opacity = std::numeric_limits<float>::quiet_NaN();
            AssertThrows(std::runtime_error, decodeEnvironment(encodeEnvironment(broken)));
            broken = original;
            broken.bodies.at(0).radius = -1;
            AssertThrows(std::runtime_error, decodeEnvironment(encodeEnvironment(broken)));
        });

        it("fills as much space with clouds as the density asks for", [] {
            auto environment = biomeEnvironment(BiomeType::Nebula);
            environment.cloud.density = 0.1f;
            const auto thin = CombatBackdrop::cloudCubes(environment);
            environment.cloud.density = 0.3f;
            const auto thick = CombatBackdrop::cloudCubes(environment);
            AssertThat(thin.empty(), IsFalse());
            AssertThat(float(thick.size()) / float(thin.size()), EqualsWithDelta(3.0f, 0.5f));
            // The same for everybody in the fight.
            const auto again = CombatBackdrop::cloudCubes(environment);
            AssertThat(again.size() == thick.size() && again.front().place == thick.front().place, IsTrue());
            environment.cloud.opacity *= 0.5f;
            AssertThat(CombatBackdrop::cloudCubes(environment).back().color.a < thick.back().color.a, IsTrue());
            environment.cloud.density = 0;
            AssertThat(CombatBackdrop::cloudCubes(environment).empty(), IsTrue());
        });
    });
});
