#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <sstream>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <glm/glm.hpp>

#include "factions/factionmatrix.h"
#include "ai/character.h"
#include "benchmark/benchmarkmode.h"
#include "benchmark/benchmarkprofiler.h"
#include "property/propertydirectory.h"
#include "property/propertymanager.h"
#include "resource/worldobjectbuilder.h"
#include "campaign/conquest/conquestbalance.h"
#include "campaign/conquest/conquesthost.h"
#include "campaign/conquest/remotecombat.h"
#include "world/basescenario.h"
#include "campaign/conquest/conquestloadout.h"
#include "combat/shipbuilder.h"
#include "campaign/conquest/conquestcombatscenario.h"
#include "scenarios/largecombatscenario.h"
#include "scenarios/aiduelscenario.h"
#include "scenarios/aimatchscenario.h"
#include "server/tcpserver.h"
#include "simulation/simulationsession.h"
#include "utils/simulationtickrunner.h"
#include "utils/filesystem.h"
#include "world/god.h"
#include "world/world.h"
#include "worldobject/ship.h"
#include "worldobject/worldobjectinfo.h"
#include "settings/settingsstore.h"
#include "property/property.h"

namespace {
    using Clock = std::chrono::steady_clock;

    struct ServerOptions {
        int shipsPerTeam = BenchmarkShipsPerTeam;
        bool shipsPerTeamSpecified = false;
        int squadSize = 0;
        bool squadSizeSpecified = false;
        bool listen = false;
        bool lobby = false;
        std::size_t targetPlayers = 0;
        std::size_t benchmarkTicks = 0;
        std::uint16_t port = 27800;
        std::string scenario = "battle";
        std::string runId;
        std::string clientId;
        std::size_t duel = 0;
        std::string teamA, teamB, tacticA = "independent", tacticB = "independent";
        std::uint64_t seeds = 50, firstSeed = 1, jobs = 0;
        bool matchSpecified = false;
    };

    std::uint64_t parseUnsigned(const std::string& value, const char* option) {
        std::size_t parsedLength = 0;
        const unsigned long long parsed = std::stoull(value, &parsedLength);
        if (parsedLength != value.size()) {
            throw std::invalid_argument(std::string("Invalid value for ") + option + ".");
        }
        return static_cast<std::uint64_t>(parsed);
    }

