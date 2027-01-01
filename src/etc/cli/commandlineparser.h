#pragma once

#include <string>

#include <unordered_map>

#include "benchmark/benchmarkmode.h"


class CommandLineParser {
public:
    CommandLineParser();

    void parse(int argc, char* argv[]);

    bool stereoView() const;
    bool fullScreen() const;
    bool showIntro() const;
    bool mute() const;
    bool serverPreview() const;
    bool multiplayerClient() const;
    bool localSingleplayer() const;
    std::string scenario() const;
    // Address of a multiplayer Conquest lobby to join (host or host:port); empty when not given.
    std::string joinAddress() const;
    BenchmarkMode benchmarkMode() const;
    std::string benchmarkRunId() const;
    std::string benchmarkClientId() const;

private:
    std::unordered_map<std::string, std::string> m_options;

    bool isSet(const std::string& arg) const;
    void checkHelp();

};
