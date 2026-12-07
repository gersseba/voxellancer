#include "shipviewerscene.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <vector>

#include <glm/gtc/constants.hpp>

#include <glow/Program.h>

#include "camera/camera.h"
#include "display/rendering/skybox.h"
#include "property/property.h"
#include "resource/clusterloader.h"
#include "resource/colorcoder.h"
#include "voxel/voxel.h"
#include "voxel/voxelcluster.h"
#include "voxel/voxelrenderer.h"


namespace {
    // Role names in data/voxels.ini, matched against the typed voxel type id.
    const char* const Roles[] = {
        "default", "armor", "shieldGenerator", "cockpit", "hardpoint",
        "engineSlot", "fuel", "energyGenerator", "crucial"
    };

    uint32_t functionalColor(const TypedVoxel& voxel) {
        for (const char* role : Roles) {
            const std::string key = std::string("voxels.") + role;
            if (Property<uint32_t>(key + ".type") == voxel.type()) {
                return Property<uint32_t>(key + ".color");
            }
        }
        return voxel.visuals().color();
    }

    // Legacy files encode the role in the color's prefix (see ColorCoder).
    uint32_t legacyFunctionalColor(uint32_t color) {
        const uint32_t prefix = (color & 0xFFFF00) >> 8;
        for (const char* role : Roles) {
            const std::string key = std::string("voxels.") + role;
            if (std::string(role) != "default" && Property<uint32_t>(key + ".prefix") == prefix) {
                return Property<uint32_t>(key + ".color");
            }
        }
        return color;
    }
}

ShipViewerScene::ShipViewerScene():
    m_voxelRenderer(VoxelRenderer::instance()),
    m_skybox(new Skybox()),
    m_center(0.0f),
    m_radius(1.0f),
    m_zoom(1.0f),
    m_functional(false)
{
    resetView();
}

ShipViewerScene::~ShipViewerScene() = default;

bool ShipViewerScene::load(const std::string& path) {
    std::vector<Voxel*> source;
    try {
        ClusterLoader().load(path, &source);
    } catch (const std::exception& exception) {
        m_error = path + ": " + exception.what();
        for (Voxel* voxel : source) delete voxel;
        return false;
    }
    if (source.empty()) {
        m_error = path + ": no voxels";
        return false;
    }

    std::unique_ptr<VoxelCluster> visual(new VoxelCluster(1.0f));
    std::unique_ptr<VoxelCluster> functional(new VoxelCluster(1.0f));
    glm::ivec3 low(source.front()->cell());
    glm::ivec3 high(low);
    for (Voxel* voxel : source) {
        const auto* typed = dynamic_cast<TypedVoxel*>(voxel);
        uint32_t visualColor = voxel->visuals().color();
        uint32_t roleColor = visualColor;
        if (typed) {
            roleColor = functionalColor(*typed);
        } else {
            roleColor = legacyFunctionalColor(visualColor);
            visualColor = roleColor;
        }
        visual->addVoxel(new Voxel(voxel->cell(), visualColor));
        functional->addVoxel(new Voxel(voxel->cell(), roleColor));
        low = glm::min(low, voxel->cell());
        high = glm::max(high, voxel->cell());
    }
    for (Voxel* voxel : source) delete voxel;

    m_center = glm::vec3(low + high) * 0.5f;
    m_radius = std::max(glm::length(glm::vec3(high - low) + 1.0f) * 0.5f, 1.0f);
    visual->transform().setCenter(m_center);
    functional->transform().setCenter(m_center);
    m_visual = std::move(visual);
    m_functionalCluster = std::move(functional);
    m_error.clear();
    resetView();
    return true;
}

const std::string& ShipViewerScene::error() const {
    return m_error;
}

void ShipViewerScene::setFunctional(bool functional) {
    m_functional = functional;
}

bool ShipViewerScene::functional() const {
    return m_functional;
}

void ShipViewerScene::rotate(float yawRadians, float pitchRadians) {
    // Turn about the screen's vertical and horizontal axes (trackball style).
    m_orientation = glm::normalize(
        glm::angleAxis(yawRadians, glm::vec3(0, 1, 0)) *
        glm::angleAxis(pitchRadians, glm::vec3(1, 0, 0)) * m_orientation);
}

void ShipViewerScene::zoom(float factor) {
    m_zoom = glm::clamp(m_zoom * factor, 0.25f, 4.0f);
}

void ShipViewerScene::resetView() {
    m_zoom = 1.0f;
    m_orientation = glm::angleAxis(0.35f, glm::vec3(1, 0, 0)) *
        glm::angleAxis(glm::pi<float>() - 0.6f, glm::vec3(0, 1, 0));
}

float ShipViewerScene::cameraDistance(float fovy) const {
    return m_radius / std::sin(fovy * 0.5f) * 1.15f * m_zoom;
}

void ShipViewerScene::update(float) {
}

void ShipViewerScene::drawImpl(const Camera& camera) const {
    m_skybox->draw(camera);
    VoxelCluster* cluster = m_functional ? m_functionalCluster.get() : m_visual.get();
    if (!cluster) return;

    cluster->transform().setOrientation(m_orientation);
    cluster->transform().setPosition(glm::vec3(0.0f));
    m_voxelRenderer->program()->setUniform("lightdir", glm::normalize(glm::vec3(0.4f, 0.6f, 1.0f)));
    m_voxelRenderer->prepareDraw(camera, false);
    m_voxelRenderer->draw(*cluster);
    m_voxelRenderer->afterDraw();
}
