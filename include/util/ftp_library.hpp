#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>
#include "util/ftp_client.hpp"

// Saved list of the installable files below the start folder. It is refreshed
// in the background and stays readable while the server is off.
namespace inst::ftp {
    struct LibraryFile {
        std::string path; // Absolute path on the server.
        bool hasSize = false;
        std::uint64_t size = 0;
        std::string modified; // As sent by the server; empty when unknown.
    };

    // Allows later scans to skip folders that have not changed.
    struct LibraryFolder {
        std::string path;
        std::string modified; // Empty when the date cannot be relied on.
        bool hasSubfolders = false;
    };

    struct Library {
        std::string host;
        int port = 21;
        std::string username;
        std::string root = "/";
        std::int64_t syncedAt = 0; // Unix time.
        std::vector<LibraryFile> files; // Sorted by path.
        std::vector<LibraryFolder> folders; // Sorted by path.
        std::int64_t fullScanAt = 0; // When every folder was last read.
        bool recursive = false;      // The server can send all folders at once.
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
        std::atomic<bool> atOnce{false}; // The server is sending all folders in one reply.
        std::atomic<int> retry{0}; // Number of the current retry; 0 when healthy.
        void SetFolder(const std::string& path) { std::lock_guard<std::mutex> lock(mutex); folder = path; }
        std::string Folder() const { std::lock_guard<std::mutex> lock(mutex); return folder; }
        // Files found so far, so that they can be searched before the scan ends.
        // A folder that is reported again is not counted twice.
        void AddFolder(const std::string& path, const std::vector<LibraryFile>& batch)
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (!reported.insert(path).second) return;
            found.insert(found.end(), batch.begin(), batch.end());
            folders = reported.size();
            files = found.size();
        }
        std::vector<LibraryFile> Found() const { std::lock_guard<std::mutex> lock(mutex); return found; }
    private:
        mutable std::mutex mutex;
        std::string folder;
        std::vector<LibraryFile> found;
        std::set<std::string> reported;
    };

    // Folders that were read since the app was started. Shared by browsing and
    // scanning, so that a scan can be stopped and continued.
    class ScanCache {
    public:
        bool Get(const std::string& path, std::vector<Entry>& entries) const
        {
            std::lock_guard<std::mutex> lock(mutex);
            const auto found = folders.find(path);
            if (found == folders.end()) return false;
            entries = found->second;
            return true;
        }
        void Put(const std::string& path, std::vector<Entry> entries) { std::lock_guard<std::mutex> lock(mutex); folders[path] = std::move(entries); }
        void Remove(const std::string& path) { std::lock_guard<std::mutex> lock(mutex); folders.erase(path); }
        // Only used by the scan.
        bool askedAtOnce = false; // Whether "LIST -R" has been tried to the end.
        bool atOnce = false;      // Whether it worked.
        bool resuming = false;    // The previous list is from a scan that did not end.
    private:
        mutable std::mutex mutex;
        std::map<std::string, std::vector<Entry>> folders;
    };

    // True when the list belongs to this server, account and start folder.
    bool LibraryMatches(const Library& library, const Profile& profile);
    LibraryChanges CompareLibraries(const Library& before, const Library& after);
    // Direct children of a folder, sorted. Only folders leading to files exist here.
    std::vector<Entry> ListLibraryFolder(const Library& library, const std::string& path);
    // Files whose path below the root or title contains every word of the query,
    // ignoring ASCII case. Entry names are paths relative to the root; total also
    // counts the matches beyond the limit.
    std::vector<Entry> SearchLibrary(const Library& library, const std::string& query,
        const std::function<std::string(const std::string& path)>& titleOf, std::size_t limit, std::size_t& total);

    std::string SerializeLibrary(const Library& library);
    // Rejects unknown versions and incomplete files.
    bool ParseLibrary(const std::string& text, Library& library);

    // An interrupted save leaves at least one complete copy to load.
    bool SaveText(const std::string& file, const std::string& text);
    // Tries the copies until parse accepts one.
    bool LoadText(const std::string& file, const std::function<bool(const std::string& text)>& parse);

    std::string LibraryPath();
    std::string UnfinishedLibraryPath(); // What an interrupted first scan has read.
    bool SaveLibrary(const Library& library, const std::string& file = LibraryPath());
    bool LoadLibrary(Library& library, const std::string& file = LibraryPath());

    using FolderLister = std::function<Status(const std::string& path, std::vector<Entry>& entries)>;
    // Calls attempt until it succeeds, fails for good, or the waits run out.
    // attempt receives the retry number, starting at 0.
    Status RetryTransient(const std::vector<int>& waitsMs, const std::function<Status(int retry)>& attempt,
        ScanProgress& progress, const std::atomic<bool>& cancel);
    // What is known from the last scan, and what the next one can make use of.
    struct ScanMemory {
        const Library* previous = nullptr;
        std::vector<LibraryFolder>* folders = nullptr; // Receives all folders that were read.
        std::int64_t now = 0;
    };
    // Walks every folder below root. Unreadable subfolders are counted and
    // skipped; any other failure ends the scan so that no partial list is used.
    // Each helper runs on a thread of its own once the root has been listed. A
    // helper that fails only hands its folder back, because servers may limit the
    // number of connections.
    Status ScanFolders(const std::string& root, const FolderLister& lister, std::vector<LibraryFile>& files,
        std::size_t& unreadableFolders, ScanProgress& progress, const std::atomic<bool>& cancel,
        const std::vector<FolderLister>& helpers = {}, const ScanMemory& memory = {});
    // After a failure or cancellation the list holds what was read until then.
    // With a previous list, folders whose date is unchanged are not read again,
    // except once a week: not every file system keeps these dates up to date.
    Status SyncLibrary(const Profile& profile, Library& library, std::size_t& unreadableFolders,
        ScanProgress& progress, const std::atomic<bool>& cancel, const Library* previous, ScanCache& cache);
}
