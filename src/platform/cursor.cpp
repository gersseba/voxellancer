#include "platform.h"

#include <GL/glew.h>
#include <GLFW/glfw3.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace platform {

void setCursorVisible(bool visible) {
#ifdef __EMSCRIPTEN__
    EM_ASM({ Module.canvas.style.cursor = $0 ? "default" : "none"; }, visible);
#else
    GLFWwindow* window = glfwGetCurrentContext();
    if (window == nullptr) return;
    const int desiredMode = visible ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_HIDDEN;
    if (glfwGetInputMode(window, GLFW_CURSOR) == desiredMode) return;
    if (!visible && glfwGetWindowAttrib(window, GLFW_FOCUSED)) {
        int width = 0;
        int height = 0;
        glfwGetWindowSize(window, &width, &height);
        glfwSetCursorPos(window, width / 2.0, height / 2.0);
    }
    glfwSetInputMode(window, GLFW_CURSOR, desiredMode);
#endif
}

}
