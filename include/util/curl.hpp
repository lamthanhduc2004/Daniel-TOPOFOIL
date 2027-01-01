#pragma once
#include <string>
#include <cstdint>
#include <functional>

namespace inst::curl {
    // Use these instead of curl's own functions. On the Switch, curl opens sessions
    // of the system's ssl service. The launcher keeps its process when another app
    // is started, so sessions that are not closed add up until ssl crashes (2011-0102).
    bool Start();
    void Stop();
#ifdef DEV_REMOTE
    extern bool leakOnStop; // Leaves the sessions open once, to see that the test notices.
#endif

    using DownloadProgressCallback = std::function<void(std::uint64_t downloaded, std::uint64_t total)>;
    const std::string& getDefaultUserAgent();
    const std::string& getDownloadUserAgent();
    const std::string& getUserAgent();
    bool downloadFile(const std::string ourUrl, const char *pagefilename, long timeout = 5000, bool writeProgress = false);
    bool downloadFileWithProgress(const std::string ourUrl, const char *pagefilename, long timeout, const DownloadProgressCallback& progressCb);
    bool downloadFileRangeWithProgress(const std::string ourUrl, const char *pagefilename, std::uint64_t start, std::uint64_t endInclusive, long timeout, const DownloadProgressCallback& progressCb = {});
    bool downloadFileRangeToOffsetWithProgress(const std::string ourUrl, const char *pagefilename, std::uint64_t fileOffset, std::uint64_t start, std::uint64_t endInclusive, long timeout, const DownloadProgressCallback& progressCb = {});
    bool downloadFileWithAuth(const std::string ourUrl, const char *pagefilename, const std::string& user, const std::string& pass, long timeout = 5000);
    bool downloadImageWithAuth(const std::string ourUrl, const char *pagefilename, const std::string& user, const std::string& pass, long timeout = 5000);
    std::string downloadToBuffer (const std::string ourUrl, int firstRange = -1, int secondRange = -1, long timeout = 5000);
}
