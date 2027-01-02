#pragma once

#include <vector>

#include <glm/glm.hpp>
#include <glow/ref_ptr.h>

#include "etc/contextdependant.h"

namespace glow { class Program; class VertexArrayObject; }

namespace conquest {

struct MapCloud;

// Draws the clouds of the campaign map as fields of small voxels, over the sky and behind everything else.
class MapCloudRenderer final : public ContextDependant {
public:
    MapCloudRenderer();
    ~MapCloudRenderer();
    void draw(const std::vector<MapCloud>& clouds, const glm::mat4& viewProjection);

private:
    glow::ref_ptr<glow::Program> m_program;
    glow::ref_ptr<glow::VertexArrayObject> m_array;
    void initialize();
    void beforeContextDestroy() override;
    void afterContextRebuild() override {}
};

}
