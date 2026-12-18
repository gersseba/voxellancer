#include "combateffectrenderer.h"

#include <GL/glew.h>
#include <cstddef>
#include <glow/Buffer.h>
#include <glow/Program.h>
#include <glow/VertexArrayObject.h>
#include <glow/VertexAttributeBinding.h>

#include "display/rendering/shaderloader.h"

namespace {
    // Triangle-strip corners of a unit cube centred on the origin, 14 vertices per box.
    const glm::vec3 strip[14] = {
        {0.5f,0.5f,0.5f}, {-0.5f,0.5f,0.5f}, {0.5f,-0.5f,0.5f}, {-0.5f,-0.5f,0.5f},
        {-0.5f,-0.5f,-0.5f}, {-0.5f,0.5f,0.5f}, {-0.5f,0.5f,-0.5f}, {0.5f,0.5f,0.5f},
        {0.5f,0.5f,-0.5f}, {0.5f,-0.5f,0.5f}, {0.5f,-0.5f,-0.5f}, {-0.5f,-0.5f,-0.5f},
        {0.5f,0.5f,-0.5f}, {-0.5f,0.5f,-0.5f}
    };
}

CombatEffectRenderer::CombatEffectRenderer() {}
CombatEffectRenderer::~CombatEffectRenderer() = default;

void CombatEffectRenderer::initialize() {
    m_program = new glow::Program();
    m_program->attach(
        createShaderFromFile(GL_VERTEX_SHADER,"data/shader/effects/combat.vert"),
        createShaderFromFile(GL_FRAGMENT_SHADER,"data/shader/effects/combat.frag"));
    m_array = new glow::VertexArrayObject();
    m_buffer = new glow::Buffer(GL_ARRAY_BUFFER);
    const auto attribute = [&](const char* name, int count, std::size_t offset) {
        const auto location = m_program->getAttributeLocation(name);
        auto* binding = m_array->binding(0);
        binding->setAttribute(location);
        binding->setBuffer(m_buffer,0,sizeof(Vertex));
        binding->setFormat(count,GL_FLOAT,GL_FALSE,static_cast<GLint>(offset));
        m_array->enable(location);
    };
    attribute("position",3,offsetof(Vertex,position));
    attribute("color",4,offsetof(Vertex,color));
}

void CombatEffectRenderer::appendBox(const CombatEffectBox& box) {
    m_firsts.push_back(static_cast<GLint>(m_vertices.size()));
    m_counts.push_back(14);
    for (const auto& corner : strip)
        m_vertices.push_back({box.position+box.orientation*(corner*box.extent),box.color});
}

void CombatEffectRenderer::draw(const std::vector<CombatEffectBox>& boxes,
    const glm::mat4& viewProjection) {
    if (boxes.empty()) return;
    GLint program, array, buffer, sourceRgb, destinationRgb, sourceAlpha, destinationAlpha;
    glGetIntegerv(GL_CURRENT_PROGRAM,&program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&array);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING,&buffer);
    glGetIntegerv(GL_BLEND_SRC_RGB,&sourceRgb);
    glGetIntegerv(GL_BLEND_DST_RGB,&destinationRgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA,&sourceAlpha);
    glGetIntegerv(GL_BLEND_DST_ALPHA,&destinationAlpha);
    GLboolean depthMask;
    glGetBooleanv(GL_DEPTH_WRITEMASK,&depthMask);
    const bool depth = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND),
        cull = glIsEnabled(GL_CULL_FACE);
    if (!m_program) initialize();
    m_vertices.clear();
    m_firsts.clear();
    m_counts.clear();
    for (const auto& box : boxes) appendBox(box);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA,GL_ONE);
    m_program->use();
    m_program->setUniform("viewProjection",viewProjection);
    m_buffer->setData(m_vertices.size()*sizeof(Vertex),m_vertices.data(),GL_STREAM_DRAW);
    m_array->bind();
#ifdef __EMSCRIPTEN__
    // WebGL 2 has no glMultiDrawArrays.
    for (size_t i=0;i<m_counts.size();++i) glDrawArrays(GL_TRIANGLE_STRIP,m_firsts[i],m_counts[i]);
#else
    glMultiDrawArrays(GL_TRIANGLE_STRIP,m_firsts.data(),m_counts.data(),
        static_cast<GLsizei>(m_counts.size()));
#endif
    glDepthMask(depthMask);
    if (!depth) glDisable(GL_DEPTH_TEST);
    if (!blend) glDisable(GL_BLEND);
    if (cull) glEnable(GL_CULL_FACE);
    glBlendFuncSeparate(sourceRgb,destinationRgb,sourceAlpha,destinationAlpha);
    glUseProgram(program);
    glBindVertexArray(array);
    glBindBuffer(GL_ARRAY_BUFFER,buffer);
}
void CombatEffectRenderer::beforeContextDestroy() {
    m_array = nullptr; m_buffer = nullptr; m_program = nullptr;
}
