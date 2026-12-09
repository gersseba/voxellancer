// Lightweight ship model viewer: skybox, a ship list, drag to turn, and a
// toggle between the visual and the functional (role colored) layout.

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#include <glm/glm.hpp>

#include <glow/FrameBufferObject.h>
#include <glow/Program.h>

#include "camera/camera.h"
#include "display/eyeside.h"
#include "display/rendering/screenquad.h"
#include "display/rendering/shaderloader.h"
#include "etc/contextprovider.h"
#include "geometry/viewport.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "resource/worldobjectbuilder.h"
#include "ui/uifont.h"

#include "shipviewerscene.h"

namespace fs = std::filesystem;

namespace {
    struct ShipEntry {
        std::string name;
        std::string path;
        std::string faction;
        std::string label; // "Fighter: Bolt"
    };

    std::string capitalized(std::string text) {
        if (!text.empty()) text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
        return text;
    }

    constexpr float ListWidth = 0.2f;
    constexpr float RowHeight = 0.034f;
    constexpr float ListTop = 0.095f;
    constexpr glm::vec4 FilterBounds(0.006f, 0.046f, ListWidth - 0.012f, 0.038f);
    constexpr glm::vec4 ToggleBounds(0.78f, 0.02f, 0.2f, 0.05f);
    constexpr glm::vec4 ViewBounds(0.56f, 0.02f, 0.2f, 0.05f);

    const glm::vec3 PanelColor(0.035f, 0.06f, 0.09f);
    const glm::vec3 RowColor(0.07f, 0.11f, 0.16f);
    const glm::vec3 SelectedColor(0.17f, 0.42f, 0.5f);

    std::vector<ShipEntry> findShips() {
        std::vector<ShipEntry> ships;
        const fs::path root("data/worldobjects/ships");
        if (!fs::exists(root)) return ships;
        for (const auto& folder : fs::directory_iterator(root)) {
            if (!folder.is_directory()) continue;
            const std::string name = folder.path().filename().string();
            for (const char* extension : {".vxl", ".csv"}) {
                const fs::path model = folder.path() / (name + extension);
                if (fs::exists(model)) {
                    const std::string archetype = WorldObjectBuilder::archetype(name);
                    ships.push_back({name, model.generic_string(), WorldObjectBuilder::faction(name),
                        (archetype.empty() ? "" : archetype + ": ") + capitalized(name)});
                    break;
                }
            }
        }
        std::sort(ships.begin(), ships.end(),
            [](const ShipEntry& a, const ShipEntry& b) { return a.name < b.name; });
        const fs::path bases("data/voxelcluster/bases");
        if (fs::exists(bases)) {
            std::vector<ShipEntry> found;
            for (const auto& file : fs::directory_iterator(bases)) {
                if (file.path().extension() != ".csv") continue;
                const std::string name = file.path().stem().string();
                found.push_back({name, file.path().generic_string(), "bases", "Base: " + capitalized(name)});
            }
            std::sort(found.begin(), found.end(),
                [](const ShipEntry& a, const ShipEntry& b) { return a.name < b.name; });
            ships.insert(ships.end(), found.begin(), found.end());
        }
        return ships;
    }

    class ShipViewer {
    public:
        ShipViewer(GLFWwindow* window):
            m_window(window),
            m_allShips(findShips()),
            m_quad(new ScreenQuad()),
            m_camera(1280, 800) {
            m_program = new glow::Program();
            m_program->attach(
                createShaderFromFile(GL_VERTEX_SHADER, "data/shader/hud/hudoverlay.vert"),
                createShaderFromFile(GL_FRAGMENT_SHADER, "data/shader/hud/hudoverlay.frag"));
            for (const ShipEntry& ship : m_allShips) {
                if (std::find(m_factions.begin(), m_factions.end(), ship.faction) == m_factions.end()) {
                    m_factions.push_back(ship.faction);
                }
            }
            std::sort(m_factions.begin(), m_factions.end());
            applyFilter();
        }

        // -1 is "all factions".
        void cycleFilter(int step) {
            const int count = static_cast<int>(m_factions.size()) + 1;
            m_filter = (m_filter + 1 + step + count) % count - 1;
            applyFilter();
        }

        void applyFilter() {
            m_ships.clear();
            for (const ShipEntry& ship : m_allShips) {
                if (m_filter < 0 || ship.faction == m_factions[m_filter]) m_ships.push_back(ship);
            }
            m_scroll = 0;
            if (!m_ships.empty()) select(0);
        }

        void select(int index) {
            const int count = static_cast<int>(m_ships.size());
            if (count == 0) return;
            m_selected = (index % count + count) % count;
            const int visibleRows = static_cast<int>((1.0f - ListTop) / RowHeight);
            if (m_selected < m_scroll) m_scroll = m_selected;
            if (m_selected >= m_scroll + visibleRows) m_scroll = m_selected - visibleRows + 1;
            if (!m_scene.load(m_ships[m_selected].path)) {
                std::cerr << m_scene.error() << '\n';
            }
        }