    ServerOptions parseOptions(int argc, char* argv[]) {
        ServerOptions options;
        bool scenarioSpecified = false;
        for (int i = 1; i < argc; ++i) {
            const std::string argument(argv[i]);
            if (argument == "--help") {
                std::cout << "Usage: voxellancer-server [--scenario battle|benchmark|conquest|conquest-balance|ai-comparison|ai-duel [--duel index]|ai-match] "
                    << "[--listen] [--lobby (conquest multiplayer)] [--listen-port port] [--target-players count] "
                    << "[--ships-per-team count] [--benchmark-ticks count] "
                    << "[--squad-size count] "
                    << "[--benchmark-run-id id] "
                    << "[--team-a hull[:behavior|:rank][*count],... --team-b ... --tactic-a name --tactic-b name --seeds count "
                    << "--first-seed n --jobs processes (ai-match)]\n";
                std::exit(0);
            }
            if (argument == "--listen") {
                options.listen = true;
                continue;
            }
            if (argument == "--lobby") {
                options.lobby = true;
                continue;
            }
            if (i + 1 >= argc) {
                throw std::invalid_argument("Missing value for " + argument + ".");
            }

            const std::string value(argv[++i]);
            if (argument == "--listen-port") {
                const std::uint64_t parsed = parseUnsigned(value, "--listen-port");
                if (parsed == 0 || parsed > 65535) {
                    throw std::invalid_argument(
                        "--listen-port must be between 1 and 65535.");
                }
                options.port = static_cast<std::uint16_t>(parsed);
                options.listen = true;
            } else if (argument == "--ships-per-team") {
                const std::uint64_t parsed = parseUnsigned(value, "--ships-per-team");
                if (parsed == 0 || parsed > BenchmarkShipsPerTeam) {
                    throw std::invalid_argument(
                        "--ships-per-team must be between 1 and 400.");
                }
                options.shipsPerTeam = static_cast<int>(parsed);
                options.shipsPerTeamSpecified = true;
            } else if (argument == "--squad-size") {
                const std::uint64_t parsed = parseUnsigned(value, "--squad-size");
                if (parsed == 0 || parsed > BenchmarkShipsPerTeam) {
                    throw std::invalid_argument(
                        "--squad-size must be between 1 and 400.");
                }
                options.squadSize = static_cast<int>(parsed);
                options.squadSizeSpecified = true;
            } else if (argument == "--scenario") {
                if (value != "benchmark" && value != "battle" &&
                    value != "ai-comparison" && value != "ai-duel" && value != "ai-match" && value != "conquest" &&
                    value != "conquest-balance") {
                    throw std::invalid_argument(
                        "--scenario must be benchmark, battle, conquest, conquest-balance, ai-comparison, ai-duel or ai-match.");
                }
                options.scenario = value;
                scenarioSpecified = true;
            } else if (argument == "--target-players") {
                const std::uint64_t parsed =
                    parseUnsigned(value, "--target-players");
                if (parsed < 1 || parsed > 16) {
                    throw std::invalid_argument(
                        "--target-players must be between 1 and 16.");
                }
                options.targetPlayers = static_cast<std::size_t>(parsed);
                options.listen = true;
            } else if (argument == "--benchmark-ticks") {
                const std::uint64_t parsed =
                    parseUnsigned(value, "--benchmark-ticks");
                if (parsed == 0 || parsed > 10000000) {
                    throw std::invalid_argument(
                        "--benchmark-ticks must be between 1 and 10000000.");
                }
                options.benchmarkTicks = static_cast<std::size_t>(parsed);
            } else if (argument == "--duel") {
                const std::uint64_t parsed = parseUnsigned(value, "--duel");
                if (parsed >= AiDuelScenario::DuelCount) {
                    throw std::invalid_argument("--duel must be below " + std::to_string(AiDuelScenario::DuelCount) + ".");
                }
                options.duel = static_cast<std::size_t>(parsed);
            } else if (argument == "--tactic-a" || argument == "--tactic-b") {
                AiMatch::parseTactic(value);
                (argument == "--tactic-a" ? options.tacticA : options.tacticB) = value;
                options.matchSpecified = true;
            } else if (argument == "--team-a" || argument == "--team-b") {
                (argument == "--team-a" ? options.teamA : options.teamB) = value;
                options.matchSpecified = true;
            } else if (argument == "--seeds" || argument == "--first-seed" || argument == "--jobs") {
                const std::uint64_t parsed = parseUnsigned(value, argument.c_str());
                if (argument != "--first-seed" && (parsed == 0 || parsed > 10000))
                    throw std::invalid_argument(argument + " must be between 1 and 10000.");
                (argument == "--seeds" ? options.seeds : argument == "--jobs" ? options.jobs : options.firstSeed) = parsed;
                options.matchSpecified = true;
            } else if (argument == "--benchmark-run-id") {
                options.runId = value;
            } else if (argument == "--benchmark-client-id") {
                options.clientId = value;
            } else {
                throw std::invalid_argument("Unknown option: " + argument);
            }
        }

        if (options.targetPlayers != 0 && !scenarioSpecified) {
            options.scenario = "battle";
        }
        if (options.scenario == "benchmark" &&
            options.targetPlayers != 0 &&
            !options.shipsPerTeamSpecified) {
            options.shipsPerTeam = BenchmarkShipsPerTeam;
        }
        if (options.benchmarkTicks != 0 &&
            (options.scenario != "benchmark" || options.targetPlayers == 0)) {
            throw std::invalid_argument(
                "--benchmark-ticks requires --scenario benchmark and --target-players.");
        }
        if (options.squadSizeSpecified && options.scenario != "benchmark") {
            throw std::invalid_argument(
                "--squad-size requires --scenario benchmark.");
        }
        if (options.squadSize > options.shipsPerTeam) {
            throw std::invalid_argument(
                "--squad-size cannot exceed --ships-per-team.");
        }
        const bool standaloneAi = options.scenario == "ai-comparison" || options.scenario == "ai-duel" ||
            options.scenario == "ai-match";
        if ((options.scenario == "ai-match") != options.matchSpecified ||
            (options.matchSpecified && (options.teamA.empty() || options.teamB.empty()))) {
            throw std::invalid_argument(
                "--scenario ai-match needs --team-a and --team-b, and only it takes the match options.");
        }
        if (standaloneAi && (options.listen || options.targetPlayers || options.shipsPerTeamSpecified)) {
            throw std::invalid_argument(
                "The AI comparison is a standalone experiment; omit networking and team-size options.");
        }
        if (!options.listen && !standaloneAi && options.scenario != "conquest-balance") {
            throw std::invalid_argument(
                "The server requires --listen, --listen-port, or --target-players.");
        }
        return options;
    }

