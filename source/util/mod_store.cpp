#include "util/mod_store.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <sys/stat.h>
#include <unistd.h>

namespace inst::mods {
    namespace fs = std::filesystem;

    namespace {
        constexpr const char* kHeader = "TOPOFOIL-MOD\t1";

        // The card does not tell capitals apart.
        std::string Key(std::string text)
        {
            for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return text;
        }

        bool Exists(const std::string& path)
        {
            std::error_code error;
            return fs::is_regular_file(path, error);
        }

        void Delete(const std::string& path)
        {
            if (std::remove(path.c_str()) != 0 && Exists(path)) throw std::runtime_error("Could not delete " + path);
        }

        std::string OneLine(std::string text)
        {
            for (char& c : text) if (static_cast<unsigned char>(c) < 32) c = ' ';
            return text;
        }

        // False when it is missing or was not written to the end.
        bool Read(const std::string& path, Package& package)
        {
            std::ifstream in(path, std::ios::binary);
            std::string line;
            if (!in || !std::getline(in, line) || line != kHeader) return false;
            while (std::getline(in, line)) {
                if (line == "end") return true;
                const auto tab = line.find('\t');
                if (tab == std::string::npos) return false;
                const std::string kind = line.substr(0, tab), value = line.substr(tab + 1);
                try {
                    if (kind == "state") package.state = value == "installing" ? Package::State::Installing : value == "removing" ? Package::State::Removing : Package::State::Done;
                    else if (kind == "name") package.name = value;
                    else if (kind == "source") package.source = value;
                    else if (kind == "replace") package.replace = value == "1";
                    else if (kind == "time") package.installedAt = std::stoll(value);
                    else if (kind == "title") package.titles.push_back(std::stoull(value, nullptr, 16));
                    else if (kind == "saved") package.saved.push_back(value);
                    else if (kind == "file") {
                        const auto next = value.find('\t');
                        if (next == std::string::npos) return false;
                        package.files.push_back({value.substr(next + 1), std::stoull(value.substr(0, next))});
                    }
                } catch (const std::exception&) {
                    return false;
                }
            }
            return false;
        }

        // "atmosphere/contents/<title>/", or nothing.
        std::string TitleFolder(const std::string& target)
        {
            const std::string start = "atmosphere/contents/";
            if (Key(target.substr(0, start.size())) != start) return "";
            const auto end = target.find('/', start.size());
            return end == std::string::npos ? "" : target.substr(0, end + 1);
        }

        // Folders and files that change the game. Cheats and flags are not among them.
        constexpr const char* kGameFolders[] = {"romfs", "exefs", "manual_html"};
        constexpr const char* kGameFiles[] = {"exefs.nsp"};
        // Atmosphere writes it each time a game with a romfs folder starts.
        constexpr const char* kGenerated = "romfs_metadata.bin";

        bool ChangesGame(const std::string& target)
        {
            const std::string title = TitleFolder(target);
            if (title.empty()) return false;
            const std::string rest = Key(target.substr(title.size()));
            for (const char* name : kGameFolders) if (rest.rfind(std::string(name) + "/", 0) == 0) return true;
            for (const char* name : kGameFiles) if (rest == name) return true;
            return false;
        }

        void ListFiles(const std::string& path, const std::string& target, std::vector<std::string>& files)
        {
            std::error_code error;
            std::vector<std::string> folders;
            for (fs::directory_iterator it(path, error), end; !error && it != end; it.increment(error)) {
                const std::string name = it->path().filename().string();
                std::error_code unknown;
                if (it->is_directory(unknown)) folders.push_back(name);
                else files.push_back(target + "/" + name);
            }
            if (error && error != std::errc::no_such_file_or_directory) throw std::runtime_error("Could not read " + path);
            for (const auto& name : folders) ListFiles(path + "/" + name, target + "/" + name, files);
        }
    }

