#include "util/ftp_bundle.hpp"

#include <cstdlib>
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

    bool IsIncluded(const BundleItem& item, const BundleOptions& options)
    {
        if (item.installed && !options.reinstall) return false;
        return item.selected || (item.id.kind == PackageKind::Update ? options.update : options.dlc);
    }
}
