#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "util/ftp_listing.hpp"

namespace inst::ftp {
    struct LibraryFile;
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
        // Asks for all folders at once and reports those that were received
        // completely, which are none when the server does not support it. False
        // when the answer made no sense and nothing of it should be used.
        bool ListTree(const std::string& root, const std::function<void(TreeFolder&&)>& onFolder);
        // Plain LIST from now on: its dates differ from those of MLSD.
        void UseList();
        void AllowSlowReplies();
    private:
        struct State;
        std::unique_ptr<State> state;
    };

    // Receives downloaded bytes in order. Returning false stops the transfer.
    using Sink = std::function<bool(const std::uint8_t* data, std::size_t size)>;

    struct StreamControl {
        std::vector<int> waitsMs; // Pauses before automatic retries.
        std::function<bool()> canceled;
        std::function<void(int retry)> onRetry;
        // Asked once the automatic retries are used up; true starts them again.
        std::function<bool(const Status& status)> confirmRetry;
    };

    // Reads parts of one file and resumes after connection losses. Use from one
    // thread at a time.
    class RangeReader {
    public:
        RangeReader(const Profile& profile, const std::string& path, const StreamControl& control);
        ~RangeReader();
        // Continues with another file on the same connection, without a new login.
        void Open(const std::string& path);
        Status Stream(std::uint64_t offset, std::uint64_t size, const Sink& sink);
        Status Read(std::uint64_t offset, void* buffer, std::size_t size);
    private:
        struct State;
        std::unique_ptr<State> state;
    };

    // Every file below a folder. Fails when one of its folders could not be read,
    // because a missing file would go unnoticed.
    Status ListAllFiles(const Profile& profile, const std::string& root, std::vector<LibraryFile>& files, const std::atomic<bool>& cancel);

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
