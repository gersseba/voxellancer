#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

#include <glm/vec2.hpp>

namespace conquest::wire {

// Byte buffers for the conquest messages. Both ends are the same build on one machine, so
// values are copied as they are.
class Writer {
public:
    template <class T> void put(T value) {
        static_assert(std::is_trivially_copyable_v<T>);
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(&value);
        m_data.insert(m_data.end(), bytes, bytes + sizeof(T));
    }
    void put(bool value) { put<std::uint8_t>(value ? 1 : 0); }
    void put(const std::string& value) {
        put<std::uint16_t>(static_cast<std::uint16_t>(std::min<std::size_t>(value.size(), 65535)));
        m_data.insert(m_data.end(), value.begin(), value.begin() + std::min<std::size_t>(value.size(), 65535));
    }
    void put(glm::vec2 value) { put(value.x); put(value.y); }
    void putBytes(const std::vector<std::uint8_t>& value) {
        put<std::uint32_t>(static_cast<std::uint32_t>(value.size()));
        m_data.insert(m_data.end(), value.begin(), value.end());
    }
    const std::vector<std::uint8_t>& data() const { return m_data; }

private:
    std::vector<std::uint8_t> m_data;
};

// Throws std::runtime_error when the data ends early, so a corrupt message is dropped.
class Reader {
public:
    Reader(const std::uint8_t* data, std::size_t size): m_data(data), m_size(size) {}
    explicit Reader(const std::vector<std::uint8_t>& data): Reader(data.data(), data.size()) {}

    template <class T> T get() {
        static_assert(std::is_trivially_copyable_v<T>);
        if (m_position + sizeof(T) > m_size) throw std::runtime_error("Truncated conquest message.");
        T value;
        std::memcpy(&value, m_data + m_position, sizeof(T));
        m_position += sizeof(T);
        return value;
    }
    bool getBool() { return get<std::uint8_t>() != 0; }
    std::string getString() {
        const auto length = get<std::uint16_t>();
        if (m_position + length > m_size) throw std::runtime_error("Truncated conquest message.");
        std::string value(reinterpret_cast<const char*>(m_data + m_position), length);
        m_position += length;
        return value;
    }
    std::vector<std::uint8_t> getBytes() {
        const auto length = get<std::uint32_t>();
        if (m_position + length > m_size) throw std::runtime_error("Truncated conquest message.");
        std::vector<std::uint8_t> value(m_data + m_position, m_data + m_position + length);
        m_position += length;
        return value;
    }
    glm::vec2 getVec2() { const auto x = get<float>(); const auto y = get<float>(); return {x, y}; }
    std::size_t remaining() const { return m_size - m_position; }

private:
    const std::uint8_t* m_data;
    std::size_t m_size, m_position = 0;
};

}
