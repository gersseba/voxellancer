#pragma once

#include <fstream>
#include <map>
#include <string>
#include <vector>

class Game;
class GamePlay;

/**
 * Debug harness that drives the real client from a script, inert unless VL_SCRIPT is set.
 * Commands (one per line, # comments): conquest, wait <s>, key <NAME>, click <x> <y> [right],
 * clicknode <NAME> (a conquest map node, wherever it orbits now), waitfleet <docking|any> <s> (picks a
 * map fleet other than the player's), hoverfleet / clickfleet (the picked fleet, wherever it is now), expect <field> <value>, shot <name>, dump, quit. Frames and the log go to VL_SHOT_DIR
 * (default /tmp/vlshots). See tools/conquest-ui-test.sh.
 */
class UiScript {
public:
    static UiScript* fromEnvironment();

    // Call once per frame after drawing and before the buffer swap.
    void step(Game& game);
    bool finished() const { return m_finished; }
    int failures() const { return m_failures; }

private:
    std::vector<std::string> m_lines;
    std::size_t m_next = 0;
    double m_resumeAt = 0;
    std::string m_dir;
    std::ofstream m_log;
    bool m_finished = false;
    int m_failures = 0;
    bool m_started = false;
    int m_warmupFrames = 0;
    std::string m_waitFleet;
    double m_waitUntil = 0;
    unsigned m_fleet = 0;

    std::map<std::string, std::string> state(Game& game) const;
    void run(Game& game, const std::string& line);
    static void click(GamePlay& gamePlay, float x, float y, bool right);
    bool findFleet(Game& game, bool docking);
    bool fleetPoint(Game& game, float& x, float& y) const;
    void capture(const std::string& name);
};
