#include "util/ftp_bundle.hpp"

#include <iostream>

using namespace inst::ftp;

namespace {
    int failures = 0;
    void Check(bool ok, const char* what)
    {
        if (ok) return;
        std::cerr << "FAILED: " << what << "\n";
        failures++;
    }
    LibraryFile File(const std::string& path, std::uint64_t size = 100) { return {path, true, size, ""}; }
    std::string Names(const std::vector<BundleItem>& items, const BundleOptions& options = {})
    {
        std::string names;
        for (const auto& item : items) if (IsIncluded(item, options)) names += item.file.path.substr(item.file.path.rfind('/') + 1, 2) + " ";
        return names;
    }
}

int main()
{
    const auto game = File("/s/g1 Game [0100000000010000][v0].nsp");
    const auto other = File("/s/h1 Other [0100000000020000][v0].xci");
    const std::vector<LibraryFile> all = {
        game, other,
        File("/s/u1 Game [0100000000010800][v65536].nsp"),
        File("/s/x/u3 Game [0100000000010800][v196608].nsp", 90),
        File("/s/x/z3 Game [0100000000010800][v196608].nsz", 50),
        File("/s/u2 Game [0100000000010800][v131072].nsp"),
        File("/dlc/d2 Game DLC [0100000000011002][v0].nsp"),
        File("/dlc/d1 Game DLC [0100000000011001][v0].nsp"),
        File("/dlc/e1 Game DLC [0100000000011001][v65536].nsp"),
        File("/s/v1 Other [0100000000020800][v65536].nsp"),
        File("/s/no id.nsp"),
    };
    Check(Names(FindBundle({game}, all, {})) == "g1 z3 e1 d2 ", "game, newest and smallest update, one file per DLC");
    Check(Names(FindBundle({game}, all, {}), {false, true}) == "g1 e1 d2 ", "without update");
    Check(Names(FindBundle({game}, all, {}), {true, false}) == "g1 z3 ", "without DLC");
    Check(Names(FindBundle({other, game}, all, {})) == "h1 v1 g1 z3 e1 d2 ", "each game is followed by its own files");
    Check(Names(FindBundle({game, game}, all, {})) == "g1 z3 e1 d2 g1 ", "extras are added once");
    Check(Names(FindBundle({all[2]}, all, {})) == "u1 ", "an update alone stays alone");
    Check(Names(FindBundle({game, all[2], all[6]}, all, {})) == "g1 e1 u1 d2 ", "the user's own choice of update and DLC is kept");
    Check(Names(FindBundle({all.back()}, all, {})) == "no ", "files without an ID");

    const InstalledVersions installed = {{0x0100000000010000, 0}, {0x0100000000010800, 196608}, {0x0100000000011001, 0}};
    const auto items = FindBundle({game}, all, installed);
    Check(Names(items) == "e1 d2 ", "what is installed is skipped, newer DLC is not");
    Check(Names(items, {true, true, true}) == "g1 z3 e1 d2 ", "reinstall includes everything");
    Check(Names(items, {false, false, true}) == "g1 ", "reinstall keeps the other choices");
    Check(items.size() == 4 && items[0].installed && items[1].installed && !items[2].installed, "installed files are still listed");

    const auto names = [](const std::vector<LibraryFile>& files) {
        std::string text;
        for (const auto& file : files) text += file.path.substr(file.path.rfind('/') + 1, 2) + " ";
        return text;
    };
    constexpr std::int64_t now = 1798761600; // 2027-01-01
    auto missing = FindMissing(all, {}, now);
    Check(names(missing.games) == "g1 h1 " && missing.updates.empty() && missing.dlc.empty(), "nothing installed: only games");
    missing = FindMissing(all, {{0x0100000000010000, 0}}, now);
    Check(names(missing.games) == "h1 " && names(missing.updates) == "z3 " && names(missing.dlc) == "d2 e1 ", "an installed game: its newest update and DLC");
    missing = FindMissing(all, installed, now);
    Check(missing.updates.empty() && names(missing.dlc) == "d2 e1 ", "the newest update is installed, a newer DLC exists");
    missing = FindMissing(all, {{0x0100000000010000, 0}, {0x0100000000010800, 131072}}, now);
    Check(names(missing.updates) == "z3 ", "an older update is installed");
    missing = FindMissing(all, {{0x0100000000020800, 65536}}, now);
    Check(names(missing.games) == "g1 " && missing.updates.empty(), "a game of which only the update is known is not new");
    missing = FindMissing(all, {{0x0100000000011001, 0}}, now);
    Check(names(missing.games) == "g1 h1 " && missing.dlc.empty(), "DLC without its game does not count as the game");
    const auto dated = [](const std::string& path, const std::string& modified) { return LibraryFile{path, true, 1, modified}; };
    missing = FindMissing({dated("/a1 [0100000000030000].nsp", "20250101000000"), dated("/a2 [0100000000040000].nsp", "L:Dec 30 23:59"),
        dated("/a3 [0100000000050000].nsp", ""), dated("/a4 [0100000000060000].nsp", "L:2026-05-01 10:00")}, {}, now);
    Check(names(missing.games) == "a2 a4 a1 a3 ", "games by date, newest first, unknown dates last");
    auto games = FindGames({File("/b2 [0100000000020000].nsp"), File("/u1 [0100000000020800][v65536].nsp"), File("/A1 [0100000000010000].xci"),
        File("/d1 [0100000000011001].nsp"), File("/c3 without ID.nsp")});
    Check(names(games) == "b2 A1 c3 ", "games and files without an ID, but no updates or DLC");
    SortByTitle(games, [](const std::string& path) { return BaseName(path); });
    Check(names(games) == "A1 b2 c3 ", "sorted without regard to case");
    if (!failures) std::cout << "ftp bundle tests passed\n";
    return failures ? 1 : 0;
}
