#pragma once

#include <memory>
#include <vector>
#include <GL/glew.h>
#include <glow/ref_ptr.h>
#include "etc/contextdependant.h"
#include "combateffects.h"

namespace glow { class Buffer; class Program; class VertexArrayObject; }

class CombatEffectRenderer final : public ContextDependant {
public:
    CombatEffectRenderer();
    ~CombatEffectRenderer();
    void draw(const std::vector<CombatEffectBox>& boxes, const glm::mat4& viewProjection);

private:
    struct Vertex {
        glm::vec3 position;
        glm::vec4 color;
    };
    glow::ref_ptr<glow::Program> m_program;
    glow::ref_ptr<glow::Buffer> m_buffer;
    glow::ref_ptr<glow::VertexArrayObject> m_array;
    std::vector<Vertex> m_vertices;
    std::vector<GLint> m_firsts;
    std::vector<GLsizei> m_counts;
    void initialize();
    void appendBox(const CombatEffectBox& box);
    void beforeContextDestroy() override;
    void afterContextRebuild() override {}
};
