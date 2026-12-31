#pragma once

#include <cstdint>
#include <chrono>
#include <filesystem>
#include <string>

#include "platform/childprocess.h"

class LocalServerProcess {
public:
    LocalServerProcess() = default;
    ~LocalServerProcess();

    LocalServerProcess(const LocalServerProcess&) = delete;
    LocalServerProcess& operator=(const LocalServerProcess&) = delete;

    bool start(
        const std::filesystem::path& clientExecutable,
        std::uint16_t port,
        bool largeCombatBenchmark = false,
        const std::string& runId = {},
        bool conquest = false,
        bool lobby = false);
    bool isRunning();
    bool waitForExit(std::chrono::milliseconds timeout);
    void stop();
    const std::string& lastError() const;

private:
    platform::ChildProcess m_process;
    std::string m_lastError;
};
