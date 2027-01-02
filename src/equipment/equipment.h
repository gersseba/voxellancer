#pragma once

#include <cstdint>
#include <string>


class Equipment {
public:
    Equipment(const std::string& equipmentKey);
    virtual ~Equipment();

    const std::string& equipmentKey() const;
    // Upgrade tier, for how it looks; what it does is set by whoever builds the ship.
    std::uint8_t mk() const { return m_mk; }
    void setMk(std::uint8_t mk) { m_mk = mk; }


protected:
    std::string m_equipmentKey;
    std::uint8_t m_mk = 1;
};