        void key(int key) {
            if (key == GLFW_KEY_UP) select(m_selected - 1);
            else if (key == GLFW_KEY_DOWN) select(m_selected + 1);
            else if (key == GLFW_KEY_RIGHT) cycleFilter(1);
            else if (key == GLFW_KEY_LEFT) cycleFilter(-1);
            else if (key == GLFW_KEY_TAB || key == GLFW_KEY_F) toggle();
            else if (key == GLFW_KEY_V) m_scene.setTopView(!m_scene.topView());
            else if (key == GLFW_KEY_R) m_scene.resetView();
            else if (key == GLFW_KEY_ESCAPE) glfwSetWindowShouldClose(m_window, GLFW_TRUE);
        }

        void toggle() {
            m_scene.setFunctional(!m_scene.functional());
        }

        void mouseButton(int button, int action) {
            if (button != GLFW_MOUSE_BUTTON_LEFT) return;
            if (action == GLFW_RELEASE) {
                m_dragging = false;
                return;
            }
            const glm::vec2 cursor = cursorPosition();
            if (hit(ToggleBounds, cursor)) {
                toggle();
            } else if (hit(ViewBounds, cursor)) {
                m_scene.setTopView(!m_scene.topView());
            } else if (hit(FilterBounds, cursor)) {
                cycleFilter(1);
            } else if (cursor.x < ListWidth) {
                const int row = static_cast<int>((cursor.y - ListTop) / RowHeight);
                const int index = m_scroll + row;
                if (cursor.y >= ListTop && index < static_cast<int>(m_ships.size())) select(index);
            } else {
                m_dragging = true;
                m_lastCursor = cursor;
            }
        }

        void scroll(double offset) {
            if (cursorPosition().x < ListWidth) {
                const int maxScroll = std::max(0, static_cast<int>(m_ships.size()) -
                    static_cast<int>((1.0f - ListTop) / RowHeight));
                m_scroll = std::max(0, std::min(maxScroll, m_scroll - static_cast<int>(offset * 3)));
            } else {
                m_scene.zoom(offset > 0 ? 0.9f : 1.1f);
            }
        }

        void frame() {
            int width, height;
            glfwGetFramebufferSize(m_window, &width, &height);
            if (width <= 0 || height <= 0) return;

            if (m_dragging) {
                const glm::vec2 cursor = cursorPosition();
                const glm::vec2 delta = cursor - m_lastCursor;
                m_lastCursor = cursor;
                m_scene.rotate(delta.x * 4.0f, delta.y * 3.0f);
            }

            const Viewport viewport(0, 0, width, height);
            m_camera.setViewport(glm::ivec2(width, height));
            m_camera.setEye(glm::vec3(0.0f, 0.0f, m_scene.cameraDistance(m_camera.fovy())));
            m_camera.setOrientation(glm::quat());

            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, width, height);
            glFrontFace(GL_CCW);
            glEnable(GL_CULL_FACE);
            glCullFace(GL_BACK);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            m_scene.draw(m_camera, glow::FrameBufferObject::defaultFBO(), viewport, EyeSide::None);

            drawOverlay(width, height);
        }

    private:
        static bool hit(const glm::vec4& bounds, const glm::vec2& point) {
            return point.x >= bounds.x && point.x <= bounds.x + bounds.z &&
                point.y >= bounds.y && point.y <= bounds.y + bounds.w;
        }

        glm::vec2 cursorPosition() const {
            double x, y;
            int width, height;
            glfwGetCursorPos(m_window, &x, &y);
            glfwGetWindowSize(m_window, &width, &height);
            return glm::vec2(x / std::max(1, width), y / std::max(1, height));
        }

        void rectangle(const glm::vec4& bounds, const glm::vec3& color) {
            m_program->setUniform("panelBounds", glm::vec4(
                bounds.x * 2.0f - 1.0f, 1.0f - (bounds.y + bounds.w) * 2.0f,
                bounds.z * 2.0f, bounds.w * 2.0f));
            m_program->setUniform("panelColor", color);
            m_program->setUniform("panelOpacity", 1.0f);
            m_quad->draw();
        }

        void drawOverlay(int width, int height) {
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_BLEND);
            glDisable(GL_CULL_FACE);

            const int visibleRows = static_cast<int>((1.0f - ListTop) / RowHeight);
            const int last = std::min(static_cast<int>(m_ships.size()), m_scroll + visibleRows);
            m_program->use();
            rectangle(glm::vec4(0, 0, ListWidth, 1), PanelColor);
            for (int index = m_scroll; index < last; ++index) {
                const glm::vec4 row(0.006f, ListTop + (index - m_scroll) * RowHeight,
                    ListWidth - 0.012f, RowHeight - 0.004f);
                rectangle(row, index == m_selected ? SelectedColor : RowColor);
            }
            rectangle(FilterBounds, RowColor);
            rectangle(ToggleBounds, m_scene.functional() ? glm::vec3(0.5f, 0.35f, 0.1f) : SelectedColor);
            rectangle(ViewBounds, m_scene.topView() ? glm::vec3(0.3f, 0.25f, 0.5f) : SelectedColor);
            m_program->release();

