#ifndef __EMSCRIPTEN__

#include "conquestconnection.h"

#include <algorithm>

namespace conquest {

Connection::Connection(std::unique_ptr<sf::TcpSocket> socket): m_socket(std::move(socket)) {
    m_socket->setBlocking(false);
    const auto address = m_socket->getRemoteAddress();
    m_loopback = address && *address == sf::IpAddress::LocalHost;
}

void Connection::send(const std::vector<std::uint8_t>& message) {
    if (!m_connected) return;
    const auto size = static_cast<std::uint32_t>(message.size());
    for (unsigned i = 0; i < 4; ++i) m_out.push_back(static_cast<std::uint8_t>(size >> (8 * i)));
    m_out.insert(m_out.end(), message.begin(), message.end());
}

bool Connection::pump() {
    if (!m_connected) return false;
    while (!m_out.empty()) {
        std::size_t sent = 0;
        const auto status = m_socket->send(m_out.data(), m_out.size(), sent);
        m_out.erase(m_out.begin(), m_out.begin() + static_cast<std::ptrdiff_t>(sent));
        if (status == sf::Socket::Status::NotReady || status == sf::Socket::Status::Partial) break;
        if (status != sf::Socket::Status::Done) { close(); return false; }
    }
    for (;;) {
        std::uint8_t buffer[16384];
        std::size_t received = 0;
        const auto status = m_socket->receive(buffer, sizeof(buffer), received);
        if (status == sf::Socket::Status::NotReady) break;
        if (status != sf::Socket::Status::Done && status != sf::Socket::Status::Partial) { close(); return false; }
        m_in.insert(m_in.end(), buffer, buffer + received);
        if (m_in.size() > MaxMessage * 2) { close(); return false; }
    }
    return true;
}

std::vector<std::vector<std::uint8_t>> Connection::take() {
    std::vector<std::vector<std::uint8_t>> messages;
    std::size_t position = 0;
    while (m_in.size() - position >= 4) {
        std::uint32_t size = 0;
        for (unsigned i = 0; i < 4; ++i) size |= static_cast<std::uint32_t>(m_in[position + i]) << (8 * i);
        if (size > MaxMessage) { close(); break; }
        if (m_in.size() - position - 4 < size) break;
        const auto begin = m_in.begin() + static_cast<std::ptrdiff_t>(position + 4);
        messages.emplace_back(begin, begin + size);
        position += 4 + size;
    }
    m_in.erase(m_in.begin(), m_in.begin() + static_cast<std::ptrdiff_t>(position));
    return messages;
}

void Connection::close() {
    if (m_connected) m_socket->disconnect();
    m_connected = false;
}

}

#endif
