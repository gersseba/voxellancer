#include "shipviewerscene.h"

#include <exception>
#include <utility>

#include <glm/gtc/constants.hpp>

#include "camera/camera.h"
#include "display/rendering/skybox.h"


ShipViewerScene::ShipViewerScene():
    m_skybox(new Skybox()),
    m_preview(new ShipPreview()),
    m_zoom(1.0f),
    m_functional(false),
    m_top(false)
{
    resetView();
}

ShipViewerScene::~ShipViewerScene() = default;

bool ShipViewerScene::load(const std::string& path) {
    ShipModel model;
    try {
        model = ShipModel::load(path);
    } catch (const std::exception& exception) {
        m_error = path + ": " + exception.what();
        return false;
    }
    if (model.voxels.empty()) {
        m_error = path + ": no voxels";
        return false;
    }
    m_model = std::move(model);
    m_error.clear();
    show();
    resetView();
    return true;
}

const std::string& ShipViewerScene::error() const {
    return m_error;
}

void ShipViewerScene::setFunctional(bool functional) {
    m_functional = functional;
    show();
}

void ShipViewerScene::show() {
    m_preview->show(m_model, m_functional ? ShipPreview::Colors::Functional : ShipPreview::Colors::Paint);
}

bool ShipViewerScene::functional() const {
    return m_functional;
}

void ShipViewerScene::rotate(float yawRadians, float pitchRadians) {
    // Turn about the screen's vertical and horizontal axes (trackball style).
    auto& orientation = m_preview->view.orientation;
    orientation = glm::normalize(
        glm::angleAxis(yawRadians, glm::vec3(0, 1, 0)) *
        glm::angleAxis(pitchRadians, glm::vec3(1, 0, 0)) * orientation);
}

void ShipViewerScene::zoom(float factor) {
    m_zoom = glm::clamp(m_zoom * factor, 0.25f, 4.0f);
}

void ShipViewerScene::setTopView(bool top) {
    m_top = top;
    resetView();
}

bool ShipViewerScene::topView() const {
    return m_top;
}

void ShipViewerScene::resetView() {
    m_zoom = 1.0f;
    m_preview->view.orientation = m_top ? ShipView::turned(0, glm::half_pi<float>()) :
        ShipView::turned(glm::pi<float>() - 0.6f, 0.35f);
}

void ShipViewerScene::aim(Camera& camera, glm::ivec2 window) {
    auto& view = m_preview->view;
    view.aspect = static_cast<float>(window.x) / window.y;
    view.fovy = camera.fovy();
    view.distance = 1.15f * m_zoom;
    view.aim(camera);
    camera.setViewport(window);
}

void ShipViewerScene::update(float) {
}

void ShipViewerScene::drawImpl(const Camera& camera) const {
    m_skybox->draw(camera);
    m_preview->draw(camera);
}
