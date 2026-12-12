#pragma once

#include <cstddef>
#include <string>

// Single-line editor for characters supported by the current UI font.
class UiTextInput {
public:
    explicit UiTextInput(std::string value = {}, std::size_t limit = 255);
    const std::string& value() const { return m_value; }
    std::size_t caret() const { return m_caret; }
    std::size_t selectionStart() const;
    std::size_t selectionEnd() const;
    std::string selectedText() const;
    const std::string& error() const { return m_error; }
    bool insert(const std::string& text);
    bool character(unsigned int codepoint);
    void move(std::size_t position, bool select = false);
    void left(bool select = false);
    void right(bool select = false);
    void selectAll();
    void backspace();
    void eraseForward();
    void eraseSelection();
    static bool supported(unsigned int codepoint);

private:
    std::string m_value, m_error;
    std::size_t m_caret = 0, m_anchor = 0, m_limit;
};
