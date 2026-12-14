#pragma once

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>
#include <glow/ref_ptr.h>

#include "campaign/conquest/conquestsession.h"
#include "etc/contextdependant.h"

namespace glow { class Program; class Buffer; class VertexArrayObject; class Texture; }
class ScreenQuad;

namespace conquest {

// The docked screen of the conquest campaign: market, jobs, shipyard and hangar tabs over the
// station art of the conquest campaign. All state lives in the session; this only presents it.
class ConquestStation : public ContextDependant {
public:
    ConquestStation();
    ~ConquestStation();

    void draw(ConquestSession& session);
    bool key(int key, ConquestSession& session);
    bool mouse(int button, int action, glm::vec2 pointer, ConquestSession& session);

protected:
    void beforeContextDestroy() override;
    void afterContextRebuild() override {}

private:
    using Action = std::function<void(ConquestSession&)>;
    struct Hit {
        glm::vec4 bounds;
        Action primary, secondary;
    };
    struct Preview {
        struct Voxel { glm::ivec3 cell; glm::vec3 color; };
        std::vector<Voxel> voxels;
        std::vector<glm::ivec3> mounts;
        glm::vec3 center{0};
        float radius = 1;
    };

    std::unique_ptr<ScreenQuad> m_quad;
    glow::ref_ptr<glow::Program> m_panel, m_backgroundProgram;
    std::array<glow::ref_ptr<glow::Texture>, 4> m_backgrounds;
    std::vector<Hit> m_hits;
    glm::vec2 m_pointer{-1.0f};
    std::size_t m_row = 0, m_ship = 0, m_fleetScroll = 0, m_stockScroll = 0, m_itemScroll = 0;
    int m_slot = 0;
    std::optional<std::size_t> m_hoverItem;
    enum class Filter : std::uint8_t { Guns, Rockets, Shields, Energy, Mods };
    Filter m_filter = Filter::Guns;
    std::unordered_map<std::uint8_t, Preview> m_previews;
    // The bar shows the crew market, the news of the base and the surroundings, or the pressure heat map.
    int m_barView = 0;

    void initialize();
    void rectangle(glm::vec4 bounds, glm::vec3 color, float opacity = 1.0f);
    void background(std::size_t index);
    void text(const std::string& value, glm::vec2 position, float height, glm::vec3 color, float width);
    void button(glm::vec4 bounds, const std::string& label, bool enabled, Action action, Action secondary = {});
    void row(glm::vec4 bounds, bool selected, Action primary);
    void drawMarket(ConquestSession& session);
    void drawJobs(ConquestSession& session);
    void drawShipyard(ConquestSession& session);
    void drawHangar(ConquestSession& session);
    void drawArmoury(ConquestSession& session);
    void drawBar(ConquestSession& session);
    void drawNews(ConquestSession& session);
    void drawHeatMap(ConquestSession& session);
    void drawStrainBanner(ConquestSession& session);
    const Preview& preview(std::uint8_t hull);
    void drawShip(const OwnedShip& ship, glm::vec4 area);
    void drawItemStats(const ConquestSession& session, const OwnedShip& ship, std::optional<std::size_t> item);
    bool fitsItem(const ConquestSession& session, const OwnedShip& ship, int slot,
        const ConquestSession::Item& item) const;
    static bool filterIncludes(Filter filter, const ConquestSession::Item& item);
    std::size_t rowCount(const ConquestSession& session) const;
};

}
