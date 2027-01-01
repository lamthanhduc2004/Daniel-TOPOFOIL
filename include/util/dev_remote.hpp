#pragma once

// Lets the computer that sent the app with nxlink press buttons, take screenshots
// of the app and load a newer build. Only test builds (make DEV_REMOTE=1) have it.
#ifdef DEV_REMOTE
namespace inst::dev
{
    // Does nothing when the app was not started through nxlink.
    void Start(int argc, char** argv);
    void AttachToUi();
    void Stop();
    // Keeps the latest lines in memory. Never log passwords or server addresses.
    void Log(const char* format, ...) __attribute__((format(printf, 1, 2)));
}
#endif
