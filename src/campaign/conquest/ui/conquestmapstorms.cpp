#include "conquestmapstorms.h"

#include <algorithm>
#include <cmath>

#include "campaign/conquest/conquestsession.h"
#include "conquestmapeffects.h"
#include "conquestmapspace.h"

namespace conquest {

namespace {
    constexpr float TwoPi = 6.2831853f;

    float between(std::mt19937& random, float low, float high) {
        return std::uniform_real_distribution<float>(low, high)(random);
    }

    glm::vec3 color(std::uint32_t rgb) {
        return glm::vec3((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff) / 255.0f;
    }

    std::array<glm::vec3, 3> palette(const Node& node) {
        static const std::uint32_t nebulas[3][3] = {{0x8f2a2a, 0xd8452e, 0xf08a3c}, {0x4a2d8f, 0x7a4bd1, 0xa77be8}, {0x1d7a82, 0x2fb7a8, 0x6fe0c8}};
        static const std::uint32_t storm[3] = {0x1c3a78, 0x3a68b8, 0x8fc8ff}, anomaly[3] = {0x4a2a80, 0x9a60d8, 0x80e0ff},
            well[3] = {0x100818, 0x302048, 0x584878};
        const auto* colors = node.biome == BiomeType::Nebula ? nebulas[node.look % 3] : node.biome == BiomeType::IonStorm ? storm
            : node.biome == BiomeType::Anomaly ? anomaly : well;
        return {color(colors[0]), color(colors[1]), color(colors[2])};
    }

    // A jagged line from a to b that wanders more the longer it is, with a few thinner side branches.
    void jagged(std::vector<MapStorms::Segment>& bolt, glm::vec2 from, glm::vec2 to, float width, int branches, std::mt19937& random) {
        constexpr int Steps = 9;
        const glm::vec2 along = to - from, across(-along.y, along.x);
        glm::vec2 previous = from;
        for (int i = 1; i <= Steps; ++i) {
            const float t = float(i) / Steps;
            const glm::vec2 next = i == Steps ? to : from + along * t + across * between(random, -0.11f, 0.11f);
            bolt.push_back({previous, next, width * (1.0f - 0.5f * t)});
            if (branches > 0 && i > 1 && i < Steps - 1 && between(random, 0, 1) < 0.35f) {
                --branches;
                const float turn = between(random, 0.4f, 0.9f) * (between(random, 0, 1) < 0.5f ? 1.0f : -1.0f);
                const glm::vec2 way(along.x * std::cos(turn) - along.y * std::sin(turn), along.x * std::sin(turn) + along.y * std::cos(turn));
                jagged(bolt, next, next + way * between(random, 0.2f, 0.4f), width * 0.55f, 0, random);
            }
            previous = next;
        }
    }
}

// Two or three quick flickers that die away.
float MapStorms::Strike::brightness() const {
    const float t = std::clamp(age / duration, 0.0f, 1.0f);
    return power * (1.0f - t) * (1.0f - t) * (0.55f + 0.45f * std::cos(t * TwoPi * 2.5f));
}

bool MapStorms::isCloud(const Node& node) {
    return node.kind == NodeKind::Biome && (node.biome == BiomeType::Nebula || node.biome == BiomeType::IonStorm ||
        node.biome == BiomeType::Anomaly || node.biome == BiomeType::GravityWell);
}

bool MapStorms::strikes(const Node& node) {
    return isCloud(node) && (node.biome == BiomeType::Nebula || node.biome == BiomeType::IonStorm);
}

void MapStorms::clear() {
    m_wait.clear();
    m_strikes.clear();
    m_clouds.clear();
    m_bolts.clear();
}

MapStorms::Strike MapStorms::strike(const Node& node, float size, std::mt19937& random) {
    const float angle = between(random, 0, TwoPi), distance = std::sqrt(between(random, 0, 1)) * 0.6f * node.extent;
    Strike result{node.id, glm::vec2(std::cos(angle), std::sin(angle)) * distance, between(random, 0.22f, 0.4f) * size, 0.0f,
        between(random, 0.35f, 0.7f), between(random, 0.6f, 1.0f), {}};
    // Half of them stay hidden in the cloud and only light it up from inside.
    if (between(random, 0, 1) < 0.5f) {
        const float heading = between(random, 0, TwoPi);
        const auto half = glm::vec2(std::cos(heading), std::sin(heading)) * node.extent * between(random, 0.07f, 0.15f) * size;
        jagged(result.bolt, result.position - half, result.position + half, 1.0f, 3, random);
    }
    return result;
}

void MapStorms::update(const ConquestSession& session, const MapEffectSettings& settings, float deltaSec, std::mt19937& random) {
    using S = MapEffectSettings;
    const float rate = settings.value(S::Lightning, S::LightningRate), light = settings.value(S::Lightning, S::LightningBrightness);
    const float size = settings.value(S::Lightning, S::LightningSize);
    const mapspace::Frame frame{session.viewCenter(), session.viewZoom()};
    // Scene units per screen height; the widest usual window shows about one of them to each side.
    const float screen = mapspace::unit() / mapspace::Scale;
    m_time += deltaSec;
    for (auto& strike : m_strikes) strike.age += deltaSec;
    m_strikes.erase(std::remove_if(m_strikes.begin(), m_strikes.end(), [&](const Strike& strike) {
        return strike.age >= strike.duration || !session.world().node(strike.node);
    }), m_strikes.end());

    m_clouds.clear();
    m_bolts.clear();
    for (const auto& entry : session.world().nodes()) {
        const auto& node = entry.second;
        if (!isCloud(node) || !session.nodeShown(node)) continue;
        MapCloud cloud;
        cloud.center = mapspace::toWorld(node.position, frame);
        cloud.radius = node.extent * mapspace::unit() * frame.zoom;
        if (std::abs(cloud.center.x) - cloud.radius * 1.25f > screen * 1.3f || std::abs(cloud.center.z) - cloud.radius * 1.25f > screen * 0.6f) continue;
        cloud.extent = node.extent;
        cloud.colors = palette(node);
        cloud.strength = node.biome == BiomeType::Nebula ? 0.5f : 0.42f;
        cloud.seed = float(node.id % 97) * 3.17f;
        cloud.time = m_time;
        if (strikes(node) && rate > 0) {
            // An ion storm is what its name says; a nebula only flickers from time to time.
            const float mean = 60.0f / (rate * (node.biome == BiomeType::IonStorm ? 2.5f : 1.0f));
            auto& wait = m_wait.emplace(node.id, between(random, 0.1f, 1.0f) * mean).first->second;
            wait -= deltaSec;
            if (wait <= 0) {
                wait = mean * between(random, 0.4f, 1.6f);
                const auto active = std::count_if(m_strikes.begin(), m_strikes.end(), [&](const Strike& s) { return s.node == node.id; });
                if (active < int(MapCloud::MaxFlashes)) m_strikes.push_back(strike(node, size, random));
            }
        }
        std::size_t flash = 0;
        for (const auto& strike : m_strikes) {
            if (strike.node != node.id) continue;
            const float bright = strike.brightness() * light;
            if (flash < MapCloud::MaxFlashes)
                cloud.flashes[flash++] = {strike.position / node.extent, bright, strike.reach};
            const glm::vec3 tint = glm::mix(cloud.colors[2], glm::vec3(0.85f, 0.92f, 1.0f), 0.7f);
            for (const auto& segment : strike.bolt) {
                const auto from = mapspace::toWorld(node.position + segment.from, frame), to = mapspace::toWorld(node.position + segment.to, frame);
                const auto line = to - from;
                const float length = glm::length(line);
                // The glow of a bolt would shine through the bars above and below the map.
                const auto shown = [&](const glm::vec3& at) {
                    const float y = 0.5f + at.z / screen;
                    return y > mapspace::MapTop && y < mapspace::MapBottom;
                };
                if (length < 1e-3f || !shown(from) || !shown(to)) continue;
                const auto turn = glm::angleAxis(std::atan2(line.x, line.z), glm::vec3(0, 1, 0));
                // Just below the plane, so planets, stations and ships stay in front.
                const auto middle = (from + to) * 0.5f - glm::vec3(0, 4, 0);
                const float width = segment.width * screen * 0.0028f * std::clamp(frame.zoom, 0.35f, 1.0f);
                // The bolt stays crisp until the glow around it has nearly gone.
                const float glare = std::min(1.0f, bright * 2.5f);
                m_bolts.push_back({middle, {width, 0.5f, length + width}, turn, {tint, glare}});
                m_bolts.push_back({middle, {width * 4.0f, 0.5f, length + width}, turn, {tint, glare * 0.2f}});
            }
        }
        m_clouds.push_back(cloud);
    }
}

}
