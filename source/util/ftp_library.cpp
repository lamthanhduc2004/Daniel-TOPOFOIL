#include "util/ftp_library.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <memory>
#include <set>
#include <sstream>
#include <thread>
#include <utility>
#include "util/config.hpp"

namespace inst::ftp {
    namespace {
        // Tab-separated lines. Listing names never contain control characters, so
        // names in any encoding are stored unchanged.
        constexpr const char* kHeader = "TOPOFOIL-FTP-LIBRARY\t1";
        constexpr std::size_t kMaxFiles = 50000;
        constexpr std::size_t kMaxFolders = 20000;
        constexpr std::size_t kMaxDepth = 32;

        bool SameHost(const std::string& a, const std::string& b)
        {
            return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
                const auto lower = [](char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + 32) : c; };
                return lower(x) == lower(y);
            });
        }

        template<class T>
        bool ParseNumber(const std::string& text, T& out)
        {
            const auto result = std::from_chars(text.data(), text.data() + text.size(), out);
            return result.ec == std::errc() && result.ptr == text.data() + text.size();
        }

        std::vector<std::string> SplitFields(const std::string& line, std::size_t maxFields)
        {
            std::vector<std::string> fields;
            std::size_t start = 0;
            while (fields.size() + 1 < maxFields) {
                const auto tab = line.find('\t', start);
                if (tab == std::string::npos) break;
                fields.push_back(line.substr(start, tab - start));
                start = tab + 1;
            }
            fields.push_back(line.substr(start));
            return fields;
        }

        bool ByPath(const LibraryFile& a, const LibraryFile& b) { return a.path < b.path; }

        bool IsInside(const std::string& path, const std::string& folder)
        {
            const std::string prefix = folder == "/" ? "/" : folder + "/";
            return path.size() > prefix.size() && path.compare(0, prefix.size(), prefix) == 0;
        }

        struct FileCloser { void operator()(std::FILE* file) const { std::fclose(file); } };
        using File = std::unique_ptr<std::FILE, FileCloser>;

        bool ReadFile(const std::string& path, std::string& text)
        {
            text.clear();
            File file(std::fopen(path.c_str(), "rb"));
            if (!file) return false;
            std::vector<char> buffer(256 * 1024);
            std::size_t count = 0;
            while ((count = std::fread(buffer.data(), 1, buffer.size(), file.get())) > 0) text.append(buffer.data(), count);
            return std::ferror(file.get()) == 0;
        }

        bool WriteFile(const std::string& path, const std::string& text)
        {
            File file(std::fopen(path.c_str(), "wb"));
            if (!file) return false;
            const bool written = std::fwrite(text.data(), 1, text.size(), file.get()) == text.size();
            return (std::fclose(file.release()) == 0) && written;
        }
    }

    bool LibraryMatches(const Library& library, const Profile& profile)
    {
        return !profile.host.empty() && SameHost(library.host, profile.host) && library.port == profile.port &&
            library.username == profile.username && library.root == NormalizePath(profile.path);
    }

    LibraryChanges CompareLibraries(const Library& before, const Library& after)
    {
        LibraryChanges changes;
        auto a = before.files.begin();
        auto b = after.files.begin();
        while (a != before.files.end() || b != after.files.end()) {
            if (b == after.files.end() || (a != before.files.end() && a->path < b->path)) {
                changes.removed++;
                ++a;
            } else if (a == before.files.end() || b->path < a->path) {
                changes.added++;
                ++b;
            } else {
                const bool sizeChanged = a->hasSize && b->hasSize && a->size != b->size;
                const bool dateChanged = !a->modified.empty() && !b->modified.empty() && a->modified != b->modified;
                if (sizeChanged || dateChanged) changes.changed++;
                ++a;
                ++b;
            }
        }
        return changes;
    }

    std::vector<Entry> ListLibraryFolder(const Library& library, const std::string& path)
    {
        const std::string folder = NormalizePath(path);
        const std::size_t nameStart = folder == "/" ? 1 : folder.size() + 1;
        std::set<std::string> folders;
        std::vector<Entry> entries;
        for (const auto& file : library.files) {
            if (!IsInside(file.path, folder)) continue;
            const auto slash = file.path.find('/', nameStart);
            Entry entry;
            entry.name = file.path.substr(nameStart, slash == std::string::npos ? std::string::npos : slash - nameStart);
            if (slash != std::string::npos) {
                if (!folders.insert(entry.name).second) continue;
                entry.isDirectory = true;
            } else {
                entry.hasSize = file.hasSize;
                entry.size = file.size;
                entry.modified = file.modified;
            }
            entries.push_back(std::move(entry));
        }
        SortEntries(entries);
        return entries;
    }

    std::string SerializeLibrary(const Library& library)
    {
        std::ostringstream out;
        out << kHeader << '\n'
            << "host\t" << library.host << '\n'
            << "port\t" << library.port << '\n'
            << "user\t" << library.username << '\n'
            << "root\t" << library.root << '\n'
            << "synced\t" << library.syncedAt << '\n';
        for (const auto& file : library.files) {
            out << "file\t";
            if (file.hasSize) out << file.size;
            out << '\t' << file.modified << '\t' << file.path << '\n';
        }
        out << "end\t" << library.files.size() << '\n';
        return out.str();
    }

    bool ParseLibrary(const std::string& text, Library& library)
    {
        Library parsed;
        bool complete = false;
        bool first = true;
        std::size_t start = 0;
        while (start < text.size()) {
            const auto end = text.find('\n', start);
            if (end == std::string::npos || complete) return false;
            const std::string line = text.substr(start, end - start);
            start = end + 1;
            if (first) {
                if (line != kHeader) return false;
                first = false;
                continue;
            }
            const auto fields = SplitFields(line, line.compare(0, 5, "file\t") == 0 ? 4 : 2);
            if (fields[0] == "file") {
                if (fields.size() != 4 || parsed.files.size() >= kMaxFiles) return false;
                LibraryFile file;
                file.hasSize = !fields[1].empty();
                if (file.hasSize && !ParseNumber(fields[1], file.size)) return false;
                file.modified = fields[2];
                file.path = fields[3];
                if (file.path.empty() || file.path != NormalizePath(file.path)) return false;
                parsed.files.push_back(std::move(file));
                continue;
            }
            if (fields.size() != 2) return false;
            const std::string& value = fields[1];
            if (fields[0] == "host") parsed.host = value;
            else if (fields[0] == "port") { if (!ParseNumber(value, parsed.port)) return false; }
            else if (fields[0] == "user") parsed.username = value;
            else if (fields[0] == "root") parsed.root = NormalizePath(value);
            else if (fields[0] == "synced") { if (!ParseNumber(value, parsed.syncedAt)) return false; }
            else if (fields[0] == "end") {
                std::size_t count = 0;
                if (!ParseNumber(value, count) || count != parsed.files.size()) return false;
                complete = true;
            } else return false;
        }
        if (!complete || parsed.host.empty()) return false;
        std::sort(parsed.files.begin(), parsed.files.end(), ByPath);
        library = std::move(parsed);
        return true;
    }

    std::string LibraryPath() { return inst::config::appDir + "/ftp_library.txt"; }

    bool SaveLibrary(const Library& library, const std::string& file)
    {
        const std::string temporary = file + ".tmp";
        const std::string backup = file + ".bak";
        std::error_code ec;
        if (!WriteFile(temporary, SerializeLibrary(library))) {
            std::filesystem::remove(temporary, ec);
            return false;
        }
        // The SD card file system does not replace an existing file on rename.
        // Loading also checks .tmp and .bak in case the app stops between steps.
        std::filesystem::remove(backup, ec);
        ec.clear();
        const bool hadFile = std::filesystem::exists(file, ec);
        if (hadFile) {
            std::filesystem::rename(file, backup, ec);
            if (ec) return false;
        }
        std::filesystem::rename(temporary, file, ec);
        if (ec) {
            std::error_code restore;
            if (hadFile) std::filesystem::rename(backup, file, restore);
            return false;
        }
        std::filesystem::remove(backup, ec);
        return true;
    }

    bool LoadLibrary(Library& library, const std::string& file)
    {
        std::string text;
        for (const char* suffix : {"", ".tmp", ".bak"})
            if (ReadFile(file + suffix, text) && ParseLibrary(text, library)) return true;
        return false;
    }

    Status RetryTransient(const std::vector<int>& waitsMs, const std::function<Status(int retry)>& attempt,
        ScanProgress& progress, const std::atomic<bool>& cancel)
    {
        for (int retry = 0;; retry++) {
            Status status = attempt(retry);
            if (status.ok || status.canceled || !status.transient || retry >= static_cast<int>(waitsMs.size())) {
                progress.retry = 0;
                return status;
            }
            progress.retry = retry + 1;
            for (int waited = 0; waited < waitsMs[retry]; waited += 100) {
                if (cancel.load()) return {false, true, "Canceled."};
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    }

    Status ScanFolders(const std::string& root, const FolderLister& lister, std::vector<LibraryFile>& files,
        std::size_t& unreadableFolders, ScanProgress& progress, const std::atomic<bool>& cancel)
    {
        struct Folder { std::string path; std::size_t depth; };
        files.clear();
        unreadableFolders = 0;
        std::vector<Folder> pending{{NormalizePath(root), 0}};
        std::size_t scanned = 0;
        while (!pending.empty()) {
            if (cancel.load()) return {false, true, "Canceled."};
            const Folder folder = std::move(pending.back());
            pending.pop_back();

            progress.SetFolder(folder.path);
            std::vector<Entry> entries;
            const Status status = lister(folder.path, entries);
            if (!status.ok) {
                if (!status.accessDenied || folder.depth == 0) return status;
                unreadableFolders++;
                continue;
            }
            if (++scanned > kMaxFolders)
                return {false, false, "The start folder contains too many subfolders. Choose a more specific start folder."};
            for (auto& entry : entries) {
                if (IsHiddenName(entry.name)) continue;
                std::string path = JoinPath(folder.path, entry.name);
                if (entry.isDirectory) {
                    // Links can point back to a parent folder and never end.
                    if (!entry.isSymlink && folder.depth < kMaxDepth) pending.push_back({std::move(path), folder.depth + 1});
                } else if (IsInstallableName(entry.name)) {
                    if (files.size() >= kMaxFiles)
                        return {false, false, "The start folder contains too many files. Choose a more specific start folder."};
                    files.push_back({std::move(path), entry.hasSize, entry.size, std::move(entry.modified)});
                }
            }
            progress.folders = scanned;
            progress.files = files.size();
        }
        std::sort(files.begin(), files.end(), ByPath);
        return {true, false, ""};
    }

    // Host tests link without curl.
#ifndef FTP_LIBRARY_NO_NETWORK
    Status SyncLibrary(const Profile& profile, Library& library, std::size_t& unreadableFolders,
        ScanProgress& progress, const std::atomic<bool>& cancel)
    {
        Library next;
        next.host = profile.host;
        next.port = profile.port;
        next.username = profile.username;
        next.root = NormalizePath(profile.path);
        // The last wait outlasts the time a closed port stays reserved on a server
        // with a small passive port range.
        static const std::vector<int> waits = {2000, 10000, 60000};
        auto lister = std::make_unique<DirectoryLister>(profile, cancel);
        bool connected = false;
        const Status status = ScanFolders(next.root, [&](const std::string& path, std::vector<Entry>& entries) {
            return RetryTransient(connected ? waits : std::vector<int>{}, [&](int retry) {
                if (retry > 0) {
                    lister = std::make_unique<DirectoryLister>(profile, cancel);
                    lister->AllowSlowReplies();
                }
                Status result = lister->List(path, entries);
                if (result.ok && !connected) {
                    connected = true;
                    lister->AllowSlowReplies();
                }
                return result;
            }, progress, cancel);
        }, next.files, unreadableFolders, progress, cancel);
        if (!status.ok) return status;
        next.syncedAt = static_cast<std::int64_t>(std::time(nullptr));
        library = std::move(next);
        return status;
    }
#endif
}