    std::string safeRunId(std::string value) {
        for (char& character : value) {
            const bool valid =
                (character >= 'a' && character <= 'z') ||
                (character >= 'A' && character <= 'Z') ||
                (character >= '0' && character <= '9') ||
                character == '-' || character == '_';
            if (!valid) {
                character = '_';
            }
        }
        return value.empty() ? std::string("run") : value;
    }

    std::string newRunId() {
        return std::to_string(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
    }

    double percentile(std::vector<double> samples, double fraction) {
        if (samples.empty()) {
            return 0.0;
        }
        std::sort(samples.begin(), samples.end());
        const std::size_t index = static_cast<std::size_t>(
            std::ceil(fraction * static_cast<double>(samples.size()))) - 1;
        return samples[std::min(index, samples.size() - 1)];
    }

    void writeSummary(
        std::ostream& output,
        const std::vector<double>& samples)
    {
        const double total = std::accumulate(samples.begin(), samples.end(), 0.0);
        output << "{\"samples\":" << samples.size()
            << ",\"avg_ms\":"
            << (samples.empty() ? 0.0 : total / static_cast<double>(samples.size()))
            << ",\"p50_ms\":" << percentile(samples, 0.50)
            << ",\"p95_ms\":" << percentile(samples, 0.95)
            << ",\"p99_ms\":" << percentile(samples, 0.99)
            << ",\"max_ms\":"
            << (samples.empty() ? 0.0
                : *std::max_element(samples.begin(), samples.end()))
            << '}';
    }

    void loadSimulationData() {
        PropertyManager::instance()->load("data/config.ini");
        const SettingsStore settings(std::filesystem::path(FileSystem::userConfigDir()) / "settings.ini");
        const auto& gameplay = settings.group("gameplay");
        const auto shape = gameplay.find("shieldShape");
        if (shape != gameplay.end())
            Property<std::string>("gameplay.shieldShape","SPHERE").set(shape->second);
        PropertyManager::instance()->load("data/voxels.ini", "voxels");
        PropertyDirectory("data/worldobjects").read();
        PropertyDirectory("data/equipment/engines").read();
        PropertyDirectory("data/equipment/shields").read();
        PropertyDirectory("data/equipment/weapons").read();
        PropertyDirectory("data/equipment/projectiles").read();
    }

    Ship* newPlayerShip(World& world, const std::string& name, const glm::vec3& position) {
        return combat::buildShip(
            world, conquest::stockLoadout("swift"), name, position).release();
    }

    std::vector<voxellancer::protocol::EntityId> addPlayerShips(
        World& world,
        Ship* firstPlayer,
        std::size_t playerCount,
        float playerY)
    {
        std::vector<Ship*> ships{firstPlayer};
        for (std::size_t index = 1; index < playerCount; ++index) {
            Ship* ship = newPlayerShip(world, "player" + std::to_string(index + 1),
                glm::vec3(static_cast<float>(index) * 80.0f, playerY, 10.0f));
            world.god().scheduleSpawn(ship);
            ships.push_back(ship);
        }
        world.god().spawn();

        std::vector<voxellancer::protocol::EntityId> actors;
        actors.reserve(ships.size());
        for (Ship* ship : ships) {
            ship->character()->setFaction(world.factionMatrix().playerFaction());
            const auto actor = world.entityId(ship);
            if (!actor) {
                throw std::runtime_error(
                    "Could not create an entity ID for a multiplayer player.");
            }
            ship->transform().setPosition(glm::vec3(
                static_cast<float>(actors.size()) * 80.0f, playerY, 10.0f));
            actors.push_back(*actor);
        }
        return actors;
    }

    void runLargeCombatBenchmark(
        TcpServer& server,
        SimulationSession& session,
        World& world,
        std::size_t tickCount,
        const std::string& runId,
        int squadSize,
        const std::string& firstClientId)
    {
        server.poll();
        if (server.clientCount() == 0 || !server.worldStarted()) {
            throw std::runtime_error(
                "Large-combat benchmark requires all target clients before measurement.");
        }

        const std::vector<TcpServer::ClientStatistics> clientsAtStart =
            server.clientStatistics();
        BenchmarkProfiler& profiler = BenchmarkProfiler::instance();
        profiler.beginRun(tickCount);
        std::vector<double> simulationMs;
        std::vector<double> networkPollMs;
        std::vector<double> loopMs;
        simulationMs.reserve(tickCount);
        networkPollMs.reserve(tickCount);
        loopMs.reserve(tickCount);
        std::uint64_t missedDeadlines = 0;
        const auto tickDuration = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(1.0 / SimulationTickRunner::TickRate));
        const double tickBudgetMs =
            1000.0 / static_cast<double>(SimulationTickRunner::TickRate);

        for (std::size_t tick = 0; tick < tickCount; ++tick) {
            const auto tickStart = Clock::now();
            profiler.beginFrame(tick);
            const auto simulationStart = Clock::now();
            const std::uint32_t ticksRun =
                session.advance(SimulationTickRunner::TickDurationSeconds);
            const double simulationDuration = std::chrono::duration<double, std::milli>(
                Clock::now() - simulationStart).count();
            profiler.addCpuTime(BenchmarkMetric::ServerSimulation, simulationDuration);
            if (ticksRun != 1) {
                profiler.endFrame();
                profiler.endRun();
                throw std::runtime_error(
                    "Large-combat server did not advance exactly one simulation interval.");
            }

            const auto pollStart = Clock::now();
            server.poll();
            const double pollDuration = std::chrono::duration<double, std::milli>(
                Clock::now() - pollStart).count();
            const double loopDuration = std::chrono::duration<double, std::milli>(
                Clock::now() - tickStart).count();
            profiler.endFrame();
            simulationMs.push_back(simulationDuration);
            networkPollMs.push_back(pollDuration);
            loopMs.push_back(loopDuration);
            if (loopDuration > tickBudgetMs) {
                ++missedDeadlines;
            }
            if (server.clientCount() != clientsAtStart.size()) {
                profiler.endRun();
                throw std::runtime_error(
                    "A client disconnected during the large-combat benchmark.");
            }
            std::this_thread::sleep_until(tickStart + tickDuration);
        }
        profiler.endRun();

        const std::vector<TcpServer::ClientStatistics> clientsAtEnd =
            server.clientStatistics();
        if (clientsAtEnd.size() != clientsAtStart.size()) {
            throw std::runtime_error(
                "A client disconnected before the large-combat report was written.");
        }
        const auto clientDrainDeadline = Clock::now() + std::chrono::seconds(2);
        while (server.clientCount() == clientsAtEnd.size() &&
            Clock::now() < clientDrainDeadline) {
            server.poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }

        const std::filesystem::path outputDirectory("benchmark-results");
        const std::filesystem::path outputPath = outputDirectory /
            ("large-combat-" + safeRunId(runId) + "-server.json");
        std::error_code directoryError;
        std::filesystem::create_directories(outputDirectory, directoryError);
        if (directoryError) {
            throw std::runtime_error(
                "Could not create benchmark result directory: " +
                directoryError.message());
        }
        std::ofstream result(outputPath);
        if (!result) {
            throw std::runtime_error(
                "Could not open benchmark result file: " + outputPath.string());
        }

        result << std::fixed << std::setprecision(4)
            << "{\n"
            << "  \"run_id\": \"" << safeRunId(runId) << "\",\n"
            << "  \"role\": \"server\",\n"
            << "  \"scenario\": \"large-combat\",\n"
            << "  \"target_players\": " << clientsAtStart.size() << ",\n"
            << "  \"target_simulation_intervals\": " << tickCount << ",\n"
            << "  \"measured_simulation_intervals\": " << session.tickIndex() << ",\n"
            << "  \"world_entities\": " << world.worldObjects().size() << ",\n"
            << "  \"ships\": " << world.ships().size() << ",\n"
            << "  \"squad_size\": " << squadSize << ",\n"
            << "  \"missed_simulation_deadlines\": " << missedDeadlines << ",\n"
            << "  \"simulation_tick_ms\": ";
        writeSummary(result, simulationMs);
        result << ",\n  \"network_poll_ms\": ";
        writeSummary(result, networkPollMs);
        result << ",\n  \"server_loop_ms\": ";
        writeSummary(result, loopMs);
        result << ",\n  \"timing_profile\": ";
        writeBenchmarkProfile(result, profiler.samples());
        result << ",\n  \"clients\": [";
        for (std::size_t index = 0; index < clientsAtEnd.size(); ++index) {
            const auto& start = clientsAtStart[index];
            const auto& end = clientsAtEnd[index];
            const std::string clientId = index == 0 && !firstClientId.empty()
                ? safeRunId(firstClientId)
                : "client-" + std::to_string(index + 1);
            result << (index == 0 ? "" : ",")
                << "{\"client_id\":\"" << clientId
                << "\",\"actor_index\":" << end.actor.index
                << ",\"actor_generation\":" << end.actor.generation
                << ",\"visible_entities\":" << end.visibleEntityCount
                << ",\"bytes_sent_at_start\":" << start.bytesSent
                << ",\"bytes_sent_at_end\":" << end.bytesSent
                << ",\"bytes_sent_during_measurement\":"
                << (end.bytesSent - start.bytesSent) << '}';
        }
        result << "],\n  \"time_series_ms\": {\n"
            << "    \"simulation_tick\": [";
        for (std::size_t i = 0; i < simulationMs.size(); ++i) {
            result << (i == 0 ? "" : ", ") << simulationMs[i];
        }
        result << "],\n    \"network_poll\": [";
        for (std::size_t i = 0; i < networkPollMs.size(); ++i) {
            result << (i == 0 ? "" : ", ") << networkPollMs[i];
        }
        result << "],\n    \"server_loop\": [";
        for (std::size_t i = 0; i < loopMs.size(); ++i) {
            result << (i == 0 ? "" : ", ") << loopMs[i];
        }
        result << "]\n  }\n}\n";
        result.close();
        if (!result) {
            throw std::runtime_error(
                "Could not finish writing benchmark result file: " +
                outputPath.string());
        }

        std::cout << "Large-combat server benchmark complete: "
            << tickCount << " simulation intervals, "
            << missedDeadlines << " missed deadlines.\n"
            << "Results: " << outputPath.string() << '\n';
    }

