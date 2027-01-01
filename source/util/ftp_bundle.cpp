#include "util/ftp_bundle.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>

namespace inst::ftp {
    namespace {
        struct Candidate { const LibraryFile* file = nullptr; PackageId id; };

        // The newest version, then the smaller file, which is the compressed one.
        bool IsBetter(const LibraryFile& file, const PackageId& id, const Candidate& than)
        {
            if (!than.file) return true;
            const auto version = PackageVersion(id);
            const auto other = PackageVersion(than.id);
            if (version != other) return version > other;
            return file.hasSize && than.file->hasSize && file.size < than.file->size;
        }

        bool IsInstalled(const PackageId& id, const InstalledVersions& installed)
        {
            const auto found = installed.find(id.titleId);
            return found != installed.end() && found->second >= PackageVersion(id);
        }
    }

    std::uint32_t PackageVersion(const PackageId& id)
    {
        const auto value = std::strtoull(id.version.c_str(), nullptr, 10);
        return value > 0xFFFFFFFFULL ? 0 : static_cast<std::uint32_t>(value);
    }

    std::vector<BundleItem> FindBundle(const std::vector<LibraryFile>& selected, const std::vector<LibraryFile>& available,
        const InstalledVersions& installed)
    {
        struct Game { Candidate update; std::map<std::uint64_t, Candidate> dlc; bool added = false; };
        std::map<std::uint64_t, Game> games;
        std::unordered_set<std::uint64_t> chosen; // Updates and DLC the user has picked.
        std::vector<BundleItem> items;
        std::vector<PackageId> ids;
        for (const auto& file : selected) {
            ids.push_back(IdentifyPackage(file.path));
            if (ids.back().kind == PackageKind::Game) games[ids.back().baseTitleId];
            else if (ids.back().kind != PackageKind::Unknown) chosen.insert(ids.back().titleId);
        }
        if (!games.empty()) {
            for (const auto& file : available) {
                const PackageId id = IdentifyPackage(file.path);
                if ((id.kind != PackageKind::Update && id.kind != PackageKind::Dlc) || chosen.count(id.titleId)) continue;
                const auto game = games.find(id.baseTitleId);
                if (game == games.end()) continue;
                Candidate& best = id.kind == PackageKind::Update ? game->second.update : game->second.dlc[id.titleId];
                if (IsBetter(file, id, best)) best = {&file, id};
            }
        }
        for (std::size_t i = 0; i < selected.size(); i++) {
            items.push_back({selected[i], ids[i], true, IsInstalled(ids[i], installed)});
            if (ids[i].kind != PackageKind::Game) continue;
            Game& game = games[ids[i].baseTitleId];
            if (game.added) continue;
            game.added = true;
            const auto add = [&](const Candidate& found) {
                if (found.file) items.push_back({*found.file, found.id, false, IsInstalled(found.id, installed)});
            };
            add(game.update);
            for (const auto& dlc : game.dlc) add(dlc.second);
        }
        return items;
    }

    MissingFiles FindMissing(const std::vector<LibraryFile>& available, const InstalledVersions& installed, std::int64_t now)
    {
        std::unordered_set<std::uint64_t> games; // On the console; its update alone also counts.
        for (const auto& title : installed) {
            const auto type = title.first & 0xFFF;
            if (type == 0 || type == 0x800) games.insert(title.first & ~0xFFFULL);
        }
        std::unordered_map<std::uint64_t, Candidate> best;
        for (const auto& file : available) {
            PackageId id = IdentifyPackage(file.path);
            if (id.kind == PackageKind::Unknown || IsInstalled(id, installed)) continue;
            // A game that is installed is brought up to date by its update.
            if ((id.kind == PackageKind::Game) == (games.count(id.baseTitleId) != 0)) continue;
            Candidate& candidate = best[id.titleId];
            if (IsBetter(file, id, candidate)) candidate = {&file, std::move(id)};
        }
        struct Dated { int day; const LibraryFile* file; };
        std::vector<Dated> dated;
        MissingFiles missing;
        for (const auto& title : best) {
            const auto& found = title.second;
            if (found.id.kind == PackageKind::Game) dated.push_back({DayOf(found.file->modified, now).value_or(-1), found.file});
            else (found.id.kind == PackageKind::Update ? missing.updates : missing.dlc).push_back(*found.file);
        }
        std::sort(dated.begin(), dated.end(), [](const Dated& a, const Dated& b) { return a.day != b.day ? a.day > b.day : a.file->path < b.file->path; });
        for (const auto& game : dated) missing.games.push_back(*game.file);
        const auto byPath = [](const LibraryFile& a, const LibraryFile& b) { return a.path < b.path; };
        std::sort(missing.updates.begin(), missing.updates.end(), byPath);
        std::sort(missing.dlc.begin(), missing.dlc.end(), byPath);
        return missing;
    }

    std::vector<LibraryFile> FindGames(const std::vector<LibraryFile>& available)
    {
        std::vector<LibraryFile> games;
        for (const auto& file : available) {
            const auto kind = IdentifyPackage(file.path).kind;
            if (kind == PackageKind::Game || kind == PackageKind::Unknown) games.push_back(file);
        }
        return games;
    }

    void SortByTitle(std::vector<LibraryFile>& files, const std::function<std::string(const std::string& path)>& title)
    {
        std::vector<std::pair<std::string, LibraryFile>> sorted;
        sorted.reserve(files.size());
        for (auto& file : files) {
            std::string key = title(file.path);
            for (char& c : key) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            sorted.emplace_back(std::move(key), std::move(file));
        }
        std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first < b.first : a.second.path < b.second.path; });
        for (std::size_t i = 0; i < files.size(); i++) files[i] = std::move(sorted[i].second);
    }

    bool IsIncluded(const BundleItem& item, const BundleOptions& options)
    {
        if (item.installed && !options.reinstall) return false;
        return item.selected || (item.id.kind == PackageKind::Update ? options.update : options.dlc);
    }
}