    namespace {
        // std::filesystem::remove_all leaves the folders behind on the Switch.
        void DeleteTree(const std::string& path)
        {
            std::vector<std::string> folders, files;
            {
                std::error_code error;
                for (fs::directory_iterator it(path, error), end; !error && it != end; it.increment(error)) {
                    std::error_code unknown;
                    (it->is_directory(unknown) ? folders : files).push_back(path + "/" + it->path().filename().string());
                }
            }
            for (const auto& file : files) std::remove(file.c_str());
            for (const auto& folder : folders) DeleteTree(folder);
            ::rmdir(path.c_str());
        }
    }

    Store::Store(std::string cardPath, std::string folderPath) : card(std::move(cardPath)), folder(std::move(folderPath)) {}

    std::string Store::recordPath(int number) const
    {
        char name[32];
        std::snprintf(name, sizeof(name), "/%05d.txt", number);
        return this->folder + name;
    }

    std::string Store::savedPath(int number, const std::string& target) const
    {
        return this->folder + "/" + std::to_string(number) + "/" + target;
    }

    std::string Store::IncomingPath(const std::string& target) const { return this->folder + "/incoming/" + target; }

    void Store::ClearIncoming()
    {
        DeleteTree(this->folder + "/incoming");
        this->lastParent.clear();
    }

    void Store::MakeParent(const std::string& path)
    {
        const std::string parent = path.substr(0, path.rfind('/'));
        if (parent == this->lastParent) return;
        for (auto slash = path.find('/', this->card.size() + 1); slash != std::string::npos; slash = path.find('/', slash + 1))
            ::mkdir(path.substr(0, slash).c_str()
#ifndef _WIN32
                , 0777
#endif
            );
        std::error_code error;
        if (!fs::is_directory(parent, error)) throw std::runtime_error("Could not create the folder " + parent);
        this->lastParent = parent;
    }

    void Store::move(const std::string& from, const std::string& to)
    {
        this->MakeParent(to);
        Delete(to);
        if (std::rename(from.c_str(), to.c_str()) != 0) throw std::runtime_error("Could not move a file to " + to);
    }

    void Store::write(const Package& package)
    {
        const std::string path = this->recordPath(package.number), fresh = path + ".new";
        this->MakeParent(path);
        {
            std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
            out << kHeader << "\nstate\t" << (package.state == Package::State::Installing ? "installing" : package.state == Package::State::Removing ? "removing" : "done")
                << "\nname\t" << OneLine(package.name) << "\nsource\t" << OneLine(package.source) << "\ntime\t" << package.installedAt << "\nreplace\t" << (package.replace ? 1 : 0) << '\n';
            out << std::hex;
            for (const auto title : package.titles) out << "title\t" << title << '\n';
            out << std::dec;
            for (const auto& file : package.files) out << "file\t" << file.size << '\t' << file.target << '\n';
            for (const auto& target : package.saved) out << "saved\t" << target << '\n';
            out << "end\n";
            out.close();
            if (!out) throw std::runtime_error("Could not write to the SD card. It may be full.");
        }
        // Load uses the new record when this is interrupted.
        Delete(path);
        if (std::rename(fresh.c_str(), path.c_str()) != 0) throw std::runtime_error("Could not save " + path);
    }

    void Store::Load()
    {
        this->packages.clear();
        std::set<int> numbers;
        std::error_code error;
        for (fs::directory_iterator it(this->folder, error), end; !error && it != end; it.increment(error)) {
            const std::string name = it->path().filename().string();
            if (name.size() >= 9 && name.compare(5, 4, ".txt") == 0 && std::all_of(name.begin(), name.begin() + 5, [](unsigned char c) { return std::isdigit(c) != 0; }))
                numbers.insert(std::stoi(name.substr(0, 5)));
        }
        for (const int number : numbers) {
            Package package;
            const std::string path = this->recordPath(number);
            if (!Read(path, package)) {
                package = {};
                if (!Read(path + ".new", package)) continue; // Not used, and not deleted either.
            }
            package.number = number;
            this->packages.push_back(std::move(package));
        }
        std::vector<int> removing;
        for (auto& package : this->packages) {
            if (package.state == Package::State::Installing) this->finishInstall(package, {});
            else if (package.state == Package::State::Removing) removing.push_back(package.number);
        }
        for (const int number : removing) this->finishRemove(number, {});
    }