    void runServer(TcpServer& server, SimulationSession& session) {
        auto previous = Clock::now();
        auto nextNetworkStatistics = previous + std::chrono::seconds(1);
        while (true) {
            const auto now = Clock::now();
            const double elapsed =
                std::chrono::duration<double>(now - previous).count();
            previous = now;
            session.advance(elapsed);
            server.poll();
            if (now >= nextNetworkStatistics) {
                std::cout << "{\"network_clients\":[";
                const auto statistics = server.clientStatistics();
                for (std::size_t index = 0; index < statistics.size(); ++index) {
                    if (index != 0) {
                        std::cout << ',';
                    }
                    const auto& client = statistics[index];
                    std::cout << "{\"actor_index\":" << client.actor.index
                        << ",\"actor_generation\":" << client.actor.generation
                        << ",\"cumulative_bytes_sent\":" << client.bytesSent
                        << ",\"visible_entities\":" << client.visibleEntityCount
                        << '}';
                }
                std::cout << "]}" << std::endl;
                nextNetworkStatistics = now + std::chrono::seconds(1);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
}

// A conquest game has no combat world of its own: it serves one player's campaign map and
// ends with that player, or when nobody joins at all.
int runConquest(std::uint16_t port, bool lobby, const char* executable) {
    constexpr auto JoinTimeout = std::chrono::seconds(120);
    // The campaign is kept in conquest.sav (delete it for a new one); VL_CONQUEST_SAVE=off or another
    // path changes that.
    std::string savePath = "conquest.sav";
    if (const char* configured = std::getenv("VL_CONQUEST_SAVE")) savePath = std::string(configured) == "off" ? "" : configured;
    conquest::ConquestHost host(static_cast<std::uint32_t>(std::time(nullptr)), port, savePath, lobby);
    // VL_COMBAT_PROCESSES=on runs every fight in a process of its own.
    if (const char* processes = std::getenv("VL_COMBAT_PROCESSES"); processes && std::string(processes) == "on") host.setCombatProcess(executable);
    std::cout << "Conquest " << (lobby ? "lobby listening on all interfaces, port " : "listening on 127.0.0.1:") << host.port() << std::endl;
    const auto started = Clock::now();
    auto last = Clock::now();
    while (!host.playerLeft() && (host.playerConnected() || Clock::now() - started < JoinTimeout)) {
        const auto now = Clock::now();
        host.update(std::chrono::duration<float>(now - last).count());
        last = now;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return 0;
}

// Headless balance check of the conquest world: VL_BALANCE_SEEDS worlds (default 8) are run for
// VL_BALANCE_HOURS game hours (default 4) and the pace of their events is printed.
#ifdef _WIN32
#define VL_POPEN _popen
#define VL_PCLOSE _pclose
#else
#define VL_POPEN popen
#define VL_PCLOSE pclose
#endif

// One duel in this process, until its result is final.
int runAiDuel(World& world, std::size_t index) {
    AiDuelScenario duel(world, index);
    duel.load();
    while (!duel.resolved())
        world.update(static_cast<float>(SimulationTickRunner::TickDurationSeconds));
    return 0;
}

// The AI comparison: every duel is a combat instance of its own, a child process running `--scenario ai-duel`.
int runAiComparison(const char* executable) {
    std::cout << "AI_COMPARISON START pairs=" << AiDuelScenario::DuelCount
        << " seconds=" << AiDuelScenario::DurationSeconds
        << " ship=bolt groups=4 skill_levels=0,0.5,1 mirrored=1"
        << " shots=gun_volleys hits=volleys_touching_designated_opponent" << std::endl;
    std::vector<FILE*> pipes;
    for (std::size_t index = 0; index < AiDuelScenario::DuelCount; ++index) {
        const std::string command = "\"" + std::string(executable) + "\" --scenario ai-duel --duel " +
            std::to_string(index) + " 2>/dev/null";
        FILE* pipe = VL_POPEN(command.c_str(), "r");
        if (!pipe) throw std::runtime_error("Could not start AI duel " + std::to_string(index+1) + ".");
        pipes.push_back(pipe);
    }
    struct Row { std::map<std::string,std::string> fields; std::string line; };
    std::vector<Row> rows(pipes.size());
    for (std::size_t index = 0; index < pipes.size(); ++index) {
        std::string output;
        char buffer[512];
        while (std::fgets(buffer, sizeof(buffer), pipes[index])) output += buffer;
        const int status = VL_PCLOSE(pipes[index]);
        const std::string prefix = "AI_COMPARISON pair=";
        const auto begin = output.find(prefix);
        if (status != 0 || begin == std::string::npos)
            throw std::runtime_error("AI duel " + std::to_string(index+1) + " did not report a result.");
        rows[index].line = output.substr(begin, output.find('\n', begin)-begin);
        std::istringstream tokens(rows[index].line);
        std::string token;
        while (tokens >> token) {
            const auto equals = token.find('=');
            if (equals != std::string::npos) rows[index].fields[token.substr(0, equals)] = token.substr(equals+1);
        }
        std::cout << rows[index].line << std::endl;
    }
    const std::vector<std::string> results{"A_WIN", "B_WIN", "MUTUAL_LOSS", "TIMEOUT"};
    std::array<int,4> total{};
    std::uint64_t ticks = 0;
    for (int experiment = 0; experiment < 4; ++experiment) {
        const auto name = AiDuelScenario::experimentName(static_cast<AiDuelScenario::Experiment>(experiment));
        std::array<int,4> group{};
        std::array<std::uint64_t,4> fire{};
        int pairs = 0;
        for (const auto& row : rows) {
            if (row.fields.at("experiment") != name) continue;
            ++pairs;
            const auto result = std::find(results.begin(), results.end(), row.fields.at("result"));
            if (result != results.end()) ++group[static_cast<std::size_t>(result-results.begin())];
            fire[0] += std::stoull(row.fields.at("shots_a"));
            fire[1] += std::stoull(row.fields.at("hits_a"));
            fire[2] += std::stoull(row.fields.at("shots_b"));
            fire[3] += std::stoull(row.fields.at("hits_b"));
            ticks = std::max<std::uint64_t>(ticks, std::stoull(row.fields.at("ticks")));
        }
        for (std::size_t i = 0; i < total.size(); ++i) total[i] += group[i];
        std::cout << "AI_COMPARISON GROUP experiment=" << name << " pairs=" << pairs
            << " a_wins=" << group[0] << " b_wins=" << group[1]
            << " mutual_losses=" << group[2] << " timeouts=" << group[3]
            << " shots_a=" << fire[0] << " hits_a=" << fire[1]
            << " shots_b=" << fire[2] << " hits_b=" << fire[3] << std::endl;
    }
    std::cout << "AI_COMPARISON FINAL a_wins=" << total[0] << " b_wins=" << total[1]
        << " mutual_losses=" << total[2] << " timeouts=" << total[3] << " ticks=" << ticks << std::endl;
    return 0;
}

// Two AI teams over many seeds, each seed played from both sides. The fights are split over child processes.
int runAiMatch(const ServerOptions& options, const char* executable) {
    AiMatch match;
    match.teams = {AiMatch::parseTeam(options.teamA), AiMatch::parseTeam(options.teamB)};
    match.tactics = {AiMatch::parseTactic(options.tacticA), AiMatch::parseTactic(options.tacticB)};
    if (options.jobs == 1) {
        for (std::uint64_t seed = options.firstSeed; seed < options.firstSeed + options.seeds; ++seed)
            for (const bool swapped : {false, true}) {
                const auto result = match.play(seed, swapped);
                std::cout << "AI_MATCH " << seed << ' ' << swapped << ' ' << static_cast<int>(result.winner) << ' '
                    << result.ticks;
                for (int team = 0; team < 2; ++team) {
                    const auto& flight = result.flight[team];
                    std::cout << ' ' << result.alive[team] << ' ' << result.hull[team] << ' ' << result.closeCalls[team]
                        << ' ' << flight.range << ' ' << flight.speed << ' ' << flight.nose << ' ' << flight.closing
                        << ' ' << flight.leaving;
                }
                for (const auto count : result.defeats) std::cout << ' ' << count;
                std::cout << std::endl;
            }
        return 0;
    }
    std::array<unsigned, DefeatCauseCount> defeats{};
    const std::uint64_t jobs = std::min<std::uint64_t>(options.seeds,
        options.jobs ? options.jobs : std::max(1u, std::thread::hardware_concurrency() / 2));
    std::vector<FILE*> pipes;
    for (std::uint64_t job = 0; job < jobs; ++job) {
        const auto begin = options.seeds * job / jobs, end = options.seeds * (job + 1) / jobs;
        const std::string command = "\"" + std::string(executable) + "\" --scenario ai-match --jobs 1 --team-a \"" +
            options.teamA + "\" --team-b \"" + options.teamB + "\" --tactic-a " + options.tacticA + " --tactic-b " +
            options.tacticB + " --first-seed " +
            std::to_string(options.firstSeed + begin) + " --seeds " + std::to_string(end - begin) + " 2>/dev/null";
        FILE* pipe = VL_POPEN(command.c_str(), "r");
        if (!pipe) throw std::runtime_error("Could not start an AI match process.");
        pipes.push_back(pipe);
    }
    std::uint64_t fights = 0, ticks = 0, wins[3]{}, closeCalls[2]{};
    double alive[2]{}, hull[2]{}, flight[2][5]{};
    bool failed = false;
    for (FILE* pipe : pipes) {
        char buffer[512];
        while (std::fgets(buffer, sizeof(buffer), pipe)) {
            std::istringstream line(buffer);
            std::string tag;
            std::uint64_t seed = 0, length = 0;
            int swapped = 0, winner = 0;
            if (!(line >> tag >> seed >> swapped >> winner >> length) || tag != "AI_MATCH" || winner < 0 || winner > 2) continue;
            std::cout << buffer;
            ++fights;
            ++wins[winner];
            ticks += length;
            for (int team = 0; team < 2; ++team) {
                double ships = 0, left = 0;
                std::uint64_t calls = 0;
                line >> ships >> left >> calls;
                for (double& value : flight[team]) {
                    double part = 0;
                    line >> part;
                    value += part;
                }
                alive[team] += ships;
                hull[team] += left;
                closeCalls[team] += calls;
            }
            for (auto& total : defeats) {
                unsigned count = 0;
                line >> count;
                total += count;
            }
        }
        failed = VL_PCLOSE(pipe) != 0 || failed;
    }
    if (failed || fights != options.seeds * 2) throw std::runtime_error("An AI match process did not finish its fights.");
    const double n = static_cast<double>(fights);
    std::cout << "AI_MATCH FINAL a=" << options.teamA << " b=" << options.teamB << " fights=" << fights
        << " a_wins=" << wins[0] << " b_wins=" << wins[1] << " undecided=" << wins[2]
        << " seconds=" << ticks / n * SimulationTickRunner::TickDurationSeconds
        << " alive_a=" << alive[0] / n << " alive_b=" << alive[1] / n
        << " hull_a=" << hull[0] / n << " hull_b=" << hull[1] / n
        << " close_calls_a=" << closeCalls[0] / n << " close_calls_b=" << closeCalls[1] / n << std::endl;
    for (int team = 0; team < 2; ++team)
        std::cout << "AI_MATCH FLIGHT " << "ab"[team] << " range=" << flight[team][0] / n << " speed=" << flight[team][1] / n
            << " nose_on=" << flight[team][2] / n << " closing=" << flight[team][3] / n << " leaving=" << flight[team][4] / n
            << std::endl;
    std::cout << "AI_MATCH DEFEATS";
    for (std::size_t cause = 1; cause < DefeatCauseCount; ++cause)
        std::cout << ' ' << DefeatCauseNames[cause] << '=' << defeats[cause];
    std::cout << std::endl;
    return 0;
}

int runConquestBalance() {
    const auto read = [](const char* name, double fallback) {
        const char* value = std::getenv(name);
        return value ? std::atof(value) : fallback;
    };
    if (std::getenv("VL_BALANCE_PROGRESSION")) {
        std::cout << conquest::formatProgression(static_cast<unsigned>(read("VL_BALANCE_HOURS", 10)));
        return 0;
    }
    const auto seeds = static_cast<unsigned>(read("VL_BALANCE_SEEDS", 8));
    const float hours = static_cast<float>(read("VL_BALANCE_HOURS", 4));
    std::vector<conquest::BalanceReport> reports;
    for (unsigned seed = 1; seed <= seeds; ++seed) reports.push_back(conquest::simulateConquest(seed, hours));
    std::cout << conquest::formatBalance(reports, hours);
    return 0;
}

int main(int argc, char* argv[]) {
    try {
        if (argc == 3 && std::string(argv[1]) == "--combat-instance") {
            loadSimulationData();
            return conquest::runCombatInstance(static_cast<std::uint16_t>(std::stoul(argv[2])));
        }
        const ServerOptions options = parseOptions(argc, argv);
        const std::string runId = safeRunId(
            options.runId.empty() ? newRunId() : options.runId);
        loadSimulationData();
        std::srand(LargeCombatScenario::SimulationRandomSeed);
        if (options.scenario == "conquest") return runConquest(options.port, options.lobby, argv[0]);
        if (options.scenario == "conquest-balance") return runConquestBalance();

        if (options.scenario == "ai-match") return runAiMatch(options, argv[0]);
        if (options.scenario == "ai-comparison") return runAiComparison(argv[0]);
        World* world = World::instance(World::Mode::Server);
        world->setShieldShape(Property<std::string>("gameplay.shieldShape","SPHERE").get());
        if (options.scenario == "ai-duel") return runAiDuel(*world, options.duel);
        SimulationSession session(*world);
        std::unique_ptr<BaseScenario> scenario;
        std::optional<voxellancer::protocol::EntityId> preferredActor;
        std::unique_ptr<TcpServer> server;
        const float interestRadius = options.scenario == "benchmark" ? 1500.0f : 650.0f;

        if (options.targetPlayers != 0) {
            server = std::make_unique<TcpServer>(
                *world,
                session,
                options.port,
                interestRadius,
                std::nullopt,
                options.targetPlayers);
            std::cout << "Listening on 127.0.0.1:" << server->port() << std::endl;
            const auto lobbyDeadline = Clock::now() + std::chrono::seconds(90);
            while (server->clientCount() < options.targetPlayers) {
                server->poll();
                if (options.benchmarkTicks != 0 && Clock::now() >= lobbyDeadline) {
                    throw std::runtime_error(
                        "Timed out waiting for all large-combat benchmark clients.");
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }

        if (options.scenario == "battle") {
            auto battle = std::make_unique<ConquestCombatScenario>(*world, ConquestCombatScenario::skirmish());
            battle->load();
            preferredActor = world->entityId(battle->playerShip());
            if (!preferredActor) {
                throw std::runtime_error(
                    "Could not create the battle's player actor.");
            }
            Ship* battlePlayer = battle->playerShip();
            scenario = std::move(battle);
            if (options.targetPlayers != 0) {
                const auto actors = addPlayerShips(
                    *world,
                    battlePlayer,
                    options.targetPlayers,
                    0.0f);
                server->startWorldForPlayers(actors);
            }
        } else {
            scenario = std::make_unique<LargeCombatScenario>(
                *world, options.shipsPerTeam, options.squadSize);
            scenario->load();
            if (options.targetPlayers != 0) {
                Ship* firstPlayer = newPlayerShip(*world, "player1", glm::vec3(0.0f));
                world->god().scheduleSpawn(firstPlayer);
                const auto actors = addPlayerShips(
                    *world,
                    firstPlayer,
                    options.targetPlayers,
                    700.0f);
                server->startWorldForPlayers(actors);
            }
        }

        if (server == nullptr) {
            server = std::make_unique<TcpServer>(
                *world,
                session,
                options.port,
                interestRadius,
                preferredActor);
            std::cout << "Listening on 127.0.0.1:" << server->port() << std::endl;
        }

        if (options.benchmarkTicks != 0) {
            runLargeCombatBenchmark(
                *server,
                session,
                *world,
                options.benchmarkTicks,
                runId,
                options.squadSize,
                options.clientId);
            return 0;
        }
        runServer(*server, session);
    } catch (const std::exception& exception) {
        std::cerr << "voxellancer-server: " << exception.what() << '\n';
        return 1;
    }
}
