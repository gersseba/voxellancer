#pragma once

#include <functional>
#include <memory>

#include "utils/aabbrenderer.h"

class World;


class WorldTreeRenderer {
public:
    explicit WorldTreeRenderer(std::function<World&()> world);
    ~WorldTreeRenderer();

    void draw(const Camera& camera);


protected:
    std::function<World&()> m_world;
    std::unique_ptr<AABBRenderer> m_renderer;

    void poll(WorldTreeNode* node);
};

