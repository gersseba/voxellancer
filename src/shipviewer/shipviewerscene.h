#pragma once

#include <memory>
#include <string>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "display/scene.h"

class Skybox;
class VoxelCluster;
class VoxelRenderer;

/**
 * Renders the skybox and one voxel model that can be turned by the user.
 * The model exists twice: with its visual colors and with its functional
 * (role) colors from data/voxels.ini.
 */
class ShipViewerScene : public Scene {
public:
    ShipViewerScene();
    ~ShipViewerScene() override;

    // Loads a .vxl or .csv cluster; returns false and sets error() on failure.
    bool load(const std::string& path);
    const std::string& error() const;

    void setFunctional(bool functional);
    bool functional() const;

    // Front looks along the model's z axis, top looks down its y axis (like the conquest map).
    void setTopView(bool top);
    bool topView() const;

    void rotate(float yawRadians, float pitchRadians);
    void zoom(float factor);
    void resetView();

    // Distance at which the whole model fits the given vertical field of view.
    float cameraDistance(float fovy) const;

    void update(float deltaSec) override;

protected:
    void drawImpl(const Camera& camera) const override;

private:
    std::shared_ptr<VoxelRenderer> m_voxelRenderer;
    std::unique_ptr<Skybox> m_skybox;
    std::unique_ptr<VoxelCluster> m_visual;
    std::unique_ptr<VoxelCluster> m_functionalCluster;
    glm::quat m_orientation;
    glm::vec3 m_center;
    float m_radius;
    float m_zoom;
    bool m_functional;
    bool m_top;
    std::string m_error;
};