    const Package* Store::Find(const std::string& source) const
    {
        for (const auto& package : this->packages) if (package.source == source) return &package;
        return nullptr;
    }

    std::vector<std::string> Store::ExistingFiles(const std::vector<File>& files) const
    {
        std::vector<std::string> existing;
        std::set<std::string> titles;
        for (const auto& file : files) {
            if (ChangesGame(file.target)) {
                const std::string title = TitleFolder(file.target);
                if (!titles.insert(Key(title)).second) continue;
                for (const char* name : kGameFolders) ListFiles(this->card + "/" + title + name, title + name, existing);
                for (const char* name : kGameFiles) if (Exists(this->livePath(title + name))) existing.push_back(title + name);
            } else if (Exists(this->livePath(file.target))) existing.push_back(file.target);
        }
        return existing;
    }

    void Store::Install(Package package, const Progress& progress)
    {
        // Nothing has been moved yet when a download is incomplete.
        for (const auto& file : package.files) {
            std::error_code error;
            if (fs::file_size(this->IncomingPath(file.target), error) != file.size || error) throw std::runtime_error("The downloaded file is incomplete: " + file.target);
        }
        if (const auto* earlier = this->Find(package.source)) this->Remove(earlier->number, {});
        std::unordered_set<std::string> targets;
        for (const auto& file : package.files) targets.insert(Key(file.target));
        package.saved.clear();
        for (auto& target : this->ExistingFiles(package.files))
            if (package.replace || targets.count(Key(target)) != 0) package.saved.push_back(std::move(target));
        package.number = this->packages.empty() ? 1 : this->packages.back().number + 1;
        package.state = Package::State::Installing;
        // Left over from a record that could not be read.
        std::error_code unknown;
        while (fs::exists(this->folder + "/" + std::to_string(package.number), unknown) || fs::exists(this->recordPath(package.number), unknown)) package.number++;
        this->write(package);
        this->packages.push_back(std::move(package));
        this->finishInstall(this->packages.back(), progress);
    }

    // Can be repeated after an interruption at any point.
    void Store::finishInstall(Package& package, const Progress& progress)
    {
        const std::size_t total = package.saved.size() + package.files.size();
        std::size_t done = 0;
        for (const auto& target : package.saved) {
            const std::string kept = this->savedPath(package.number, target);
            // When it is there, the file in use may already be the new one.
            if (!Exists(kept) && Exists(this->livePath(target))) this->move(this->livePath(target), kept);
            if (progress) progress(++done, total);
        }
        for (const auto& file : package.files) {
            const std::string incoming = this->IncomingPath(file.target);
            if (Exists(incoming)) this->move(incoming, this->livePath(file.target));
            if (progress) progress(++done, total);
        }
        this->removeEmptyFolders(package.saved);
        package.state = Package::State::Done;
        this->write(package);
        this->ClearIncoming();
    }

    std::size_t Store::Remove(int number, const Progress& progress)
    {
        for (auto& package : this->packages) {
            if (package.number != number) continue;
            package.state = Package::State::Removing;
            this->write(package);
            return this->finishRemove(number, progress);
        }
        return 0;
    }

