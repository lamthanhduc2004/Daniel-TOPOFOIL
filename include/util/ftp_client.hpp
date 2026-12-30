#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include "util/ftp_listing.hpp"

namespace inst::ftp {
    struct Profile {
        std::string host;
        int port = 21;
        std::string username; // Empty means anonymous.
        std::string password;
        std::string path = "/";
        bool useTls = false;  // Explicit FTPS (AUTH TLS) on the same port.
    };

    struct Status {
        bool ok = false;
        bool canceled = false;
        std::string error;
        bool accessDenied = false; // The folder is missing or not readable.
        bool transient = false;    // Trying again on a new connection may help.
        std::string detail = {};   // Technical reason, for error reports.
    };

    struct RandomAccessReport {
        bool containerRecognized = false;
        std::uint64_t testedOffset = 0;
    };

    // Lists several folders over one connection. Same rules as the calls below;
    // the profile and cancel flag must outlive it.
    class DirectoryLister {
    public:
        DirectoryLister(const Profile& profile, const std::atomic<bool>& cancel);
        ~DirectoryLister();
        Status List(const std::string& path, std::vector<Entry>& entries);
        void AllowSlowReplies();
    private:
        struct State;
        std::unique_ptr<State> state;
    };

    // All calls block and must run off the UI thread. Setting cancel to true
    // aborts the transfer at curl's next progress callback.
    Status ListDirectory(const Profile& profile, const std::string& path, std::vector<Entry>& entries, const std::atomic<bool>& cancel);
    // Succeeds only when exactly size bytes were received.
    Status ReadRange(const Profile& profile, const std::string& path, std::uint64_t offset, std::size_t size,
        std::vector<std::uint8_t>& data, const std::atomic<bool>& cancel);
    // Proves the server honours restart offsets, which direct installs rely on.
    Status TestRandomAccess(const Profile& profile, const std::string& path, std::uint64_t fileSize,
        RandomAccessReport& report, const std::atomic<bool>& cancel);

    // Stored in ftp.json next to config.json. Like the existing Remote
    // passwords, the FTP password is saved as plain text on the SD card.
    Profile LoadProfile();
    bool SaveProfile(const Profile& profile);
}
