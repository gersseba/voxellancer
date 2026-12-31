#pragma once

#include <cstddef>
#include <utility>
#include <vector>

#include <glow/logging.h>

/**
 * Events that clients only turn into sights and sounds, waiting to be sent. When nobody fetches
 * them in time the excess is dropped: a missing spark must not end the fight.
 */
template<typename Event>
class EffectEventQueue {
public:
    static constexpr std::size_t Capacity = 4096;

    void push(Event event) {
        if (m_events.size() < Capacity) {
            m_events.push_back(std::move(event));
        } else if (!m_dropped) {
            m_dropped = true;
            glow::warning("Too many effect events are waiting; dropping new ones.");
        }
    }

    std::vector<Event> drain() {
        std::vector<Event> events;
        events.swap(m_events);
        m_dropped = false;
        return events;
    }

    void clear() { drain(); }

private:
    std::vector<Event> m_events;
    bool m_dropped = false;
};
