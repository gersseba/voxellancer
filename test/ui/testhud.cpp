#include <bandit/bandit.h>

#include "camera/camerahead.h"
#include "display/view.h"
#include "player.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "ui/hud/hud.h"
#include "ui/timednotice.h"
#include "world/world.h"

using namespace bandit;

namespace {
    class HudTestView : public View {
    public:
        HudTestView(): View(Viewport(0, 0, 1280, 800)) {}
        float fovy() const override { return glm::radians(60.0f); }
        float zNear() const override { return 1.0f; }
        float aspectRatio() const override { return 1.6f; }
        void draw(const Scene&, const CameraHead&) override {}
    };
}

go_bandit([]() {
    describe("Screen-space HUD", []() {
        before_each([]() {
            World::reset(false);
            PropertyManager::instance()->reset();
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            PropertyDirectory("data/worldobjects").read();
            PropertyDirectory("data/equipment").read();
        });

        after_each([]() { World::reset(false); });

        it("keeps mouse aim and centered aim independent of any drawable widget", []() {
            Player player(*World::instance());
            HudTestView view;
            auto& hud = player.hud();
            hud.setView(&view);
            const glm::vec3 origin = player.cameraHead().position();
            hud.setCrossHairOffset({0.5f, -0.5f});
            const auto aim = hud.crosshairPosition() - origin;
            AssertThat(aim.x > 0 && aim.y < 0 && aim.z < 0, IsTrue());
            AssertThat(glm::length(aim), EqualsWithDelta(5.0f, 1e-5f));
            hud.centerCrosshair();
            const auto forward = player.cameraHead().orientation() * glm::vec3(0, 0, -5);
            AssertThat(glm::distance(hud.crosshairPosition() - origin, forward) < 1e-5f, IsTrue());
        });

        it("reports the crosshair in screen coordinates", []() {
            World world;
            Player player(world);
            HudTestView view;
            auto& hud = player.hud();
            hud.setView(&view);
            AssertThat(glm::distance(hud.crosshairScreen(), glm::vec2(0.5f)) < 1e-4f, IsTrue());
            hud.setCrossHairOffset({0.5f, -0.5f});
            AssertThat(glm::distance(hud.crosshairScreen(), glm::vec2(0.75f)) < 1e-4f, IsTrue());
        });
    });

    describe("Timed HUD notices", []() {
        it("expires and replaces mission messages without a widget animation", []() {
            TimedNotice notice;
            notice.show("FIRST", 8);
            notice.update(7);
            AssertThat(notice.visible(), IsTrue());
            notice.show("SECOND", 2);
            notice.update(1);
            AssertThat(notice.text(), Equals(std::string("SECOND")));
            AssertThat(notice.visible(), IsTrue());
            notice.update(1);
            AssertThat(notice.visible(), IsFalse());
            notice.show("NOW", 0);
            AssertThat(notice.visible(), IsFalse());
            notice.show("", 8);
            AssertThat(notice.visible(), IsFalse());
        });
    });
});
