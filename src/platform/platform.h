#pragma once

namespace platform {

// Where the game runs. Generic code branches on these instead of on compiler macros, and anything that
// needs platform-only APIs lives in this directory behind a plain function.
#ifdef __EMSCRIPTEN__
constexpr bool IsWeb = true;
#else
constexpr bool IsWeb = false;
#endif

// Shows or hides the mouse pointer over the game window. Natively the pointer is re-centred when it
// is hidden, so flight controls start from the middle of the screen.
void setCursorVisible(bool visible);

}
