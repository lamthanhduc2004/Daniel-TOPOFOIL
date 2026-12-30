#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>
#include "util/ftp_client.hpp"

// Saved list of the installable files below the start folder. It is refreshed
// only when the user asks for it and stays readable while the server is off.
namespace inst::ftp {
    struct LibraryFile {
        std::string path; // Absolute path on the server.
        bool hasSize = false;
        std::uint64_t size = 0;
        std::string modified; // As sent by the server; empty when unknown.
    };

    struct Library {
        std::string host;
        int port = 21;
        std::string username;
        std::string root = "/";
        std::int64_t syncedAt = 0; // Unix time.
        std::vector<LibraryFile> files; // Sorted by path.
    };

    struct LibraryChanges {
        std::size_t added = 0;
        std::size_t removed = 0;
        std::size_t changed = 0;
    };

    class ScanProgress {
    public:
        std::atomic<std::size_t> folders{0};
        std::atomic<std::size_t> files{0};
        std::atomic<int> retry{0}; // Number of the current retry; 0 when healthy.
        void SetFolder(const std::string& path) { std::lock_guard<std::mutex> lock(mutex); folder = path; }
        std::string Folder() const { std::lock_guard<std::mutex> lock(mutex); return folder; }
    private:
        mutable std::mutex mutex;
        std::string folder;
    };

    // True when the list belongs to this server, account and start folder.
    bool LibraryMatches(const Library& library, const Profile& profile);
    LibraryChanges CompareLibraries(const Library& before, const Library& after);
    // Direct children of a folder, sorted. Only folders leading to files exist here.
    std::vector<Entry> ListLibraryFolder(const Library& library, const std::string& path);

    std::string SerializeLibrary(const Library& library);
    // Rejects unknown versions and incomplete files.
    bool ParseLibrary(const std::string& text, Library& library);

    std::string LibraryPath();
    // An interrupted save leaves at least one complete copy to load.
    bool SaveLibrary(const Library& library, const std::string& file = LibraryPath());
    bool LoadLibrary(Library& library, const std::string& file = LibraryPath());

    using FolderLister = std::function<Status(const std::string& path, std::vector<Entry>& entries)>;
    // Calls attempt until it succeeds, fails for good, or the waits run out.
    // attempt receives the retry number, starting at 0.
    Status RetryTransient(const std::vector<int>& waitsMs, const std::function<Status(int retry)>& attempt,
        ScanProgress& progress, const std::atomic<bool>& cancel);
    // Walks every folder below root. Unreadable subfolders are counted and
    // skipped; any other failure ends the scan so that no partial list is used.
    Status ScanFolders(const std::string& root, const FolderLister& lister, std::vector<LibraryFile>& files,
        std::size_t& unreadableFolders, ScanProgress& progress, const std::atomic<bool>& cancel);
    Status SyncLibrary(const Profile& profile, Library& library, std::size_t& unreadableFolders,
        ScanProgress& progress, const std::atomic<bool>& cancel);
}
