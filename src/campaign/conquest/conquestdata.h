#pragma once

#include <string>
#include <vector>

namespace conquest {

// One record of a campaign data file: `|`-separated, trimmed fields; blank lines and `#` comments are skipped.
struct DataLine {
    unsigned number = 0;
    std::vector<std::string> fields;
    std::string file;

    // Throws std::runtime_error naming the file and line.
    [[noreturn]] void fail(const std::string& what) const;
    const std::string& at(std::size_t index) const;
    float number_at(std::size_t index) const;
    unsigned count_at(std::size_t index) const;
};

// Reads the records of data/campaign/<name>; throws std::runtime_error when it is missing.
std::vector<DataLine> readDataFile(const std::string& name);

// One `[section]` of an INI campaign data file (`key = value` lines, `#` and `;` comments).
struct IniSection {
    std::string name;
    unsigned number = 0;
    std::string file;
    std::vector<std::pair<std::string, std::string>> values;

    [[noreturn]] void fail(const std::string& what) const;
    bool has(const std::string& key) const;
    // Throw std::runtime_error naming the file and the section when the key is missing or malformed.
    const std::string& text(const std::string& key) const;
    float number_of(const std::string& key) const;
    unsigned count_of(const std::string& key) const;
    float number_or(const std::string& key, float fallback) const;
    // A "min-max" pair such as "1-3"; a single number is both.
    std::pair<unsigned, unsigned> range_of(const std::string& key) const;
};

// Reads the sections of data/campaign/<name>; throws std::runtime_error when it is missing or malformed.
std::vector<IniSection> readIniFile(const std::string& name);
// The same for any INI file, given by its path from the repository root.
std::vector<IniSection> readIniPath(const std::string& path);

std::string lowerCase(std::string text);
std::vector<std::string> splitOn(const std::string& text, char separator);

}
