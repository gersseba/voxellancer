#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <glow/ref_ptr.h>

#include "etc/contextdependant.h"

namespace glow { class Program; class Buffer; class VertexArrayObject; }
class ScreenQuad;

namespace conquest {

class ConquestSession;
class ConquestStation;

// Full-screen map of the conquest campaign: pick a system to travel to, brief and report combat.
class ConquestMap : public ContextDependant {
public:
    explicit ConquestMap(std::function<void()> engage);
    ~ConquestMap();

    void draw(ConquestSession& session);
    bool key(int key, ConquestSession& session);
    bool mouse(int button, int action, glm::vec2 pointer, ConquestSession& session);
    // The mouse wheel zooms the map.
    void scroll(double offset, ConquestSession& session);
    // The docked screen, made on first use.
    ConquestStation& station();

protected:
    void beforeContextDestroy() override;
    void afterContextRebuild() override {}

private:
    std::function<void()> m_engage;
    std::unique_ptr<ScreenQuad> m_quad;
    std::unique_ptr<ConquestStation> m_station;
    bool m_showStanding = false, m_panning = false;
    std::optional<std::uint32_t> m_selectedEngagement;
    glm::vec2 m_lastPointer{0};
    glow::ref_ptr<glow::Program> m_panel, m_wire;
    glow::ref_ptr<glow::Buffer> m_buffer;
    glow::ref_ptr<glow::VertexArrayObject> m_array;
    std::vector<glm::vec2> m_lines;

    void initialize();
    void rectangle(glm::vec4 bounds, glm::vec3 color, float opacity = 1.0f);
    void text(const std::string& value, glm::vec2 position, float height, glm::vec3 color, float width);
    void drawLines(glm::vec4 color);
    void drawStanding(const ConquestSession& session);
    void drawEscort(const ConquestSession& session);
};

}
