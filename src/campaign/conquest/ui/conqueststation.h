#pragma once

#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include <glm/glm.hpp>
#include <glow/ref_ptr.h>

#include "campaign/conquest/conquestsession.h"
#include "etc/contextdependant.h"
#include "factionemblems.h"
#include "ui/shipmodel.h"
#include "ui/shippreview.h"
#include "ui/uipainter.h"

namespace glow { class Texture; }
class TuningModel;

namespace conquest {

// The docked screen of the conquest campaign: trade, jobs, shipyard, armoury and bar tabs over the
// station art of the conquest campaign. All state lives in the session; this only presents it.
class ConquestStation : public ContextDependant {
public:
    ConquestStation();
    ~ConquestStation();

    void draw(ConquestSession& session);
    bool key(int key, ConquestSession& session);
    bool mouse(int button, int action, glm::vec2 pointer, ConquestSession& session);
    // The mouse wheel scrolls the stock list.
    void scroll(double offset);
    // In a virtual base the bar tab becomes the tuning of guns, rockets and effects.
    void setTuning(TuningModel* tuning) { m_tuning = tuning; }

protected:
    void beforeContextDestroy() override;
    void afterContextRebuild() override {}

private:
    using Action = std::function<void(ConquestSession&)>;
    struct Hit {
        glm::vec4 bounds;
        Action primary, secondary;
    };

    UiPainter m_painter;
    FactionEmblems m_emblems;
    glow::ref_ptr<glow::Texture> m_icons;
    std::array<glow::ref_ptr<glow::Texture>, 4> m_backgrounds;
    std::vector<Hit> m_hits;
    glm::vec2 m_pointer{-1.0f};
    std::size_t m_row = 0, m_ship = 0, m_fleetScroll = 0, m_listScroll = 0;
    std::array<std::size_t, 2> m_tradeScroll{0, 0};
    int m_slot = 0;
    ConquestSession::Tab m_shownTab = ConquestSession::Tab::Market;
    std::string m_staleMessage;

    enum Category : std::uint8_t { Commodities, Weapons, Equipment, Pilots };
    // One kind of ware as the trade screen shows it: what the vendor offers and what the fleet holds.
    struct Ware {
        enum Type : std::uint8_t { Commodity, Gear, Captive };
        std::string id;
        Category category = Commodities;
        Type type = Commodity;
        Good good{};
        FactionId faction{};
        ConquestSession::Item item;
        unsigned vendorQty = 0, ownQty = 0;
        unsigned locked = 0;        // held for a delivery job on top of ownQty
        bool wanted = false;        // the base has posted a job to collect it
        unsigned space = 0;         // fiftieths of a hold space per unit
        bool unlimited = false;     // the vendor makes as many as are asked for
    };
    Category m_category = Commodities;
    // The trade lists show one kind of gear (0: all) in one order (0: by type, 1: best tier first, 2: dearest first).
    int m_filter = 0, m_sort = 0;
    void setCategory(Category category);
    // Pending moves of the trade screen by ware: positive units go to the fleet, negative to the vendor.
    std::map<std::string, int> m_pending;
    // The parts or rockets picked with a slider, by inventory entry; unset means as many as possible.
    std::map<std::size_t, unsigned> m_assign;
    std::optional<std::size_t> m_dragKey;
    glm::vec4 m_dragBounds{0};
    unsigned m_dragMax = 1;
    struct ShipPoint { glm::vec4 bounds; int slot; };
    std::vector<ShipPoint> m_shipPoints;
    std::unordered_map<std::uint8_t, ShipModel> m_models;
    ShipPreview m_preview;
    // The bar shows the crew market, the news of the base and the surroundings, or the pressure heat map.
    int m_barView = 0;
    std::uint32_t m_abandon = 0;    // the job that one more click gives up
    TuningModel* m_tuning = nullptr;

    void drawStation(ConquestSession& session);
    void sidePanel(glm::vec4 bounds, const std::string& title, bool merchant);
    void rectangle(glm::vec4 bounds, glm::vec3 color, float opacity = 1.0f);
    void icon(const ConquestSession::Item& item, glm::vec2 at, float height);
    void background(std::size_t index);
    void text(const std::string& value, glm::vec2 position, float height, glm::vec3 color, float width);
    void button(glm::vec4 bounds, const std::string& label, bool enabled, Action action, Action secondary = {});
    void row(glm::vec4 bounds, bool selected, Action primary);
    void drawMarket(ConquestSession& session);
    std::vector<Ware> wares(const ConquestSession& session) const;
    static std::uint32_t price(const ConquestSession& session, const Ware& ware, bool buy, unsigned count);
    void confirmTrade(ConquestSession& session);
    void slider(glm::vec4 bounds, std::size_t key, unsigned maxValue);
    unsigned amount(std::size_t key, unsigned maxValue) const;
    void drawCrewDetail(ConquestSession& session, const OwnedShip& ship);
    void drawSlotDetail(ConquestSession& session, const OwnedShip& ship);
    void drawArmouryShip(const OwnedShip& ship, glm::vec4 area);
    void drawJobs(ConquestSession& session);
    void drawShipyard(ConquestSession& session);
    void drawHullSheet(std::uint8_t hull, glm::vec4 area);
    void drawArmoury(ConquestSession& session);
    void drawBar(ConquestSession& session);
    void drawTuning(ConquestSession& session);
    void drawNews(ConquestSession& session);
    void drawHeatMap(ConquestSession& session);
    void drawStrainBanner(ConquestSession& session);
    const ShipModel& model(std::uint8_t hull);
    bool fitsItem(const ConquestSession& session, const OwnedShip& ship, int slot,
        const ConquestSession::Item& item) const;
    std::size_t rowCount(const ConquestSession& session) const;
};

}
