#pragma once

#include <algorithm>
#include <string>

class TimedNotice {
public:
    void show(const std::string& text, float duration) {
        m_text = text;
        m_remaining = std::max(0.0f, duration);
    }

    void update(float elapsed) {
        m_remaining = std::max(0.0f, m_remaining - std::max(0.0f, elapsed));
    }

    bool visible() const { return m_remaining > 0 && !m_text.empty(); }
    const std::string& text() const { return m_text; }

private:
    std::string m_text;
    float m_remaining = 0;
};
