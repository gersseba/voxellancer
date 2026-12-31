#pragma once

#include <chrono>
#include <string>
#include <vector>

namespace platform {

// A program started from this one: the single place that knows how each operating system spawns, polls and
// stops a process. Game code only says what to run. Where processes cannot be started (the browser),
// start() fails with an error and nothing else is ever running.
class ChildProcess {
public:
    ChildProcess() = default;
    ~ChildProcess();
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    static bool supported();

    // Runs `executable` with `arguments` (the program name itself is not part of them); no console window.
    bool start(const std::string& executable, const std::vector<std::string>& arguments);
    bool running();
    // True when the process ended on its own within the time.
    bool waitForExit(std::chrono::milliseconds timeout);
    // Asks the process to end and kills it if it does not.
    void stop();
    const std::string& lastError() const { return m_lastError; }

private:
    long long m_handle = 0;
    std::string m_lastError;
};

}
