#pragma once

// Lets the computer that sent the app with nxlink press buttons, take screenshots
// of the app and load a newer build. Only test builds (make DEV_REMOTE=1) have it.
#ifdef DEV_REMOTE
#include <atomic>
#include <cstdint>
#include <string>
namespace inst::dev
{
    extern std::atomic<std::uint64_t> pretendInstalled; // A game to compare the server with, without installing it.
    extern std::atomic<bool> pretendUnsigned; // Every signature is treated as invalid.
    extern std::string pretendVersion; // To be offered an update.
    extern std::atomic<bool> stopBeforeInstall; // Files are opened and read, then treated as failed.
    // Does nothing when the app was not started through nxlink.
    void Start(int argc, char** argv);
    void AttachToUi();
    void Stop();
    // Keeps the latest lines in memory. Never log passwords or server addresses.
    void Log(const char* format, ...) __attribute__((format(printf, 1, 2)));
}
#endif
