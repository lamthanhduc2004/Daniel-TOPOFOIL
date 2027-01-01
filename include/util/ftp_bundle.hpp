#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <vector>
#include "util/ftp_library.hpp"
#include "util/ftp_titles.hpp"

// Finds the update and DLC that belong to selected games. Free of curl and libnx
// so that it can be tested on a host compiler (tests/ftp_bundle_tests.cpp).
namespace inst::ftp {
    using InstalledVersions = std::map<std::uint64_t, std::uint32_t>; // By title ID.

    struct BundleItem {
        LibraryFile file;
        PackageId id;
        bool selected = false;  // Chosen by the user.
        bool installed = false; // This version or a newer one is on the console.
    };

    struct BundleOptions {
        bool update = true;
        bool dlc = true;
        bool reinstall = false; // Also what is installed already.
    };

    std::uint32_t PackageVersion(const PackageId& id);
    // Each selected file, and after a game its newest update and every DLC, each
    // once. What the user has selected already is not offered a second time.
    std::vector<BundleItem> FindBundle(const std::vector<LibraryFile>& selected, const std::vector<LibraryFile>& available,
        const InstalledVersions& installed);
    bool IsIncluded(const BundleItem& item, const BundleOptions& options);

    // Every game on the server. Files without a title ID may be games, so they count as well.
    std::vector<LibraryFile> FindGames(const std::vector<LibraryFile>& available);
    // By the title that is shown, ignoring upper and lower case.
    void SortByTitle(std::vector<LibraryFile>& files, const std::function<std::string(const std::string& path)>& title);

    struct MissingFiles {
        std::vector<LibraryFile> games;   // Not installed; those added to the server last come first.
        std::vector<LibraryFile> updates; // Newer than what is installed.
        std::vector<LibraryFile> dlc;     // For installed games.
    };
    // Compares the server with the console. Each title is listed once, in its
    // newest version. Files without a title ID are left out.
    MissingFiles FindMissing(const std::vector<LibraryFile>& available, const InstalledVersions& installed, std::int64_t now);
}
