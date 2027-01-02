#include "mapcloudrenderer.h"

#include <cmath>

#include <GL/glew.h>
#include <glow/Program.h>
#include <glow/VertexArrayObject.h>

#include "conquestmapstorms.h"
#include "display/rendering/shaderloader.h"

namespace conquest {

namespace {
    // Voxel size in map units, and the least it may be in screen heights: zoomed out, voxels double
    // in size rather than shrink below that.
    constexpr float FinestCell = 0.01f, LeastOnScreen = 0.0038f;
    constexpr float Margin = 1.25f;    // the wisps reach a little beyond the radius, as in the shader
    constexpr int CornersPerVoxel = 12;
}

MapCloudRenderer::MapCloudRenderer() {}
MapCloudRenderer::~MapCloudRenderer() = default;

void MapCloudRenderer::initialize() {
    m_program = new glow::Program();
    m_program->attach(
        createShaderFromFile(GL_VERTEX_SHADER, "data/shader/effects/mapcloud.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER, "data/shader/effects/mapcloud.frag"));
    m_array = new glow::VertexArrayObject();
}

void MapCloudRenderer::draw(const std::vector<MapCloud>& clouds, const glm::mat4& viewProjection) {
    if (clouds.empty()) return;
    GLint program, array, sourceRgb, destinationRgb, sourceAlpha, destinationAlpha;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &array);
    glGetIntegerv(GL_BLEND_SRC_RGB, &sourceRgb);
    glGetIntegerv(GL_BLEND_DST_RGB, &destinationRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &sourceAlpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &destinationAlpha);
    GLboolean depthMask;
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMask);
    const bool depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND), cull = glIsEnabled(GL_CULL_FACE);
    if (!m_program) initialize();
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    m_program->use();
    m_program->setUniform("viewProjection", viewProjection);
    m_array->bind();
    // The camera looks straight down: half the width and height of the map plane in view.
    const glm::vec2 view(std::abs(viewProjection[3][3] / viewProjection[0][0]), std::abs(viewProjection[3][3] / viewProjection[2][1]));
    for (const auto& cloud : clouds) {
        const float perUnit = cloud.radius / cloud.extent;
        float cell = FinestCell;
        while (cell * perUnit < LeastOnScreen * view.y * 2.0f) cell *= 2.0f;
        m_program->setUniform("center", cloud.center);
        m_program->setUniform("radius", cloud.radius);
        m_program->setUniform("extent", cloud.extent);
        m_program->setUniform("strength", cloud.strength);
        m_program->setUniform("seed", cloud.seed);
        m_program->setUniform("time", cloud.time);
        glUniform3fv(m_program->getUniformLocation("colors"), 3, &cloud.colors[0].x);
        glUniform4fv(m_program->getUniformLocation("flashes"), GLsizei(MapCloud::MaxFlashes), &cloud.flashes[0].x);
        // Small voxels float in front of a dim layer of larger ones that fills the gaps.
        for (const auto& layer : {glm::vec2(3.0f, 0.42f), glm::vec2(1.0f, 0.54f)}) {
            const float size = cell * layer.x;
            // Only the cells in view.
            const glm::vec2 center(cloud.center.x, cloud.center.z), reach(cloud.radius * Margin);
            const glm::ivec2 first(glm::floor((glm::max(-view, center - reach) - center) / (size * perUnit)) - 1.0f);
            const glm::ivec2 last(glm::ceil((glm::min(view, center + reach) - center) / (size * perUnit)) + 1.0f);
            const auto count = last - first;
            if (count.x <= 2 || count.y <= 2) continue;
            m_program->setUniform("cell", size);
            m_program->setUniform("opacity", layer.y);
            m_program->setUniform("columns", count.x);
            glUniform2i(m_program->getUniformLocation("first"), first.x, first.y);
            glDrawArraysInstanced(GL_TRIANGLES, 0, CornersPerVoxel, count.x * count.y);
        }
    }
    glDepthMask(depthMask);
    if (depth) glEnable(GL_DEPTH_TEST);
    if (!blend) glDisable(GL_BLEND);
    if (cull) glEnable(GL_CULL_FACE);
    glBlendFuncSeparate(sourceRgb, destinationRgb, sourceAlpha, destinationAlpha);
    glUseProgram(program);
    glBindVertexArray(array);
}

void MapCloudRenderer::beforeContextDestroy() {
    m_array = nullptr; m_program = nullptr;
}

}
