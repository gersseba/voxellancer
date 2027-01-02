#include "physics/impactfeel.h"
#include <bandit/bandit.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include "equipment/gear.h"
#include "voxeleffect/combateffects.h"

using namespace bandit;

go_bandit([]() {
    describe("combat effect presentation",[]() {
        using S = CombatEffectSettings;
        it("applies per-gun sliders live to tracked projectiles and resets only that group",[]() {
            CombatEffects effects;
            effects.beginProjectiles();
            effects.projectile({1,1},0,{0,0,0},{0,0,-1});
            effects.endProjectiles();
            const auto initial = effects.build({0,0,10}).front().extent.x;
            effects.settings.set(0,S::ProjectileSize,initial*2);
            AssertThat(effects.build({0,0,10}).front().extent.x,Equals(initial*2));
            const auto other = effects.settings.value(1,S::ProjectileSize);
            effects.settings.reset(0);
            AssertThat(effects.build({0,0,10}).front().extent.x,Equals(initial));
            AssertThat(effects.settings.value(1,S::ProjectileSize),Equals(other));
            AssertThrows(std::invalid_argument,effects.settings.set(0,S::TrailSegments,1.5f));
            AssertThrows(std::invalid_argument,effects.settings.set(0,S::MuzzleTime,
                std::numeric_limits<float>::quiet_NaN()));
        });
        it("keeps trails behind observed travel and expires them without creating a hit",[]() {
            CombatEffects effects;
            effects.beginProjectiles();
            effects.projectile({1,1},3,{0,0,0},{0,0,-1});
            effects.endProjectiles();
            effects.advance(0.02f);
            effects.beginProjectiles();
            effects.projectile({1,1},3,{0,0,-10},{0,0,-1});
            effects.endProjectiles();
            effects.beginProjectiles();
            effects.endProjectiles();
            const auto& trail = effects.build({0,0,10});
            AssertThat(trail.empty(),IsFalse());
            for (const auto& box : trail) {
                AssertThat(box.position.z <= 0 && box.position.z >= -10,IsTrue());
            }
            effects.advance(0.6f);
            effects.beginProjectiles();
            effects.endProjectiles();
            AssertThat(effects.build({0,0,10}).empty(),IsTrue());
        });
        it("keeps shot and trail transforms finite along principal axes",[]() {
            CombatEffects effects;
            const glm::vec3 directions[] = {
                {0,0,-1}, {0,0,1}, {1,0,0}, {0,1,0}
            };
            for (std::size_t i = 0; i < std::size(directions); ++i) {
                effects.clear();
                effects.beginProjectiles();
                effects.projectile({static_cast<std::uint32_t>(i + 1),1},0,{0,0,0},directions[i]);
                effects.endProjectiles();
                effects.advance(0.02f);
                effects.beginProjectiles();
                effects.projectile({static_cast<std::uint32_t>(i + 1),1},0,directions[i]*10.0f,directions[i]);
                effects.endProjectiles();
                effects.fire(0,{0,0,0},directions[i]);
                effects.impact(0,directions[i]*10.0f,directions[i]);
                const auto& boxes = effects.build({0,0,20});
                const auto renderedForward = boxes.front().orientation*glm::vec3(0,0,1);
                AssertThat(glm::distance(renderedForward,glm::normalize(directions[i])) < 0.0001f,
                    IsTrue());
                for (const auto& box : boxes) {
                    for (const float value : {box.position.x,box.position.y,box.position.z,
                             box.extent.x,box.extent.y,box.extent.z,
                             box.orientation.x,box.orientation.y,box.orientation.z,box.orientation.w})
                        AssertThat(std::isfinite(value),IsTrue());
                }
            }
        });
        it("keeps default projectile trails compact near the firing ship",[]() {
            CombatEffects effects;
            effects.beginProjectiles();
            effects.projectile({1,1},0,{0,0,0},{0,0,-1});
            effects.endProjectiles();
            effects.advance(0.02f);
            effects.beginProjectiles();
            effects.projectile({1,1},0,{0,0,-20},{0,0,-1});
            effects.endProjectiles();

            const auto& boxes = effects.build({0,0,10});
            AssertThat(boxes.size() > std::size_t(2),IsTrue());
            for (std::size_t i = 2; i < boxes.size(); ++i) {
                AssertThat(boxes[i].position.z <= -19.0f,IsTrue());
                AssertThat(boxes[i].position.z >= -20.0f,IsTrue());
            }
        });
        it("widens distant shots so they stay visible, up to a limit",[]() {
            CombatEffects effects;
            effects.beginProjectiles();
            effects.projectile({1,1},0,{0,0,0},{0,0,-1});
            effects.endProjectiles();
            const auto width = effects.settings.value(0,S::ProjectileSize);
            AssertThat(effects.build({0,0,20}).front().extent.x,Equals(width));
            const auto far = effects.build({0,0,200}).front().extent.x;
            AssertThat(far > width,IsTrue());
            AssertThat(effects.build({0,0,1500}).front().extent.x <= width*5.001f,IsTrue());
            effects.settings.set(0,S::ProjectileSize,0);
            AssertThat(effects.build({0,0,200}).empty(),IsTrue());
        });
        it("shows the tier of a gun and of thrusters by size and light, and beats from the accent tier on",[]() {
            const auto shot = [](unsigned mk) {
                CombatEffects effects;
                effects.beginProjectiles();
                effects.projectile({1,1},0,{0,0,0},{0,0,-1},mk);
                effects.endProjectiles();
                return effects.build({0,0,20});
            };
            AssertThat(shot(4).front().extent.x > shot(1).front().extent.x,IsTrue());
            AssertThat(shot(4).front().extent.x < shot(1).front().extent.x*1.5f,IsTrue());
            AssertThat(shot(4).size(),Equals(shot(1).size()));
            AssertThat(shot(gear::AccentMk).size() > shot(4).size(),IsTrue());
            const auto plume = [](unsigned mk, float thrust) {
                CombatEffects effects;
                effects.beginProjectiles();
                effects.exhaust({0,0,0},{0,0,1},thrust,1,{0,0,1},mk);
                effects.endProjectiles();
                float length = 0;
                for (const auto& box : effects.build({0,0,20})) length = std::max(length,box.extent.z);
                // The glow lasts for the frame it was reported in.
                effects.beginProjectiles();
                AssertThat(effects.build({0,0,20}).empty(),IsTrue());
                return length;
            };
            AssertThat(plume(1,1),Equals(0.0f));
            AssertThat(plume(3,0),Equals(0.0f));
            AssertThat(plume(3,1) > plume(2,1),IsTrue());
            AssertThat(plume(3,1) > plume(3,0.5f),IsTrue());
        });
        it("keeps the thruster plumes when shields use up the box budget",[]() {
            const auto boxes = [](bool thrusting) {
                CombatEffects effects;
                effects.settings.set(S::Global,S::BoxBudget,256);
                ShieldEffectBody body;
                body.id = {1,1}; body.type = ShieldType::Sphere; body.fraction = 1; body.radius = 3;
                body.surface = CombatEffects::sphereSurface({},3);
                effects.beginProjectiles();
                if (thrusting) effects.exhaust({0,0,0},{0,0,1},1,1,{1,0,0},5);
                effects.endProjectiles();
                effects.shields({body});
                effects.shieldHit({1,1},{0,0,3},50);
                return effects.build({0,0,20});
            };
            const auto red = [](const std::vector<CombatEffectBox>& drawn) {
                return std::count_if(drawn.begin(),drawn.end(),[](const auto& box) {
                    return box.color.r == 1 && box.color.g == 0 && box.color.b == 0;
                });
            };
            AssertThat(boxes(false).size(),Equals(std::size_t(256)));
            AssertThat(red(boxes(false)),Equals(0));
            AssertThat(red(boxes(true)),Equals(1));
        });
        it("attaches hit patches to translating and rotating shield surfaces",[]() {
            CombatEffects effects;
            effects.settings.set(S::SphereShield,S::IdleLight,0);
            effects.settings.set(S::SphereShield,S::SweepLight,0);
            ShieldEffectBody body;
            body.id = {1,1}; body.type = ShieldType::Sphere; body.fraction = 1;
            body.radius = 3;
            body.surface = CombatEffects::sphereSurface({},3);
            effects.shields({body});
            effects.shieldHit(body.id,{0,0,3},20);
            effects.advance(0.08f);
            const auto original = effects.build({0,0,10});
            AssertThat(original.empty(),IsFalse());
            body.transform.setPosition({10,2,0});
            body.transform.setOrientation(glm::angleAxis(1.0f,glm::vec3(0,1,0)));
            effects.shields({body});
            const auto& moved = effects.build({10,2,10});
            AssertThat(moved.size(),Equals(original.size()));
            for (std::size_t i = 0; i < original.size(); ++i) {
                const auto expected = body.transform.applyTo(original[i].position);
                AssertThat(glm::distance(moved[i].position,expected) < 0.0001f,IsTrue());
            }
        });
        it("builds a bounded grid-aligned voxel shell rather than smooth sphere samples",[]() {
            const auto surface = CombatEffects::sphereSurface({0,0,0},3.5f);
            AssertThat(surface->empty(),IsFalse());
            AssertThat(surface->size() < std::size_t(1500),IsTrue());
            for (const auto& point : *surface) {
                AssertThat(glm::abs(point.normal.x)+glm::abs(point.normal.y)+
                    glm::abs(point.normal.z),Equals(1.0f));
                AssertThat(glm::distance(point.position,glm::vec3(0)) <= 4.5f,IsTrue());
            }
            AssertThrows(std::invalid_argument,CombatEffects::sphereSurface({},0));
        });
        it("feeds the impact physics group to the hit push and restores it on reset",[]() {
            CombatEffects effects;
            effects.settings.set(S::Impact,S::HullPush,9);
            AssertThat(ImpactFeel::get().hullPush,Equals(9.0f));
            effects.settings.reset(S::Impact);
            AssertThat(ImpactFeel::get().hullPush,Equals(3.0f));
        });
        it("shakes lit shield cells after a hit and gives heavy guns more fire shake",[]() {
            CombatEffects effects;
            AssertThat(effects.fireShake(3) > effects.fireShake(0),IsTrue());
            effects.settings.set(S::HullShield,S::IdleLight,0);
            ShieldEffectBody body;
            body.id = {1,1}; body.type = ShieldType::Hull; body.fraction = 1; body.radius = 3;
            body.surface = CombatEffects::sphereSurface({},3);
            effects.shields({body});
            effects.shieldHit(body.id,body.surface->front().position,40);
            effects.advance(0.05f);
            effects.settings.set(S::HullShield,S::HitShake,0);
            const auto still = effects.build({0,0,10});
            effects.settings.set(S::HullShield,S::HitShake,1);
            const auto shaken = effects.build({0,0,10});
            AssertThat(still.size(),Equals(shaken.size()));
            bool moved = false;
            for (std::size_t i = 0; i < still.size(); ++i) moved = moved || still[i].position != shaken[i].position;
            AssertThat(moved,IsTrue());
        });
        it("renders shield cells at hull-voxel size without oversized sphere cells",[]() {
            CombatEffects effects;
            AssertThat(effects.settings.value(S::HullShield,S::CellSize),Equals(1.0f));
            AssertThat(effects.settings.value(S::SphereShield,S::CellSize),Equals(1.0f));
            effects.settings.set(S::SphereShield,S::IdleLight,0.1f);
            effects.settings.set(S::SphereShield,S::SweepLight,0);
            effects.settings.set(S::SphereShield,S::CellSize,2);
            ShieldEffectBody body;
            body.id = {1,1};
            body.type = ShieldType::Sphere;
            body.fraction = 1;
            body.radius = 50;
            body.surface = std::make_shared<std::vector<ShieldEffectPoint>>(
                std::vector<ShieldEffectPoint>{{{0,0,0},{0,0,1},50}});
            effects.shields({body});

            const auto& boxes = effects.build({0,0,10});
            AssertThat(boxes.empty(),IsFalse());
            bool hullVoxelSized = false;
            for (const auto& box : boxes) {
                AssertThat(glm::all(glm::lessThanEqual(box.extent,glm::vec3(1.0f))),IsTrue());
                hullVoxelSized |= glm::any(glm::equal(box.extent,glm::vec3(1.0f)));
            }
            AssertThat(hullVoxelSized,IsTrue());
        });
        it("renders active shield surfaces with visible default idle brightness",[]() {
            CombatEffects effects;
            ShieldEffectBody body;
            body.id = {1,1};
            body.type = ShieldType::Sphere;
            body.fraction = 1;
            body.radius = 1;
            body.surface = std::make_shared<std::vector<ShieldEffectPoint>>(
                std::vector<ShieldEffectPoint>{{{0,0,0},{0,0,1},1}});
            effects.shields({body});

            const auto& boxes = effects.build({0,0,10});
            AssertThat(boxes.empty(),IsFalse());
            for (const auto& box : boxes)
                AssertThat(box.color.a > 0.002f,IsTrue());
        });
        it("maps a geometric shield hit onto the nearest large shell cell",[]() {
            CombatEffects effects;
            effects.settings.set(S::SphereShield,S::IdleLight,0);
            effects.settings.set(S::SphereShield,S::SweepLight,0);
            ShieldEffectBody body;
            body.id = {1,1}; body.type = ShieldType::Sphere; body.fraction = 1;
            body.radius = 50;
            body.surface = CombatEffects::sphereSurface({},50);
            effects.shields({body});
            effects.shieldHit(body.id,{0,0,50},20);
            AssertThat(effects.build({0,0,70}).empty(),IsFalse());
        });
        it("shows depletion and recovery but never invents an initial shield break",[]() {
            CombatEffects effects;
            effects.settings.set(S::SphereShield,S::IdleLight,0);
            effects.settings.set(S::SphereShield,S::SweepLight,0);
            ShieldEffectBody body;
            body.id = {1,1}; body.type = ShieldType::Sphere; body.radius = 3;
            body.surface = CombatEffects::sphereSurface({},3);
            effects.shields({body});
            AssertThat(effects.build({0,0,10}).empty(),IsTrue());
            body.fraction = 1;
            effects.shields({body});
            effects.advance(3.1f);
            body.fraction = 0;
            effects.shields({body});
            AssertThat(effects.build({0,0,10}).empty(),IsFalse());
            effects.advance(2.1f);
            AssertThat(effects.build({0,0,10}).empty(),IsTrue());
            body.fraction = 0.1f;
            effects.shields({body});
            effects.advance(0.5f);
            AssertThat(effects.build({0,0,10}).empty(),IsFalse());
        });
        it("merges nearby simultaneous shield hits into one bounded patch",[]() {
            CombatEffects single, volley;
            ShieldEffectBody body;
            body.id = {1,1}; body.type = ShieldType::Sphere; body.fraction = 1; body.radius = 3;
            body.surface = CombatEffects::sphereSurface({},3);
            for (auto* effects : {&single,&volley}) {
                effects->settings.set(S::SphereShield,S::IdleLight,0);
                effects->settings.set(S::SphereShield,S::SweepLight,0);
                effects->shields({body});
            }
            single.shieldHit(body.id,{0,0,3},40);
            volley.shieldHit(body.id,{0,0,3},20);
            volley.shieldHit(body.id,{0,0,3},20);
            single.advance(0.08f); volley.advance(0.08f);
            const auto& a = single.build({0,0,10});
            const auto& b = volley.build({0,0,10});
            AssertThat(a.size(),Equals(b.size()));
            AssertThat(a.empty(),IsFalse());
            for (std::size_t i = 0; i < a.size(); ++i) {
                AssertThat(a[i].position == b[i].position,IsTrue());
                AssertThat(a[i].color == b[i].color,IsTrue());
            }
        });
        it("bounds dense volleys and honors brightness and distance controls",[]() {
            CombatEffects effects;
            effects.settings.set(S::Global,S::BoxBudget,256);
            for (int i = 0; i < 1000; ++i) effects.impact(4,{0,0,0},{0,1,0});
            AssertThat(effects.build({0,0,10}).size(),Equals(std::size_t(256)));
            effects.settings.set(S::Global,S::Brightness,0);
            AssertThat(effects.build({0,0,10}).empty(),IsTrue());
            effects.settings.reset(S::Global);
            AssertThat(effects.build({0,0,4000}).empty(),IsTrue());
        });
        it("shares a tight shield budget across both ends of every large shell",[]() {
            CombatEffects effects;
            effects.settings.set(S::Global,S::BoxBudget,256);
            effects.settings.set(S::HullShield,S::IdleLight,0.1f);
            effects.settings.set(S::HullShield,S::SweepLight,0);
            auto surface = std::make_shared<std::vector<ShieldEffectPoint>>();
            for (int i = 0; i < 2048; ++i)
                surface->push_back({{i/16.0f-64,0,0},{0,1,0},1});
            ShieldEffectBody left, right;
            left.id = {1,1}; left.type = ShieldType::Hull; left.fraction = 1;
            left.radius = 64; left.surface = surface;
            left.transform.setPosition({-200,0,0});
            right = left; right.id = {2,1};
            right.transform.setPosition({200,0,0});
            effects.shields({left,right});
            const auto& boxes = effects.build({0,0,100});
            AssertThat(boxes.size(),Equals(std::size_t(256)));
            for (float center : {-200.0f,200.0f}) {
                bool start = false, end = false;
                std::size_t count = 0;
                for (const auto& box : boxes) {
                    const float x = box.position.x-center;
                    if (std::abs(x) > 65) continue;
                    ++count;
                    start |= x < -55;
                    end |= x > 55;
                }
                AssertThat(count,Equals(std::size_t(128)));
                AssertThat(start && end,IsTrue());
            }
        });
        it("does not restart recovery on unchanged presentation frames or stack interrupted recovery",[]() {
            CombatEffects regular, repeated;
            auto body = CombatEffects::previewShield(S::SphereShield);
            body.fraction = 0;
            for (auto* effects : {&regular,&repeated}) {
                effects->settings.set(S::SphereShield,S::IdleLight,0);
                effects->settings.set(S::SphereShield,S::SweepLight,0);
                effects->shields({body});
            }
            for (int tick = 1; tick <= 6; ++tick) {
                body.fraction = tick*0.05f;
                regular.shields({body});
                repeated.shields({body});
                repeated.shields({body});
                regular.advance(0.1f);
                repeated.advance(0.1f);
                const auto a = regular.build({0,0,10});
                const auto& b = repeated.build({0,0,10});
                AssertThat(b.size(),Equals(a.size()));
                for (std::size_t i = 0; i < a.size(); ++i)
                    AssertThat(b[i].color == a[i].color,IsTrue());
            }
            repeated.advance(0.1f);
            AssertThat(repeated.build({0,0,10}).empty(),IsTrue());
            CombatEffects fresh;
            fresh.settings = repeated.settings;
            body.fraction = 0.2f;
            repeated.shields({body});
            fresh.shields({body});
            body.fraction = 0.25f;
            repeated.shields({body});
            fresh.shields({body});
            body.fraction = 0.15f;
            repeated.shields({body});
            body.fraction = 0.3f;
            repeated.shields({body});
            repeated.advance(0.3f); fresh.advance(0.3f);
            const auto a = fresh.build({0,0,10});
            const auto& b = repeated.build({0,0,10});
            AssertThat(a.empty(),IsFalse());
            AssertThat(b.size(),Equals(a.size()));
            for (std::size_t i = 0; i < a.size(); ++i)
                AssertThat(b[i].color == a[i].color,IsTrue());
        });
        it("runs shield sweeps at repeatable but randomized intervals",[]() {
            const auto collectSweepStarts = [](CombatEffects& effects) {
                std::vector<float> starts;
                bool wasVisible = false;
                for (int tick = 0; tick < 1200; ++tick) {
                    effects.advance(0.01f);
                    const bool visible = !effects.build({0,0,10}).empty();
                    if (visible && !wasVisible) starts.push_back((tick+1)*0.01f);
                    wasVisible = visible;
                }
                return starts;
            };
            const auto makeEffects = []() {
                CombatEffects effects;
                effects.settings.set(S::HullShield,S::IdleLight,0);
                effects.settings.set(S::HullShield,S::SweepPeriod,1);
                effects.settings.set(S::HullShield,S::SweepTime,0.3f);
                auto surface = std::make_shared<std::vector<ShieldEffectPoint>>();
                for (int i = 0; i <= 260; ++i)
                    surface->push_back({{i/100.0f-1.3f,0,0},{0,0,1},0.01f});
                ShieldEffectBody body;
                body.id = {0,1}; body.type = ShieldType::Hull; body.fraction = 1;
                body.radius = 1.3f;
                body.surface = surface;
                effects.shields({body});
                return effects;
            };

            auto first = makeEffects();
            auto second = makeEffects();
            const auto firstStarts = collectSweepStarts(first);
            const auto secondStarts = collectSweepStarts(second);
            AssertThat(firstStarts.size() >= std::size_t(4),IsTrue());
            AssertThat(secondStarts.size(),Equals(firstStarts.size()));
            for (std::size_t i = 0; i < firstStarts.size(); ++i)
                AssertThat(secondStarts[i],Equals(firstStarts[i]));
            bool variedIntervals = false;
            for (std::size_t i = 2; i < firstStarts.size(); ++i)
                variedIntervals |= std::abs((firstStarts[i]-firstStarts[i-1]) -
                    (firstStarts[i-1]-firstStarts[i-2])) > 0.05f;
            AssertThat(variedIntervals,IsTrue());
        });
        it("keeps recoil and camera kick presentation-only, bounded and adjustable",[]() {
            CombatEffects effects;
            effects.fire(2,{0,0,0},{0,0,-1},1,voxellancer::protocol::EntityId{1,1});
            AssertThat(effects.recoil({1,1}).z > 0,IsTrue());
            AssertThat(effects.recoil({2,1}) == glm::vec3(0),IsTrue());
            effects.kick(10);
            AssertThat(effects.cameraKick(),Equals(effects.settings.value(S::Global,S::CameraKick)));
            effects.settings.set(S::Global,S::CameraKick,0);
            AssertThat(effects.cameraKick(),Equals(0.0f));
            effects.advance(0.2f);
            AssertThat(effects.recoil({1,1}) == glm::vec3(0),IsTrue());
        });
        it("creates a distinct outward shield fracture and honors break brightness",[]() {
            CombatEffects effects;
            auto body = CombatEffects::previewShield(S::SphereShield);
            effects.shields({body});
            for (unsigned i = 0; i < 64; ++i)
                effects.shieldHit({i+10,1},{0,0,0},20);
            body.fraction = 0;
            effects.shields({body});
            effects.advance(0.2f);
            const auto fragments = effects.build({0,0,10},false);
            AssertThat(fragments.empty(),IsFalse());
            bool outward = false;
            for (const auto& fragment : fragments)
                outward |= glm::length(fragment.position) > body.radius*1.01f;
            AssertThat(outward,IsTrue());
            effects.settings.set(S::SphereShield,S::BreakLight,0);
            AssertThat(effects.build({0,0,10},false).empty(),IsTrue());
        });
        it("previews every weapon and shield without touching live effects",[]() {
            CombatEffects effects;
            effects.fire(0,{0,0,0},{0,0,-1});
            const auto count = effects.build({0,0,10}).size();
            for (std::size_t group = 0; group < S::GroupCount; ++group)
                for (float time : {0.01f,0.5f,1.0f,2.1f,4.2f,6.0f}) {
                    for (const auto& box : effects.preview(group,time)) {
                        AssertThat(std::isfinite(glm::length(box.position)),IsTrue());
                        AssertThat(glm::all(glm::greaterThan(box.extent,glm::vec3(0))),IsTrue());
                        AssertThat(box.color.a > 0 && box.color.a <= 1,IsTrue());
                    }
                }
            AssertThat(effects.build({0,0,10}).size(),Equals(count));
            effects.settings.set(0,S::MuzzleSize,2);
            effects.clear();
            AssertThat(effects.build({0,0,10}).empty(),IsTrue());
            effects.fire(0,{0,0,0},{0,0,-1});
            AssertThat(effects.build({0,0,10}).front().extent.z,EqualsWithDelta(1.2f,0.001f));
        });
    });
});