    // The same, can be repeated.
    std::size_t Store::finishRemove(int number, const Progress& progress)
    {
        const auto found = std::find_if(this->packages.begin(), this->packages.end(), [&](const Package& package) { return package.number == number; });
        if (found == this->packages.end()) return 0;
        const Package package = *found;

        struct Target { std::string path; bool installed = false; bool saved = false; std::uint64_t size = 0; Package* later = nullptr; };
        std::vector<Target> targets;
        std::unordered_map<std::string, std::size_t> index;
        for (const auto& file : package.files) {
            index.emplace(Key(file.target), targets.size());
            targets.push_back({file.target, true, false, file.size});
        }
        for (const auto& target : package.saved) {
            const auto [it, added] = index.emplace(Key(target), targets.size());
            if (added) targets.push_back({target});
            targets[it->second].saved = true;
            targets[it->second].path = target; // With its original capitals.
        }
        // A later package has taken these places: it keeps the earlier file then.
        for (auto it = found + 1; it != this->packages.end(); ++it) {
            const auto claim = [&](const std::string& target) {
                const auto match = index.find(Key(target));
                if (match != index.end() && targets[match->second].later == nullptr) targets[match->second].later = &*it;
            };
            for (const auto& file : it->files) claim(file.target);
            for (const auto& target : it->saved) claim(target);
            if (!it->replace) continue;
            // It is meant to be the only one for its titles.
            std::unordered_set<std::string> titles;
            for (const auto& file : it->files) if (ChangesGame(file.target)) titles.insert(Key(TitleFolder(file.target)));
            for (auto& target : targets)
                if (target.later == nullptr && ChangesGame(target.path) && titles.count(Key(TitleFolder(target.path))) != 0) target.later = &*it;
        }
        std::unordered_map<Package*, std::unordered_set<std::string>> laterSaved;
        std::set<Package*> changed;
        for (const auto& target : targets) {
            if (target.later == nullptr || !target.saved) continue;
            if (laterSaved.count(target.later) == 0) for (const auto& path : target.later->saved) laterSaved[target.later].insert(Key(path));
            if (!laterSaved[target.later].insert(Key(target.path)).second) continue;
            target.later->saved.push_back(target.path);
            changed.insert(target.later);
        }
        for (auto* later : changed) this->write(*later);

        std::size_t kept = 0, done = 0;
        std::unordered_map<Package*, std::unordered_set<std::string>> dropped;
        for (const auto& target : targets) {
            const std::string live = this->livePath(target.path), saved = this->savedPath(number, target.path);
            const bool hasSaved = target.saved && Exists(saved);
            if (target.later != nullptr) {
                if (hasSaved) this->move(saved, this->savedPath(target.later->number, target.path));
                else if (!target.saved) {
                    Delete(this->savedPath(target.later->number, target.path));
                    dropped[target.later].insert(Key(target.path));
                }
            } else if (!target.saved || hasSaved) { // Otherwise it has been put back before.
                if (target.installed && Exists(live)) {
                    std::error_code error;
                    if (fs::file_size(live, error) == target.size && !error) Delete(live);
                }
                if (Exists(live)) kept++;
                else if (hasSaved) this->move(saved, live);
            }
            if (progress) progress(++done, targets.size());
        }
        for (auto& [later, paths] : dropped) {
            const auto& gone = paths;
            later->saved.erase(std::remove_if(later->saved.begin(), later->saved.end(), [&](const std::string& path) { return gone.count(Key(path)) != 0; }), later->saved.end());
            this->write(*later);
        }
        std::vector<std::string> paths;
        for (const auto& target : targets) paths.push_back(target.path);
        this->removeEmptyFolders(paths);
        DeleteTree(this->folder + "/" + std::to_string(number));
        this->lastParent.clear();
        Delete(this->recordPath(number) + ".new");
        Delete(this->recordPath(number));
        this->packages.erase(this->packages.begin() + (found - this->packages.begin()));
        return kept;
    }

    void Store::removeEmptyFolders(const std::vector<std::string>& targets)
    {
        std::set<std::string, std::greater<std::string>> folders; // The deepest first.
        for (const auto& target : targets) {
            const std::string title = TitleFolder(target);
            // Never "switch" or "atmosphere/contents" themselves.
            const auto shortest = title.empty() ? target.find('/') + 1 : title.size() - 1;
            for (auto slash = target.rfind('/'); slash != std::string::npos && slash >= shortest && slash > 0; slash = target.rfind('/', slash - 1))
                if (!folders.insert(target.substr(0, slash)).second) break;
        }
        for (const auto& path : folders) {
            std::error_code unknown;
            if (Key(TitleFolder(path + "/")) == Key(path + "/") && !fs::exists(this->livePath(path + "/romfs"), unknown) && !unknown)
                Delete(this->livePath(path + "/" + kGenerated));
            ::rmdir(this->livePath(path).c_str()); // Fails unless it is empty.
        }
        this->lastParent.clear();
    }
}
