#include "childprocess.h"

#include <thread>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif !defined(__EMSCRIPTEN__)
#include <cerrno>
#include <csignal>
#include <cstring>
#include <spawn.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace platform {

ChildProcess::~ChildProcess() {
    stop();
}

#if defined(_WIN32)

namespace {
    std::wstring widen(const std::string& text) {
        if (text.empty()) return {};
        const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
        std::wstring wide(static_cast<std::size_t>(size), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
        return wide;
    }
}

bool ChildProcess::supported() { return true; }

bool ChildProcess::start(const std::string& executable, const std::vector<std::string>& arguments) {
    if (running()) {
        m_lastError = "The process is already running.";
        return false;
    }
    std::wstring commandLine = L"\"" + widen(executable) + L"\"";
    for (const auto& argument : arguments) commandLine += L" \"" + widen(argument) + L"\"";
    STARTUPINFOW startupInfo{};
    startupInfo.cb = sizeof(startupInfo);
    PROCESS_INFORMATION processInfo{};
    const std::wstring program = widen(executable);
    if (!CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
            nullptr, nullptr, &startupInfo, &processInfo)) {
        m_lastError = "Could not start " + executable + " (Windows error " + std::to_string(GetLastError()) + ").";
        return false;
    }
    CloseHandle(processInfo.hThread);
    m_handle = reinterpret_cast<long long>(processInfo.hProcess);
    m_lastError.clear();
    return true;
}

bool ChildProcess::running() {
    if (m_handle == 0) return false;
    DWORD exitCode = 0;
    if (!GetExitCodeProcess(reinterpret_cast<HANDLE>(m_handle), &exitCode)) return false;
    return exitCode == STILL_ACTIVE;
}

void ChildProcess::stop() {
    if (m_handle == 0) return;
    HANDLE handle = reinterpret_cast<HANDLE>(m_handle);
    if (WaitForSingleObject(handle, 0) == WAIT_TIMEOUT) {
        TerminateProcess(handle, 0);
        WaitForSingleObject(handle, 5000);
    }
    CloseHandle(handle);
    m_handle = 0;
}

#elif defined(__EMSCRIPTEN__)

bool ChildProcess::supported() { return false; }

bool ChildProcess::start(const std::string&, const std::vector<std::string>&) {
    m_lastError = "Programs cannot be started in the browser.";
    return false;
}

bool ChildProcess::running() { return false; }
void ChildProcess::stop() {}

#else

bool ChildProcess::supported() { return true; }

bool ChildProcess::start(const std::string& executable, const std::vector<std::string>& arguments) {
    if (running()) {
        m_lastError = "The process is already running.";
        return false;
    }
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(executable.c_str()));
    for (const auto& argument : arguments) argv.push_back(const_cast<char*>(argument.c_str()));
    argv.push_back(nullptr);
    pid_t child = 0;
    const int error = posix_spawn(&child, executable.c_str(), nullptr, nullptr, argv.data(), environ);
    if (error != 0) {
        m_lastError = "Could not start " + executable + ": " + std::strerror(error);
        return false;
    }
    m_handle = child;
    m_lastError.clear();
    return true;
}

bool ChildProcess::running() {
    if (m_handle <= 0) return false;
    int status = 0;
    const pid_t result = waitpid(static_cast<pid_t>(m_handle), &status, WNOHANG);
    if (result == 0 || (result < 0 && errno == EINTR)) return true;
    m_handle = 0;
    return false;
}

void ChildProcess::stop() {
    if (m_handle <= 0) return;
    const pid_t child = static_cast<pid_t>(m_handle);
    if (kill(child, SIGTERM) == 0) {
        for (int attempt = 0; attempt < 100; ++attempt) {
            if (!running()) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        kill(child, SIGKILL);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
    }
    m_handle = 0;
}

#endif

bool ChildProcess::waitForExit(std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (running()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}

}
