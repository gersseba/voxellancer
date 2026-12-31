#pragma once

#include <array>

struct ScenarioMenuEntry {
    int id;
    const char* name;
};

inline constexpr std::array<ScenarioMenuEntry, 5> ScenarioMenuEntries{{
    {2, "Skirmish"},
    {6, "Shield Range"},
    {8, "Large Combat (800 Ships)"},
    {9, "AI Dogfight Comparison"},
    {10, "Weapon Test Range"}
}};
