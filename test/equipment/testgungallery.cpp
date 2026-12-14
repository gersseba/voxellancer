#include <bandit/bandit.h>

#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include <glm/gtc/quaternion.hpp>

#include "equipment/weaponcatalog.h"
#include "equipment/weapons/bullet.h"
#include "geometry/speed.h"
#include "physics/physics.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "resource/worldobjectbuilder.h"
#include "voxel/voxel.h"
#include "world/god.h"
#include "world/handler/mover.h"
#include "world/handler/splash.h"
#include "world/world.h"
#include "worldobject/worldobject.h"

using namespace bandit;

namespace {
    constexpr int Edge = 15;
    constexpr float Hp = 50.0f;

    struct Config {
        std::string label;
        std::string key;
        float radius;
        float cone;
        float carry;
    };

    // Fires one shot at a voxel cube and appends the damaged cells to the dump.
    void fire(std::ofstream& out, const Config& config, float damage, float degrees) {
        World::reset(false);
        auto& world = *World::instance(World::Mode::Server);
        auto* target = new WorldObject();
        target->setWorld(world);
        for (int x = 0; x < Edge; ++x) for (int y = 0; y < Edge; ++y) for (int z = 0; z < Edge; ++z)
            target->addVoxel(new Voxel(glm::ivec3(x, y, z), 0x778899, 1, Hp));
        world.god().scheduleSpawn(target);
        world.god().spawn();
        const glm::vec3 center(Edge / 2.0f - 0.5f);
        const auto rotation = glm::angleAxis(glm::radians(degrees), glm::vec3(0, 1, 0));
        target->updateTransformAndGeode(-(rotation * center), rotation);

        // Aim at the middle of the face that points at the shooter.
        const glm::vec3 face = target->voxel(glm::ivec3(Edge / 2, Edge / 2, Edge - 1))->position();
        auto* bullet = WorldObjectBuilder(config.key, world).buildBullet();
        bullet->profile.normal = bullet->profile.armor = damage;
        bullet->profile.radius = config.radius;
        bullet->profile.propagationAngle = config.cone;
        bullet->profile.propagationFraction = config.carry;
        bullet->transform().setPosition(face + glm::vec3(0, 0, 10));
        bullet->physics().setSpeed(Speed(glm::vec3(0, 0, -bullet->profile.speed), glm::vec3(0)));
        world.god().scheduleSpawn(bullet);
        world.god().spawn();
        Mover(world).moveProfiledProjectiles(0.1f);
        world.god().remove();
        for (int i = 0; i < 3; ++i) world.update(0.1f);

        out << "CASE " << config.label << " | " << degrees << " | " << damage << " | " << config.radius
            << " | " << config.cone << " | " << config.carry << " | " << Edge << " | "
            << damage / splash::normalization(config.radius, config.cone) << "\n";
        for (int x = 0; x < Edge; ++x) for (int y = 0; y < Edge; ++y) for (int z = 0; z < Edge; ++z) {
            const Voxel* voxel = target->voxel(glm::ivec3(x, y, z));
            if (!voxel) out << "D " << x << " " << y << " " << z << "\n";
            else if (voxel->hp() < Hp) out << "H " << x << " " << y << " " << z << " " << voxel->hp() << "\n";
        }
        World::reset(false);
    }
}

go_bandit([]() {
    describe("Gun impact gallery", []() {
        // Not a check: dumps shots for tools/gun-impact-gallery.py when VL_GUN_GALLERY names an output file.
        it("fires each gun config at a voxel cube", []() {
            const char* path = std::getenv("VL_GUN_GALLERY");
            if (!path) return;
            PropertyManager::instance()->load("data/config.ini");
            PropertyManager::instance()->load("data/voxels.ini", "voxels");
            PropertyDirectory("data/worldobjects").read();
            PropertyDirectory("data/equipment/engines").read();
            PropertyDirectory("data/equipment/projectiles").read();
            const std::vector<Config> configs{
                {"POINT SHOT", "pulselaser_bullet", 0, 360, 1},
                {"SMALL SPLASH", "plasmamortar_bullet", 1, 360, 1},
                {"WIDE SPLASH", "plasmamortar_bullet", 3, 360, 1},
                {"NARROW CONE", "heavyautocannon_bullet", 3, 40, 1},
                {"DEEP DRILL", "kineticrailgun_bullet", 6, 0, 1},
                {"DRILL HALF CARRY", "kineticrailgun_bullet", 6, 0, 0.5f},
                {"WIDE CRATER", "heavyautocannon_bullet", 5, 360, 1},
                {"WIDE CRATER HALF CARRY", "heavyautocannon_bullet", 5, 360, 0.5f}};
            // Default: one shared total for every config. VL_GUN_GALLERY_CORE=<hp> instead gives every config
            // the same damage per voxel at the core (the former model), for comparison.
            const char* core = std::getenv("VL_GUN_GALLERY_CORE");
            std::ofstream out(path);
            for (const auto& config : configs) for (float degrees : {0.0f, 45.0f})
                fire(out, config, core ? static_cast<float>(std::atof(core) * splash::normalization(config.radius, config.cone)) : 12000.0f, degrees);
        });
    });
});
