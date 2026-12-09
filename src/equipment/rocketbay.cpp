#include "rocketbay.h"

#include <algorithm>
#include <cmath>

namespace rockets {

unsigned Bay::used() const {
    unsigned sum = 0;
    for (const auto& s : m_stacks) sum += s.count * type(s.type).size;
    return sum;
}

unsigned Bay::total() const {
    unsigned sum = 0;
    for (const auto& s : m_stacks) sum += s.count;
    return sum;
}

unsigned Bay::add(std::uint8_t id, unsigned count) {
    if (id >= TypeCount || m_mk == 0) return 0;
    const unsigned size = type(id).size, free = m_capacity > used() ? m_capacity - used() : 0;
    const unsigned fit = std::min(count, free / size);
    if (!fit) return 0;
    for (auto& s : m_stacks)
        if (s.type == id) { s.count = static_cast<std::uint16_t>(s.count + fit); return fit; }
    m_stacks.push_back({id, static_cast<std::uint16_t>(fit)});
    return fit;
}

bool Bay::move(std::size_t index, int direction) {
    const auto other = static_cast<long>(index) + direction;
    if (index >= m_stacks.size() || other < 0 || other >= static_cast<long>(m_stacks.size())) return false;
    std::swap(m_stacks[index], m_stacks[static_cast<std::size_t>(other)]);
    return true;
}

int Bay::next() const {
    for (std::size_t i = 0; i < m_stacks.size(); ++i)
        if (m_stacks[i].count > 0 && fires(m_mk, type(m_stacks[i].type))) return static_cast<int>(i);
    return -1;
}

std::uint8_t Bay::launch() {
    const int index = next();
    if (index < 0 || !ready()) return TypeCount;
    auto& stack = m_stacks[static_cast<std::size_t>(index)];
    --stack.count;
    const auto id = stack.type;
    if (stack.count == 0) m_stacks.erase(m_stacks.begin() + index);
    m_cooldownLength = type(id).cooldown * cooldownScale(m_mk);
    m_cooldown = m_cooldownLength;
    return id;
}

bool worthFiring(const Type& rocket, const Situation& s, float accuracy, float noise) {
    accuracy = std::clamp(accuracy, 0.0f, 1.0f);
    const float error = (1.0f - accuracy) * noise;
    const float distance = s.distance * (1.0f + 0.4f * error);
    const float angle = std::fabs(s.angle + 25.0f * error);
    if (s.allyInBlast) return false;
    // Heavy rockets are wasted on small targets.
    if (rocket.size >= 4 && s.targetRadius < 10.0f) return false;
    if (homing(rocket)) return distance <= rocket.range * 0.95f && angle <= rocket.seekerCone;
    // Unguided: only aligned and not at the edge of the range.
    return distance <= rocket.range * 0.75f && angle <= 8.0f;
}

int choose(const Bay& bay, const Situation& s, float accuracy, float noise) {
    const int next = bay.next();
    if (next < 0 || !bay.ready()) return -1;
    // Rockets fire in inventory order; the AI only decides whether the next eligible one suits now.
    return worthFiring(type(bay.stacks()[static_cast<std::size_t>(next)].type), s, accuracy, noise) ? next : -1;
}

}
