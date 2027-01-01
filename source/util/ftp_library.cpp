#include "util/ftp_library.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <utility>
#include "util/config.hpp"

namespace inst::ftp {
    namespace {
        // Tab-separated lines. Listing names never contain control characters, so
        // names in any encoding are stored unchanged.
        constexpr const char* kHeader = "TOPOFOIL-FTP-LIBRARY\t2";
        constexpr const char* kOldHeader = "TOPOFOIL-FTP-LIBRARY\t1"; // Without folders.
        constexpr std::int64_t kFullScanSeconds = 7 * 24 * 60 * 60;
        constexpr std::size_t kFewFolders = 200;
        constexpr std::size_t kFewTrees = 20; // Subfolders of the start folder read with one request each.
        constexpr std::size_t kMaxFiles = 100000;
        constexpr std::size_t kMaxFolders = 60000;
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
        bool FolderByPath(const LibraryFolder& a, const LibraryFolder& b) { return a.path < b.path; }

        // Such as the thumbnails that a NAS keeps in "@eaDir".
        [[maybe_unused]] bool IsBelowHidden(const std::string& root, const std::string& path)
        {
            for (std::string part = path; part.size() > root.size(); part = ParentPath(part))
                if (IsHiddenName(BaseName(part))) return true;
            return false;
        }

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

