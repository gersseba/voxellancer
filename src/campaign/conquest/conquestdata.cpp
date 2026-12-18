#include "conquestdata.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

namespace conquest {

namespace {
    std::string trimmed(const std::string& text) {
        const auto first = text.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return {};
        return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
    }
}

std::string lowerCase(std::string text) {
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::vector<std::string> splitOn(const std::string& text, char separator) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (;;) {
        const auto end = text.find(separator, start);
        parts.push_back(trimmed(text.substr(start, end == std::string::npos ? end : end - start)));
        if (end == std::string::npos) return parts;
        start = end + 1;
    }
}

void DataLine::fail(const std::string& what) const {
    throw std::runtime_error(file + ":" + std::to_string(number) + ": " + what);
}

const std::string& DataLine::at(std::size_t index) const {
    if (index >= fields.size()) fail("missing field " + std::to_string(index + 1));
    return fields[index];
}

float DataLine::number_at(std::size_t index) const {
    const auto& text = at(index);
    char* end = nullptr;
    const float value = std::strtof(text.c_str(), &end);
    if (text.empty() || *end) fail("'" + text + "' is not a number");
    return value;
}

unsigned DataLine::count_at(std::size_t index) const {
    const auto value = number_at(index);
    if (value < 0) fail("expected a count");
    return static_cast<unsigned>(value);
}

std::vector<DataLine> readDataFile(const std::string& name) {
    const std::string path = "data/campaign/" + name;
    std::ifstream in(path);
    if (!in) throw std::runtime_error("Campaign data file not readable: " + path);
    std::vector<DataLine> lines;
    std::string text;
    for (unsigned number = 1; std::getline(in, text); ++number) {
        text = trimmed(text);
        if (text.empty() || text.front() == '#') continue;
        lines.push_back({number, splitOn(text, '|'), path});
    }
    return lines;
}

void IniSection::fail(const std::string& what) const {
    throw std::runtime_error(file + ":" + std::to_string(number) + ": [" + name + "] " + what);
}

bool IniSection::has(const std::string& key) const {
    return std::any_of(values.begin(), values.end(), [&](const auto& entry) { return entry.first == key; });
}

const std::string& IniSection::text(const std::string& key) const {
    for (const auto& entry : values)
        if (entry.first == key) return entry.second;
    fail("missing '" + key + "'");
}

float IniSection::number_of(const std::string& key) const {
    const auto& value = text(key);
    char* end = nullptr;
    const float result = std::strtof(value.c_str(), &end);
    if (value.empty() || *end) fail("'" + key + "' is not a number: '" + value + "'");
    return result;
}

unsigned IniSection::count_of(const std::string& key) const {
    const float value = number_of(key);
    if (value < 0) fail("'" + key + "' must not be negative");
    return static_cast<unsigned>(value);
}

float IniSection::number_or(const std::string& key, float fallback) const { return has(key) ? number_of(key) : fallback; }

std::pair<unsigned, unsigned> IniSection::range_of(const std::string& key) const {
    const auto& value = text(key);
    const auto dash = value.find('-');
    char* end = nullptr;
    const long low = std::strtol(value.c_str(), &end, 10);
    long high = low;
    if (dash != std::string::npos) high = std::strtol(value.c_str() + dash + 1, &end, 10);
    if (value.empty() || *end || low < 0 || high < low) fail("'" + key + "' is not a range like 1-3: '" + value + "'");
    return {static_cast<unsigned>(low), static_cast<unsigned>(high)};
}

std::vector<IniSection> readIniFile(const std::string& name) { return readIniPath("data/campaign/" + name); }

std::vector<IniSection> readIniPath(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("Campaign data file not readable: " + path);
    std::vector<IniSection> sections;
    std::string text;
    for (unsigned number = 1; std::getline(in, text); ++number) {
        text = trimmed(text);
        if (text.empty() || text.front() == '#' || text.front() == ';') continue;
        if (text.front() == '[') {
            if (text.back() != ']') throw std::runtime_error(path + ":" + std::to_string(number) + ": unterminated section header");
            sections.push_back({trimmed(text.substr(1, text.size() - 2)), number, path, {}});
            continue;
        }
        const auto equals = text.find('=');
        if (equals == std::string::npos || sections.empty())
            throw std::runtime_error(path + ":" + std::to_string(number) + ": expected 'key = value' inside a [section]");
        sections.back().values.emplace_back(trimmed(text.substr(0, equals)), trimmed(text.substr(equals + 1)));
    }
    return sections;
}

}
