#pragma once

#ifndef __EMSCRIPTEN__

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <SFML/Network/TcpSocket.hpp>

namespace conquest {

// One non-blocking TCP link carrying length-prefixed messages (4 byte little-endian size).
class Connection {
public:
    explicit Connection(std::unique_ptr<sf::TcpSocket> socket);

    bool connected() const { return m_connected; }
    // True when the peer connected from this machine.
    bool loopback() const { return m_loopback; }
    // Moves bytes both ways; call regularly. Returns false once the link is gone.
    bool pump();
    void send(const std::vector<std::uint8_t>& message);
    // Complete messages received so far.
    std::vector<std::vector<std::uint8_t>> take();
    void close();

    static constexpr std::size_t MaxMessage = 1u << 22;

private:
    std::unique_ptr<sf::TcpSocket> m_socket;
    std::vector<std::uint8_t> m_in, m_out;
    bool m_connected = true, m_loopback = false;
};

}

#endif
