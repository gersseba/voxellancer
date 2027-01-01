#include "factionemblems.h"

#include <algorithm>
#include <iterator>

#include <GL/glew.h>
#include <glow/Texture.h>

#include "ui/uipainter.h"

namespace conquest {

namespace {
    constexpr int Columns = 3, Rows = 3;
    // Reading order of the atlas, the same as ORDER in tools/faction-emblems.py.
    constexpr FactionId Cells[]{
        faction::Federation, faction::Alliance, faction::Union,
        faction::Kingdom, faction::TradeFederation, faction::BountyHunters,
        faction::Rogues, faction::Syndicate, faction::Ashen};
}

FactionEmblems::FactionEmblems() = default;
FactionEmblems::~FactionEmblems() = default;

std::optional<glm::ivec2> FactionEmblems::tile(FactionId faction) {
    const auto found = std::find(std::begin(Cells), std::end(Cells), majorFaction(faction));
    if (found == std::end(Cells)) return std::nullopt;
    const int cell = static_cast<int>(found - std::begin(Cells));
    return glm::ivec2(cell % Columns, cell / Columns);
}

glm::ivec2 FactionEmblems::tiles() { return {Columns, Rows}; }

bool FactionEmblems::draw(UiPainter& painter, FactionId faction, glm::vec2 center, float height) {
    const auto cell = tile(faction);
    if (!cell) return false;
    if (!m_atlas) {
        m_atlas = UiPainter::loadIcons("data/ui/emblems/emblems.dds");
        // The map draws them far below 64 px, where picking single pixels would lose the outlines.
        m_atlas->generateMipmap();
        m_atlas->setParameter(GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    }
    const float width = height / painter.aspect();
    painter.tile(*m_atlas, {center.x - width * 0.5f, center.y - height * 0.5f, width, height}, *cell, tiles());
    return true;
}

void FactionEmblems::beforeContextDestroy() { m_atlas = nullptr; }

}