            UiFont* font = UiFont::instance();
            const glm::vec4 white(0.92f, 0.97f, 1.0f, 1.0f);
            font->drawScreen("MODELS (" + std::to_string(m_ships.size()) + ")",
                glm::vec2(0.012f, 0.04f), 0.024f, white, FontAlign::LEFT, ListWidth);
            font->drawScreen("< " + (m_filter < 0 ? std::string("ALL FACTIONS") : capitalized(m_factions[m_filter])) + " >",
                glm::vec2(FilterBounds.x + FilterBounds.z * 0.5f, FilterBounds.y + FilterBounds.w * 0.5f),
                0.02f, white, FontAlign::CENTER, FilterBounds.z);
            for (int index = m_scroll; index < last; ++index) {
                font->drawScreen(m_ships[index].label,
                    glm::vec2(0.014f, ListTop + (index - m_scroll + 0.5f) * RowHeight), 0.02f,
                    white, FontAlign::LEFT, ListWidth - 0.02f);
            }
            font->drawScreen(m_scene.functional() ? "FUNCTIONAL LAYOUT" : "VISUAL LAYOUT",
                glm::vec2(ToggleBounds.x + ToggleBounds.z * 0.5f, ToggleBounds.y + ToggleBounds.w * 0.5f),
                0.022f, white, FontAlign::CENTER, ToggleBounds.z);
            font->drawScreen(m_scene.topView() ? "TOP VIEW" : "FRONT VIEW",
                glm::vec2(ViewBounds.x + ViewBounds.z * 0.5f, ViewBounds.y + ViewBounds.w * 0.5f),
                0.022f, white, FontAlign::CENTER, ViewBounds.z);
            font->drawScreen("Drag: turn   Wheel: zoom   Tab: toggle   V: view   Up/Down: ship   Left/Right: faction   R: reset",
                glm::vec2(0.6f, 0.97f), 0.018f, glm::vec4(0.7f, 0.8f, 0.9f, 1.0f),
                FontAlign::CENTER, 0.75f);
            if (!m_ships.empty()) {
                font->drawScreen(m_ships[m_selected].label + (m_scene.error().empty() ? "" : "  (load failed)"),
                    glm::vec2(0.38f, 0.045f), 0.028f, white, FontAlign::CENTER, 0.5f);
            }
            (void) width;
            (void) height;
        }

        GLFWwindow* m_window;
        std::vector<ShipEntry> m_allShips;
        std::vector<ShipEntry> m_ships;
        std::vector<std::string> m_factions;
        int m_filter = -1;
        std::unique_ptr<ScreenQuad> m_quad;
        glow::Program* m_program;
        Camera m_camera;
        ShipViewerScene m_scene;
        int m_selected = 0;
        int m_scroll = 0;
        bool m_dragging = false;
        glm::vec2 m_lastCursor;
    };

    ShipViewer* viewer = nullptr;
}

int main() {
    PropertyManager::instance()->load("data/config.ini");
    PropertyManager::instance()->load("data/controls.ini.default");
    PropertyManager::instance()->load("data/voxels.ini", "voxels");
    PropertyDirectory("data/worldobjects").read();

    if (!glfwInit()) {
        std::cerr << "Could not init GLFW.\n";
        return 1;
    }
#if defined(__APPLE__)
    ContextProvider::instance()->setRequiredGLVersion(4, 1);
#else
    ContextProvider::instance()->setRequiredGLVersion(3, 1);
#endif
    ContextProvider::instance()->initWindowed();

    GLFWwindow* window = glfwGetCurrentContext();
    glfwSetWindowTitle(window, "Voxellancer Ship Viewer");
    glewExperimental = GL_TRUE;
    if (glewInit() != GLEW_OK) {
        std::cerr << "glewInit() failed\n";
        return 1;
    }
    glfwSwapInterval(1);

    glfwSetKeyCallback(window, [](GLFWwindow*, int key, int, int action, int) {
        if (viewer && action != GLFW_RELEASE) viewer->key(key);
    });
    glfwSetMouseButtonCallback(window, [](GLFWwindow*, int button, int action, int) {
        if (viewer) viewer->mouseButton(button, action);
    });
    glfwSetScrollCallback(window, [](GLFWwindow*, double, double offset) {
        if (viewer) viewer->scroll(offset);
    });

    viewer = new ShipViewer(window);
    while (!glfwWindowShouldClose(window)) {
        viewer->frame();
        glfwSwapBuffers(window);
        glfwPollEvents();
    }
    delete viewer;
    viewer = nullptr;

    ContextProvider::instance()->shutdown();
    glfwTerminate();
    return 0;
}
