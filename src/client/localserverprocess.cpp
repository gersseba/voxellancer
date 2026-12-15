#include "localserverprocess.h"

#include <chrono>
#include <thread>

#include <vector>

namespace {
    std::filesystem::path serverExecutablePath(
        const std::filesystem::path& clientExecutable)
    {
        const std::string clientStem = clientExecutable.stem().string();
        const std::string clientPrefix = "voxellancer";
        if (clientStem.compare(0, clientPrefix.size(), clientPrefix) != 0) {
            return {};
        }

        const std::string configurationSuffix =
            clientStem.substr(clientPrefix.size());
        return clientExecutable.parent_path() /
            (clientPrefix + "-server" + configurationSuffix +
                clientExecutable.extension().string());
    }
}

LocalServerProcess::~LocalServerProcess() {
    stop();
}

bool LocalServerProcess::start(
    const std::filesystem::path& clientExecutable,
    std::uint16_t port,
    bool largeCombatBenchmark,
    const std::string& runId,
    bool conquest,
    bool lobby)
{
    if (isRunning()) {
        m_lastError = "A local simulation server is already running.";
        return false;
    }
    if (port == 0) {
        m_lastError = "A local simulation server requires a valid port.";
        return false;
    }

    const std::filesystem::path absoluteClient =
        std::filesystem::absolute(clientExecutable);
    const std::filesystem::path serverExecutable =
        serverExecutablePath(absoluteClient);
    if (serverExecutable.empty() || !std::filesystem::exists(serverExecutable)) {
        m_lastError = "Could not find the matching voxellancer-server executable.";
        return false;
    }

    std::string safeRunId = runId;
    for (char& character : safeRunId) {
        const bool valid =
            (character >= 'a' && character <= 'z') ||
            (character >= 'A' && character <= 'Z') ||
            (character >= '0' && character <= '9') ||
            character == '-' || character == '_';
        if (!valid) character = '_';
    }
    std::vector<std::string> arguments{"--listen-port", std::to_string(port)};
    const auto add = [&arguments](std::initializer_list<const char*> more) {
        for (const char* argument : more) arguments.emplace_back(argument);
    };
    if (largeCombatBenchmark) {
        add({"--scenario", "benchmark", "--target-players", "1", "--ships-per-team", "400",
            "--benchmark-ticks", "1800", "--benchmark-run-id"});
        arguments.push_back(safeRunId);
        add({"--benchmark-client-id", "integrated-client"});
    } else if (conquest) {
        add({"--scenario", "conquest", lobby ? "--lobby" : "--listen"});
    } else {
        add({"--listen", "--scenario", "battle"});
    }
    if (!m_process.start(serverExecutable.string(), arguments)) {
        m_lastError = "Could not start voxellancer-server: " + m_process.lastError();
        return false;
    }
    m_lastError.clear();
    return true;
}

bool LocalServerProcess::isRunning() {
    return m_process.running();
}

bool LocalServerProcess::waitForExit(std::chrono::milliseconds timeout) {
    return m_process.waitForExit(timeout);
}

void LocalServerProcess::stop() {
    m_process.stop();
}

const std::string& LocalServerProcess::lastError() const {
    return m_lastError;
}
