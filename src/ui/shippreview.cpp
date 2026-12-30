#include "shippreview.h"

#include <algorithm>
#include <cmath>

#include <GL/glew.h>
#include <glow/Program.h>

#include "camera/camera.h"
#include "ui/shipmodel.h"
#include "ui/uipainter.h"
#include "voxel/voxel.h"
#include "voxel/voxelcluster.h"
#include "voxel/voxelrenderer.h"

namespace {
    const glm::vec3 LightDirection = glm::normalize(glm::vec3(0.4f, 0.6f, 1.0f));
    // Ghosts are lit from the viewer, so that missing parts stay visible on the dark side as well.
    const glm::vec3 GhostLightDirection(0, 0, 1);
    constexpr float GhostFade = 0.75f;
}

glm::quat ShipView::turned(float yaw, float tilt) {
    return glm::angleAxis(tilt, glm::vec3(1, 0, 0)) * glm::angleAxis(yaw, glm::vec3(0, 1, 0));
}

void ShipView::aim(Camera& camera) const {
    // Only the shape of the area matters to the projection, not its size in pixels.
    camera.setViewport(glm::max(glm::ivec2(1),
        glm::ivec2(glm::round(glm::vec2(area.z * aspect, area.w) * 10000.0f))));
    camera.setFovy(fovy);
    const float vertical = std::tan(fovy * 0.5f);
    const float narrowest = std::atan(vertical * std::min(1.0f, camera.aspectRatio()));
    camera.setEye(glm::vec3(0, 0, radius / std::sin(narrowest) * distance));
    camera.setOrientation(glm::quat(1, 0, 0, 0));
}

glm::vec2 ShipView::project(glm::vec3 cell) const {
    Camera camera(1, 1);
    aim(camera);
    const glm::vec4 clip = camera.viewProjection() * glm::vec4(orientation * (cell - center), 1);
    return {area.x + (clip.x / clip.w * 0.5f + 0.5f) * area.z,
        area.y + (0.5f - clip.y / clip.w * 0.5f) * area.w};
}

ShipPreview::ShipPreview(): m_solid(new VoxelCluster(1.0f)), m_ghost(new VoxelCluster(1.0f)) {}
ShipPreview::~ShipPreview() = default;

void ShipPreview::show(const ShipModel& model, Colors colors) {
    std::vector<Cell> cells;
    cells.reserve(model.voxels.size());
    for (const auto& voxel : model.voxels)
        cells.push_back({voxel.cell, colors == Colors::Paint ? voxel.color : voxel.functional});
    show(std::move(cells));
}

void ShipPreview::show(std::vector<Cell> cells) {
    if (cells == m_cells) return;
    m_cells = std::move(cells);
    m_solid.reset(new VoxelCluster(1.0f));
    m_ghost.reset(new VoxelCluster(1.0f));
    m_ghost->setFade(GhostFade);
    if (m_cells.empty()) return;
    glm::ivec3 low(m_cells.front().cell), high(low);
    for (const auto& cell : m_cells) {
        (cell.ghost ? m_ghost : m_solid)->addVoxel(new Voxel(cell.cell, cell.color));
        low = glm::min(low, cell.cell);
        high = glm::max(high, cell.cell);
    }
    view.center = glm::vec3(low + high) * 0.5f;
    view.radius = std::max(glm::length(glm::vec3(high - low) + 1.0f) * 0.5f, 1.0f);
}

void ShipPreview::draw() {
    if (m_cells.empty()) return;
    UiPainter::viewport(view.area, [this]() {
        Camera camera(1, 1);
        view.aim(camera);
        draw(camera);
    });
}

void ShipPreview::draw(const Camera& camera) {
    if (m_cells.empty()) return;
    if (!m_renderer) m_renderer = VoxelRenderer::instance();
    m_renderer->prepareDraw(camera, false);
    for (auto* cluster : {m_solid.get(), m_ghost.get()}) {
        if (cluster->voxelCount() == 0) continue;
        cluster->transform().setCenter(view.center);
        cluster->transform().setOrientation(view.orientation);
        m_renderer->program()->setUniform("lightdir",
            cluster == m_ghost.get() ? GhostLightDirection : LightDirection);
        m_renderer->draw(*cluster);
    }
    m_renderer->afterDraw();
}