    std::vector<Entry> SearchLibrary(const Library& library, const std::string& query,
        const std::function<std::string(const std::string& path)>& titleOf, std::size_t limit, std::size_t& total)
    {
        const auto lower = [](std::string text) {
            for (char& c : text)
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            return text;
        };
        total = 0;
        std::vector<std::string> words;
        std::istringstream input(lower(query));
        for (std::string word; input >> word;) words.push_back(word);
        std::vector<Entry> found;
        if (words.empty()) return found;
        const std::size_t nameStart = library.root == "/" ? 1 : library.root.size() + 1;
        for (const auto& file : library.files) {
            const std::string name = file.path.substr(std::min(nameStart, file.path.size()));
            const std::string text = lower(name + " " + titleOf(file.path));
            if (!std::all_of(words.begin(), words.end(), [&](const std::string& word) { return text.find(word) != std::string::npos; })) continue;
            if (total++ >= limit) continue;
            Entry entry;
            entry.name = name;
            entry.hasSize = file.hasSize;
            entry.size = file.size;
            entry.modified = file.modified;
            found.push_back(std::move(entry));
        }
        return found;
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
            << "synced\t" << library.syncedAt << '\n'
            << "full\t" << library.fullScanAt << '\n'
            << "recursive\t" << (library.recursive ? 1 : 0) << '\n';
        for (const auto& folder : library.folders)
            out << "dir\t" << (folder.hasSubfolders ? 1 : 0) << '\t' << folder.modified << '\t' << folder.path << '\n';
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
                if (line != kHeader && line != kOldHeader) return false;
                first = false;
                continue;
            }
            const auto fields = SplitFields(line, line.compare(0, 5, "file\t") == 0 || line.compare(0, 4, "dir\t") == 0 ? 4 : 2);
            if (fields[0] == "dir") {
                if (fields.size() != 4 || parsed.folders.size() >= kMaxFolders || fields[3] != NormalizePath(fields[3])) return false;
                parsed.folders.push_back({fields[3], fields[2], fields[1] != "0"});
                continue;
            }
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
            else if (fields[0] == "full") { if (!ParseNumber(value, parsed.fullScanAt)) return false; }
            else if (fields[0] == "recursive") parsed.recursive = value == "1";
            else if (fields[0] == "end") {
                std::size_t count = 0;
                if (!ParseNumber(value, count) || count != parsed.files.size()) return false;
                complete = true;
            } else return false;
        }
        if (!complete || parsed.host.empty()) return false;
        std::sort(parsed.files.begin(), parsed.files.end(), ByPath);
        std::sort(parsed.folders.begin(), parsed.folders.end(), FolderByPath);
        library = std::move(parsed);
        return true;
    }

    std::string LibraryPath() { return inst::config::appDir + "/ftp_library.txt"; }

    std::string UnfinishedLibraryPath() { return inst::config::appDir + "/ftp_library_unfinished.txt"; }

    bool SaveText(const std::string& file, const std::string& text)
    {
        const std::string temporary = file + ".tmp";
        const std::string backup = file + ".bak";
        std::error_code ec;
        if (!WriteFile(temporary, text)) {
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

    bool LoadText(const std::string& file, const std::function<bool(const std::string& text)>& parse)
    {
        std::string text;
        for (const char* suffix : {"", ".tmp", ".bak"})
            if (ReadFile(file + suffix, text) && parse(text)) return true;
        return false;
    }

    bool SaveLibrary(const Library& library, const std::string& file) { return SaveText(file, SerializeLibrary(library)); }

    bool LoadLibrary(Library& library, const std::string& file)
    {
        return LoadText(file, [&](const std::string& text) { return ParseLibrary(text, library); });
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
        std::size_t& unreadableFolders, ScanProgress& progress, const std::atomic<bool>& cancel,
        const std::vector<FolderLister>& helpers, const ScanMemory& memory)
    {
        struct Folder { std::string path; std::size_t depth; std::string modified; };
        files.clear();
        unreadableFolders = 0;
        std::mutex mutex; // Guards everything below and the output parameters.
        std::condition_variable changed;
        std::vector<Folder> pending{{NormalizePath(root), 0, ""}};
        std::size_t scanned = 0;
        std::size_t active = 0;
        bool ended = false;
        Status result{true, false, ""};

        if (memory.folders != nullptr) memory.folders->clear();
        // Adds an unchanged folder without reading it. One with subfolders has to
        // be read, because only that shows whether those have changed.
        const auto reuse = [&](const Folder& folder) {
            if (memory.previous == nullptr || folder.depth == 0 || folder.modified.empty()) return false;
            const auto& known = memory.previous->folders;
            const auto match = std::lower_bound(known.begin(), known.end(), LibraryFolder{folder.path, "", false}, FolderByPath);
            if (match == known.end() || match->path != folder.path || match->hasSubfolders || match->modified != folder.modified) return false;
            const std::string prefix = folder.path + "/";
            const auto& old = memory.previous->files;
            std::vector<LibraryFile> batch;
            for (auto file = std::lower_bound(old.begin(), old.end(), LibraryFile{prefix, false, 0, ""}, ByPath);
                file != old.end() && file->path.compare(0, prefix.size(), prefix) == 0; ++file) batch.push_back(*file);
            if (scanned >= kMaxFolders || files.size() + batch.size() > kMaxFiles) return false;
            scanned++;
            files.insert(files.end(), batch.begin(), batch.end());
            progress.AddFolder(folder.path, batch);
            if (memory.folders != nullptr) memory.folders->push_back(*match);
            return true;
        };

        const auto work = [&](const FolderLister& list, bool isHelper) {
            std::unique_lock<std::mutex> lock(mutex);
            const auto end = [&](const Status& status) {
                if (!ended) result = status;
                ended = true;
                changed.notify_all();
            };
            for (;;) {
                // Helpers wait for the root, so that a wrong password is tried only once.
                changed.wait(lock, [&] {
                    return ended || (pending.empty() ? active == 0 : !isHelper || scanned > 0);
                });
                if (ended || pending.empty()) return;
                if (cancel.load()) return end({false, true, "Canceled."});
                const Folder folder = std::move(pending.back());
                pending.pop_back();
                if (reuse(folder)) {
                    if (pending.empty()) changed.notify_all(); // Others may be waiting for the end.
                    continue;
                }
                active++;
                lock.unlock();

                progress.SetFolder(folder.path);
                std::vector<Entry> entries;
                Status status;
                try {
                    status = list(folder.path, entries);
                } catch (const std::exception& e) {
                    status = {false, false, e.what()};
                }
                lock.lock();
                active--;
                changed.notify_all();
                if (!status.ok) {
                    if (status.canceled) return end(status);
                    if (status.accessDenied && folder.depth > 0) {
                        unreadableFolders++;
                        continue;
                    }
                    if (!isHelper) return end(status);
                    pending.push_back(folder);
                    return;
                }
                if (++scanned > kMaxFolders)
                    return end({false, false, "The start folder contains too many subfolders. Choose a more specific start folder."});
                std::vector<LibraryFile> batch;
                bool hasSubfolders = false;
                for (auto& entry : entries) {
                    if (IsHiddenName(entry.name)) continue;
                    std::string path = JoinPath(folder.path, entry.name);
                    if (entry.isDirectory) {
                        // Links can point back to a parent folder and never end.
                        if (entry.isSymlink) continue;
                        hasSubfolders = true;
                        if (folder.depth < kMaxDepth) pending.push_back({std::move(path), folder.depth + 1, std::move(entry.modified)});
                    } else if (IsInstallableName(entry.name)) {
                        batch.push_back({std::move(path), entry.hasSize, entry.size, std::move(entry.modified)});
                    }
                }
                if (files.size() + batch.size() > kMaxFiles)
                    return end({false, false, "The start folder contains too many files. Choose a more specific start folder."});
                files.insert(files.end(), batch.begin(), batch.end());
                progress.AddFolder(folder.path, batch);
                if (memory.folders != nullptr)
                    memory.folders->push_back({folder.path, IsSettledDate(folder.modified, memory.now) ? folder.modified : "", hasSubfolders});
            }
        };

        std::vector<std::thread> threads;
        for (const auto& helper : helpers) {
            try {
                threads.emplace_back(work, std::cref(helper), true);
            } catch (const std::exception&) {
                break; // Slower, but complete without it.
            }
        }
        work(lister, false);
        for (auto& thread : threads) thread.join();
        std::sort(files.begin(), files.end(), ByPath);
        if (memory.folders != nullptr) std::sort(memory.folders->begin(), memory.folders->end(), FolderByPath);
        return result;
    }

    // Host tests link without curl.
#ifndef FTP_LIBRARY_NO_NETWORK
    Status SyncLibrary(const Profile& profile, Library& library, std::size_t& unreadableFolders,
        ScanProgress& progress, const std::atomic<bool>& cancel, const Library* previous, ScanCache& cache)
    {
        const std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
        bool useList = cache.atOnce;
        if (previous != nullptr) {
            const std::size_t unchanged = static_cast<std::size_t>(std::count_if(previous->folders.begin(), previous->folders.end(),
                [](const LibraryFolder& folder) { return !folder.hasSubfolders && !folder.modified.empty(); }));
            const bool due = now < previous->fullScanAt || now - previous->fullScanAt > kFullScanSeconds;
            // One request for everything beats reading many folders.
            const bool fasterAtOnce = !cache.resuming && previous->recursive && previous->folders.size() - unchanged > kFewFolders;
            if (!LibraryMatches(*previous, profile) || unchanged == 0 || due || fasterAtOnce) previous = nullptr;
            else useList = useList || std::any_of(previous->folders.begin(), previous->folders.end(),
                [](const LibraryFolder& folder) { return folder.modified.rfind("L:", 0) == 0; });
        }

        Library next;
        next.host = profile.host;
        next.port = profile.port;
        next.username = profile.username;
        next.root = NormalizePath(profile.path);
        next.fullScanAt = previous != nullptr ? previous->fullScanAt : now;
        next.recursive = cache.atOnce || (previous != nullptr && previous->recursive);
        // The last wait outlasts the time a closed port stays reserved on a server
        // with a small passive port range.
        static const std::vector<int> waits = {2000, 10000, 60000};
        // The dates of one scan must all have the same format.
        const auto connect = [&] {
            auto created = std::make_unique<DirectoryLister>(profile, cancel);
            if (useList) created->UseList();
            return created;
        };
        auto lister = connect();
        bool connected = false;
        // One helper: the console has three socket sessions, and one stays free
        // for browsing while the scan runs.
        std::unique_ptr<DirectoryLister> second;
        const FolderLister helper = [&](const std::string& path, std::vector<Entry>& entries) -> Status {
            if (cache.Get(path, entries)) return {true, false, ""};
            const bool first = second == nullptr;
            if (first) second = connect();
            const Status result = second->List(path, entries);
            if (first && result.ok) second->AllowSlowReplies();
            if (result.ok) cache.Put(path, entries);
            return result;
        };
        const auto installable = [](const std::string& folder, const std::vector<Entry>& entries) {
            std::vector<LibraryFile> batch;
            for (const auto& entry : entries)
                if (!entry.isDirectory && !IsHiddenName(entry.name) && IsInstallableName(entry.name))
                    batch.push_back({JoinPath(folder, entry.name), entry.hasSize, entry.size, entry.modified});
            return batch;
        };
        // Asks for all folders below some folders, each in a single reply. Many
        // small requests are slow, and some networks block them after a while.
        const auto readTrees = [&](const std::vector<std::string>& roots) {
            std::size_t total = 0;
            progress.atOnce = true;
            for (const auto& root : roots) {
                if (cancel.load()) break;
                progress.SetFolder(root);
                std::vector<std::string> received;
                const bool usable = lister->ListTree(root, [&](TreeFolder&& folder) {
                    if (IsBelowHidden(next.root, folder.path)) return;
                    // Searchable at once, although the tree is still arriving.
                    progress.AddFolder(folder.path, installable(folder.path, folder.entries));
                    received.push_back(folder.path);
                    cache.Put(folder.path, std::move(folder.entries));
                });
                if (!usable) {
                    for (const auto& folder : received) cache.Remove(folder);
                    break; // Not supported: read folder by folder.
                }
                // Nothing is reported for a folder without subfolders; it is read later.
                total += received.size();
            }
            progress.atOnce = false;
            // After an interruption it is asked again.
            cache.askedAtOnce = !cancel.load();
            if (total == 0) return false;
            next.recursive = true;
            cache.atOnce = true;
            useList = true;
            lister->UseList();
            return true;
        };
        const Status status = ScanFolders(next.root, [&](const std::string& path, std::vector<Entry>& entries) -> Status {
            const bool ask = path == next.root && (previous == nullptr || cache.resuming) && !cache.askedAtOnce;
            const auto subfolders = [&] {
                std::vector<std::string> paths;
                for (const auto& entry : entries)
                    if (entry.isDirectory && !entry.isSymlink && !IsHiddenName(entry.name)) paths.push_back(JoinPath(path, entry.name));
                return paths;
            };
            // Listing a large start folder can take minutes, so what browsing has
            // read is used again. With many subfolders one request for everything
            // is worth it, which includes the start folder.
            if (cache.Get(path, entries)) {
                if (!ask) return {true, false, ""};
                const auto folders = subfolders();
                if (folders.size() <= kFewTrees) {
                    progress.AddFolder(path, installable(path, entries));
                    if (!folders.empty()) {
                        lister->AllowSlowReplies();
                        readTrees(folders);
                    }
                    return {true, false, ""};
                }
            }
            return RetryTransient(connected || cache.askedAtOnce ? waits : std::vector<int>{}, [&](int retry) {
                if (retry > 0) {
                    lister = connect();
                    lister->AllowSlowReplies();
                }
                Status result = lister->List(path, entries);
                if (result.ok && !connected) {
                    connected = true;
                    lister->AllowSlowReplies();
                    if (ask) {
                        const auto folders = subfolders();
                        if (!folders.empty() && folders.size() <= kFewTrees) {
                            progress.AddFolder(path, installable(path, entries));
                            readTrees(folders);
                        }
                        else if (!folders.empty() && readTrees({path}) && !cache.Get(path, entries)) result = lister->List(path, entries);
                    }
                }
                if (result.ok) cache.Put(path, entries);
                return result;
            }, progress, cancel);
        }, next.files, unreadableFolders, progress, cancel, {helper}, {previous, &next.folders, now});
        next.syncedAt = static_cast<std::int64_t>(std::time(nullptr));
        library = std::move(next);
        return status;
    }
#endif
}
