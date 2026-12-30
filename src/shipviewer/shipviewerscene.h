#pragma once

#include <memory>
#include <string>

#include <glm/glm.hpp>

#include "display/scene.h"
#include "ui/shipmodel.h"
#include "ui/shippreview.h"

class Skybox;

/**
 * Renders the skybox and one voxel model that can be turned by the user.
 * It is shown with its visual colors or with the functional (role) colors
 * from data/voxels.ini.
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

    // Points the camera at the model so that it fits a window of this size.
    void aim(Camera& camera, glm::ivec2 window);

    void update(float deltaSec) override;

protected:
    void drawImpl(const Camera& camera) const override;

private:
    void show();

    std::unique_ptr<Skybox> m_skybox;
    std::unique_ptr<ShipPreview> m_preview;
    ShipModel m_model;
    float m_zoom;
    bool m_functional;
    bool m_top;
    std::string m_error;
};
