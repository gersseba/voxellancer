#include "uitextinput.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace {
    const std::string Characters =
        " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.,!?:;'\"-+()0123456789/%*=_$";
}

bool UiTextInput::supported(unsigned int codepoint) {
    return codepoint < 128 && Characters.find(static_cast<char>(codepoint)) != std::string::npos;
}

UiTextInput::UiTextInput(std::string value, std::size_t limit):
    m_value(std::move(value)), m_caret(m_value.size()), m_anchor(m_caret), m_limit(limit) {
    if (m_value.size() > limit || !std::all_of(m_value.begin(), m_value.end(),
        [](unsigned char ch) { return supported(ch); }))
        throw std::invalid_argument("Text contains unsupported characters or exceeds its limit.");
}

std::size_t UiTextInput::selectionStart() const { return std::min(m_caret, m_anchor); }
std::size_t UiTextInput::selectionEnd() const { return std::max(m_caret, m_anchor); }
std::string UiTextInput::selectedText() const {
    return m_value.substr(selectionStart(), selectionEnd() - selectionStart());
}

bool UiTextInput::insert(const std::string& text) {
    if (!std::all_of(text.begin(), text.end(), [](unsigned char ch) { return supported(ch); })) {
        m_error = "Unsupported character. The current font supports basic English text.";
        return false;
    }
    if (m_value.size() - (selectionEnd() - selectionStart()) + text.size() > m_limit) {
        m_error = "Text is too long.";
        return false;
    }
    const auto start = selectionStart();
    m_value.replace(start, selectionEnd() - start, text);
    m_caret = m_anchor = start + text.size();
    m_error.clear();
    return true;
}

bool UiTextInput::character(unsigned int codepoint) {
    if (!supported(codepoint)) {
        m_error = "Unsupported character. The current font supports basic English text.";
        return false;
    }
    return insert(std::string(1, static_cast<char>(codepoint)));
}

void UiTextInput::move(std::size_t position, bool select) {
    m_caret = std::min(position, m_value.size());
    if (!select) m_anchor = m_caret;
}
void UiTextInput::left(bool select) {
    move(!select && selectionStart() != selectionEnd() ? selectionStart() : m_caret - (m_caret > 0), select);
}
void UiTextInput::right(bool select) {
    move(!select && selectionStart() != selectionEnd() ? selectionEnd() : m_caret + (m_caret < m_value.size()), select);
}
void UiTextInput::selectAll() { m_anchor = 0; m_caret = m_value.size(); }
void UiTextInput::eraseSelection() {
    if (selectionStart() != selectionEnd()) insert("");
}
void UiTextInput::backspace() {
    if (selectionStart() != selectionEnd()) eraseSelection();
    else if (m_caret > 0) { m_anchor = m_caret - 1; eraseSelection(); }
}
void UiTextInput::eraseForward() {
    if (selectionStart() != selectionEnd()) eraseSelection();
    else if (m_caret < m_value.size()) { m_anchor = m_caret + 1; eraseSelection(); }
}
