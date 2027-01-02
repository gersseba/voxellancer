#include "conquestenvironment.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <cstdlib>
#include <stdexcept>

#include "conquestdata.h"
#include "conquestsession.h"
#include "conquestwire.h"
#include "conquestworld.h"

namespace conquest {

namespace {
    using Environment = CombatEnvironment;

    struct Preset {
        Environment environment;
        std::vector<std::array<glm::vec3, 3>> palettes;
    };

    constexpr std::uint8_t PlanetLooks = 8;

    glm::vec3 colorOf(const IniSection& section, const std::string& text) {
        char* end = nullptr;
        const auto rgb = std::strtoul(text.c_str(), &end, 16);
        if (text.size() != 6 || *end) section.fail("not a colour like 4a2d8f: '" + text + "'");
        return glm::vec3((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff) / 255.0f;
    }

    float within(const IniSection& section, const char* key, float low, float high) {
        const float value = section.number_of(key);
        if (!(value >= low && value <= high))
            section.fail(std::string("'") + key + "' must be between " + std::to_string(low) + " and " + std::to_string(high));
        return value;
    }

    Preset presetOf(const IniSection& section) {
        Preset preset;
        auto& cover = preset.environment.cover;
        try {
            cover.layout = procedural::coverLayoutFromName(section.text("cover"));
        } catch (const std::invalid_argument& error) {
            section.fail(error.what());
        }
        cover.density = within(section, "cover_density", 0.1f, 4.0f);
        cover.size = within(section, "cover_size", 0.3f, 2.0f);
        auto& cloud = preset.environment.cloud;
        cloud.density = within(section, "cloud_density", 0.0f, 1.0f);
        cloud.opacity = within(section, "cloud_opacity", 0.0f, 1.0f);
        cloud.scale = within(section, "cloud_scale", 0.2f, 5.0f);
        cloud.lightning = within(section, "lightning", 0.0f, 120.0f);
        for (const auto& palette : splitOn(section.text("cloud_colors"), ',')) {
            std::vector<std::string> names;
            for (const auto& name : splitOn(palette, ' ')) if (!name.empty()) names.push_back(name);
            if (names.size() != 3) section.fail("'cloud_colors' needs three colours per palette");
            preset.palettes.push_back({colorOf(section, names[0]), colorOf(section, names[1]), colorOf(section, names[2])});
        }
        auto& debris = preset.environment.debris;
        const auto& kind = section.text("drift");
        if (kind != "rocks" && kind != "wreckage") section.fail("'drift' must be rocks or wreckage");
        debris.kind = kind == "rocks" ? Environment::Drift::Rocks : Environment::Drift::Wreckage;
        debris.density = within(section, "drift_density", 0.0f, 4.0f);
        debris.spread = within(section, "drift_spread", 0.0f, 1.0f);
        debris.dust = within(section, "dust", 0.0f, 4.0f);
        debris.dustColor = colorOf(section, section.text("dust_color"));
        return preset;
    }

    const Preset& presetFor(BiomeType type) {
        static const auto presets = [] {
            std::array<std::optional<Preset>, BiomeTypeCount> result;
            for (const auto& section : readIniFile("biomes.ini")) {
                const auto biome = biomeByKey(section.name);
                if (!biome) section.fail("unknown biome");
                result[static_cast<std::size_t>(*biome)] = presetOf(section);
            }
            for (std::uint8_t i = 0; i < BiomeTypeCount; ++i)
                if (!result[i]) throw std::runtime_error(std::string("biomes.ini: missing [") + biomeKey(static_cast<BiomeType>(i)) + "]");
            return result;
        }();
        return *presets.at(static_cast<std::size_t>(type));
    }

    // How a node looks from a place of the map. Sizes are the radius as a share of the distance.
    struct Sighting {
        const Node* node;
        float distance, size, angle;
    };

    std::optional<Sighting> sight(const Node& node, glm::vec2 from) {
        if (node.hidden && !node.revealed) return std::nullopt;
        // Radius in map units of the bodies that are only marks on the map, and the smallest and largest they are
        // drawn. Whatever would be smaller than `least` is too far away to be seen.
        float radius = node.radius, least, most;
        bool always = false;
        switch (node.kind) {
        case NodeKind::Sun: least = 0.03f; most = 0.34f; always = true; break;
        case NodeKind::Planet: least = 0.05f; most = 0.34f; break;
        case NodeKind::Moon: radius = 0.035f; least = 0.05f; most = 0.25f; break;
        case NodeKind::Station: radius = 0.018f; least = 0.03f; most = 0.12f; break;
        default: return std::nullopt;
        }
        const auto away = node.position - from;
        const float distance = glm::length(away), size = radius / std::max(distance, 1e-3f);
        if (size < least && !always) return std::nullopt;
        return Sighting{&node, distance, std::clamp(size, least, most), distance > 1e-4f ? std::atan2(away.y, away.x) : 0.0f};
    }

    std::vector<Environment::Body> bodiesAt(const ConquestWorld& world, glm::vec2 position, std::uint64_t seed) {
        std::vector<Sighting> seen;
        for (const auto& entry : world.nodes())
            if (const auto found = sight(entry.second, position)) seen.push_back(*found);
        // The largest first; nodes() is ordered, so equals keep their order.
        std::stable_sort(seen.begin(), seen.end(), [](const Sighting& a, const Sighting& b) { return a.size > b.size; });
        if (seen.size() > Environment::MaxBodies) seen.resize(Environment::MaxBodies);
        std::vector<Environment::Body> bodies;
        if (seen.empty()) return bodies;
        procedural::CoverRandom random(seed ^ 0x9e3779b97f4a7c15ull);
        // The fight may face any way, so it faces roughly the most prominent body: a little to one side of the enemy.
        const float aside = random.range(0.35f, 0.6f) * (random.unit() < 0.5f ? -1.0f : 1.0f);
        const float turn = aside - seen.front().angle;
        for (const auto& sighting : seen) {
            const auto& node = *sighting.node;
            Environment::Body body;
            body.variant = node.id;
            switch (node.kind) {
            case NodeKind::Sun: body.kind = Environment::BodyKind::Sun; break;
            case NodeKind::Planet: body.kind = Environment::BodyKind::Planet; body.look = node.look % PlanetLooks; break;
            case NodeKind::Moon: body.kind = Environment::BodyKind::Moon; body.look = node.id % 2 ? 2 : 7; break;
            default: body.kind = Environment::BodyKind::Station; body.look = static_cast<std::uint8_t>(node.base); break;
            }
            // Farther on the map is farther here, so bodies cover each other as they should.
            const float distance = 2700.0f + 4300.0f * sighting.distance / (sighting.distance + 0.8f);
            const float angle = sighting.angle + turn;
            // The map is flat; a little height of its own keeps them from standing in a row.
            const float height = procedural::CoverRandom(node.id * 7919ull + 3).range(-0.2f, 0.24f);
            const float flat = std::sqrt(1.0f - height * height);
            body.radius = std::min(sighting.size * distance, distance - Environment::ClearRadius);
            body.position = glm::vec3(std::sin(angle) * flat, height, -std::cos(angle) * flat) * distance;
            bodies.push_back(body);
        }
        return bodies;
    }

    float finite(float value, float low, float high) {
        if (!(value >= low && value <= high)) throw std::runtime_error("bad environment");
        return value;
    }

    void putVec(wire::Writer& out, const glm::vec3& value) {
        for (int i = 0; i < 3; ++i) out.put(value[i]);
    }

    glm::vec3 getVec(wire::Reader& in, float low, float high) {
        glm::vec3 value;
        for (int i = 0; i < 3; ++i) value[i] = finite(in.get<float>(), low, high);
        return value;
    }

    std::uint8_t below(std::uint8_t value, std::uint8_t count) {
        if (value >= count) throw std::runtime_error("bad environment");
        return value;
    }
}

CombatEnvironment biomeEnvironment(BiomeType type, std::uint8_t look, float depth) {
    auto environment = presetFor(type).environment;
    environment.cloud.colors = biomePalette(type, look);
    const float share = 0.5f + 0.5f * std::clamp(depth, 0.0f, 1.0f);
    environment.cloud.density *= share;
    environment.cloud.lightning *= share;
    environment.cover.density *= share;
    environment.debris.density *= share;
    environment.debris.dust *= share;
    return environment;
}

const std::array<glm::vec3, 3>& biomePalette(BiomeType type, std::uint8_t look) {
    const auto& palettes = presetFor(type).palettes;
    return palettes[look % palettes.size()];
}

CombatEnvironment environmentAt(const ConquestWorld& world, glm::vec2 position, std::uint64_t seed) {
    const auto* node = world.biomeNodeAt(position);
    const float depth = node ? 2.0f * (1.0f - glm::distance(node->position, position) / node->extent) : 1.0f;
    auto environment = node ? biomeEnvironment(node->biome, node->look, depth) : biomeEnvironment(BiomeType::None);
    // Now and then a stray line of rocks crosses open space.
    if (!node && environment.cover.layout == procedural::CoverLayout::Empty && seed % 4 == 0)
        environment.cover.layout = procedural::CoverLayout::AsteroidLine;
    environment.seed = seed;
    environment.bodies = bodiesAt(world, position, seed);
    return environment;
}

CombatEnvironment showcaseEnvironment(const std::string& key) {
    const auto type = biomeByKey(key);
    if (!type) throw std::invalid_argument("Unknown biome: " + key);
    const ConquestSession session;
    for (const auto& entry : session.world().nodes()) {
        const auto& node = entry.second;
        // Open space is shown where a new campaign starts to fight: near a planet.
        if (*type == BiomeType::None ? node.kind == NodeKind::Planet : node.biome == *type)
            return environmentAt(session.world(), node.position + glm::vec2(0.35f, 0.1f) * (*type == BiomeType::None ? 1.2f : node.extent), 1);
    }
    // No such place on the map: the biome alone.
    auto environment = biomeEnvironment(*type);
    environment.seed = 1;
    return environment;
}

std::vector<std::uint8_t> encodeEnvironment(const CombatEnvironment& environment) {
    wire::Writer out;
    out.put(environment.seed);
    out.put(static_cast<std::uint8_t>(environment.cover.layout));
    out.put(environment.cover.density);
    out.put(environment.cover.size);
    out.put(environment.cloud.density);
    out.put(environment.cloud.opacity);
    out.put(environment.cloud.scale);
    out.put(environment.cloud.lightning);
    for (const auto& color : environment.cloud.colors) putVec(out, color);
    out.put(static_cast<std::uint8_t>(environment.debris.kind));
    out.put(environment.debris.density);
    out.put(environment.debris.spread);
    out.put(environment.debris.dust);
    putVec(out, environment.debris.dustColor);
    const auto count = std::min(environment.bodies.size(), Environment::MaxBodies);
    out.put(static_cast<std::uint8_t>(count));
    for (std::size_t i = 0; i < count; ++i) {
        const auto& body = environment.bodies[i];
        out.put(static_cast<std::uint8_t>(body.kind));
        out.put(body.look);
        out.put(body.variant);
        putVec(out, body.position);
        out.put(body.radius);
    }
    return out.data();
}

CombatEnvironment decodeEnvironment(const std::vector<std::uint8_t>& bytes) {
    using Cover = procedural::CoverLayout;
    wire::Reader in(bytes);
    CombatEnvironment environment;
    environment.seed = in.get<std::uint64_t>();
    environment.cover.layout = static_cast<Cover>(below(in.get<std::uint8_t>(), static_cast<std::uint8_t>(Cover::DebrisChunk) + 1));
    environment.cover.density = finite(in.get<float>(), 0.0f, 8.0f);
    environment.cover.size = finite(in.get<float>(), 0.1f, 4.0f);
    environment.cloud.density = finite(in.get<float>(), 0.0f, 1.0f);
    environment.cloud.opacity = finite(in.get<float>(), 0.0f, 1.0f);
    environment.cloud.scale = finite(in.get<float>(), 0.1f, 10.0f);
    environment.cloud.lightning = finite(in.get<float>(), 0.0f, 600.0f);
    for (auto& color : environment.cloud.colors) color = getVec(in, 0.0f, 1.0f);
    environment.debris.kind = static_cast<Environment::Drift>(below(in.get<std::uint8_t>(), 2));
    environment.debris.density = finite(in.get<float>(), 0.0f, 8.0f);
    environment.debris.spread = finite(in.get<float>(), 0.0f, 1.0f);
    environment.debris.dust = finite(in.get<float>(), 0.0f, 8.0f);
    environment.debris.dustColor = getVec(in, 0.0f, 1.0f);
    environment.bodies.resize(below(in.get<std::uint8_t>(), Environment::MaxBodies + 1));
    for (auto& body : environment.bodies) {
        body.kind = static_cast<Environment::BodyKind>(below(in.get<std::uint8_t>(), 4));
        body.look = below(in.get<std::uint8_t>(), body.kind == Environment::BodyKind::Station ? BaseTypeCount : PlanetLooks);
        body.variant = in.get<std::uint32_t>();
        body.position = getVec(in, -20000.0f, 20000.0f);
        body.radius = finite(in.get<float>(), 1.0f, 20000.0f);
    }
    if (in.remaining()) throw std::runtime_error("bad environment");
    return environment;
}

}
