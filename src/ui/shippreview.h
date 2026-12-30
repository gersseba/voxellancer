#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

class Camera;
class VoxelCluster;
class VoxelRenderer;
struct ShipModel;

// How a model is looked at inside a rectangle of the screen. Pure maths, usable without a GL context.
struct ShipView {
    glm::vec4 area{0, 0, 1, 1}; // Normalized screen bounds, with the origin at top left.
    float aspect = 1.6f;        // Width by height of the whole screen.
    glm::vec3 center{0};        // The model turns about this point ...
    float radius = 1;           // ... and fits the area up to this distance from it.
    glm::quat orientation = turned(0.7f, 0.55f);
    float distance = 1;         // 1 lets the model fill the area, 2 halves it.
    float fovy = glm::radians(30.0f);

    // Turned about its vertical axis by yaw, then tipped towards the viewer by tilt.
    static glm::quat turned(float yaw, float tilt);

    void aim(Camera& camera) const;
    // Normalized screen position of a point given in model cells.
    glm::vec2 project(glm::vec3 cell) const;
};

// Draws one voxel model with the renderer of the game world. All screens showing a ship outside
// of the world use this: hangar, combat HUD, developer console and ship viewer.
class ShipPreview {
public:
    struct Cell {
        glm::ivec3 cell;
        uint32_t color; // 0xRRGGBB
        bool ghost = false; // Drawn see-through, for voxels that were shot off.

        bool operator==(const Cell& other) const {
            return cell == other.cell && color == other.color && ghost == other.ghost;
        }
    };
    enum class Colors { Paint, Functional };

    ShipPreview();
    ~ShipPreview();

    ShipView view;

    // Both also centre the view on the model. Unchanged content is not uploaded again.
    void show(const ShipModel& model, Colors colors = Colors::Paint);
    void show(std::vector<Cell> cells);

    // Draws into view.area of the current viewport, on top of what is there.
    void draw();
    // Draws into the current viewport as seen by a camera set up with view.aim().
    void draw(const Camera& camera);

private:
    std::vector<Cell> m_cells;
    std::unique_ptr<VoxelCluster> m_solid, m_ghost;
    std::shared_ptr<VoxelRenderer> m_renderer;
};
