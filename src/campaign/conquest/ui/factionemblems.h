#pragma once

#include <optional>

#include <glm/glm.hpp>
#include <glow/ref_ptr.h>

#include "campaign/conquest/conquestfactions.h"
#include "etc/contextdependant.h"

namespace glow { class Texture; }
class UiPainter;

namespace conquest {

// The pixel-art emblems of the major factions (data/ui/emblems, drawn by tools/faction-emblems.py).
class FactionEmblems : public ContextDependant {
public:
    FactionEmblems();
    ~FactionEmblems();

    // The atlas cell of a faction's emblem; sub factions fly the emblem of their major faction.
    // None for the player and for unowned things.
    static std::optional<glm::ivec2> tile(FactionId faction);
    // Columns and rows of the atlas.
    static glm::ivec2 tiles();

    // Draws the emblem around `center`, `height` of a screen height tall. False if the faction has none.
    bool draw(UiPainter& painter, FactionId faction, glm::vec2 center, float height);

protected:
    void beforeContextDestroy() override;
    void afterContextRebuild() override {}

private:
    glow::ref_ptr<glow::Texture> m_atlas;
};

}
