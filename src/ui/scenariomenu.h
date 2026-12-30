#pragma once

#include <array>

struct ScenarioMenuEntry {
    int id;
    const char* name;
};

inline constexpr std::array<ScenarioMenuEntry, 5> ScenarioMenuEntries{{
    {2, "Battle"},
    {6, "Shield Showcase"},
    {8, "Large Combat (800 Ships)"},
    {9, "AI Dogfight Comparison"},
    {10, "Weapon Test Range"}
}};
