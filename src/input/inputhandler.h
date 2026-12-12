#pragma once


class InputHandler {
public:
    virtual ~InputHandler();

    virtual void onKeyEvent(int key, int scancode, int action, int mods);
    virtual void onTextEvent(unsigned int codepoint);
    virtual bool wantsTextInput() const { return false; }
    virtual void onMouseButtonEvent(int button, int action, int mods);
    virtual void onScrollEvent(double offsetX, double offsetY);

    virtual void onResizeEvent(const unsigned int width, const unsigned int height);

    virtual void update(float deltaSec);
};

