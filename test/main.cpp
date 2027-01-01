#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

#include <bandit/bandit.h>

using namespace bandit;

namespace {
    // A hung test must not hang the run: after VL_TEST_TIMEOUT seconds (default 600; 0 turns it off)
    // the process ends with a failure.
    void startWatchdog() {
        long seconds = 600;
        if (const char* value = std::getenv("VL_TEST_TIMEOUT")) seconds = std::atol(value);
        if (seconds <= 0) return;
        std::thread([seconds] {
            std::this_thread::sleep_for(std::chrono::seconds(seconds));
            std::fprintf(stderr, "\nTest run exceeded %ld seconds and was stopped (VL_TEST_TIMEOUT).\n", seconds);
            std::fflush(stderr);
            std::_Exit(3);
        }).detach();
    }
}

int main(int argc, char* argv[]) {
    // Fights without a seed of their own play out the same in every test run.
#ifdef _WIN32
    if (!std::getenv("VL_FIGHT_SEED")) _putenv_s("VL_FIGHT_SEED", "1");
#else
    setenv("VL_FIGHT_SEED", "1", 0);
#endif
    startWatchdog();
    int result = bandit::run(argc, argv);
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    return result;
}
