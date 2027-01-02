#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

// Recognizes a package from its file name. Free of curl and libnx so that it
// can be tested on a host compiler (tests/ftp_titles_tests.cpp).
namespace inst::ftp {
    enum class PackageKind { Unknown, Game, Update, Dlc };

    struct PackageId {
        PackageKind kind = PackageKind::Unknown;
        std::uint64_t titleId = 0;
        std::uint64_t baseTitleId = 0; // The game an update or DLC belongs to.
        std::string version;           // Digits of a "[v65536]" tag; may be empty.
    };

    // Looks for a 16-digit title ID, as in "Name [0100000000010000][v0].nsp".
    PackageId IdentifyPackage(const std::string& path);

    bool IsCartridge(const std::string& path); // XCI or XCZ, which may hold updates and DLC as well.

    using TitleLookup = std::function<bool(std::uint64_t titleId, std::string& name)>;
    // "Name", "Name [Update v65536]" or "Name [DLC 3]". Falls back to the file
    // name when the ID is missing or the lookup does not know it.
    std::string PackageTitle(const std::string& path, const TitleLookup& lookup);

    // The font of the console lacks most Vietnamese letters. Text that contains
    // one of them is returned without marks, other text as it is.
    std::string WithoutVietnameseMarks(const std::string& text);
    // Marks that are written after their letter, as on a Mac, cannot be drawn.
    std::string Displayable(const std::string& text);

    // Text measured in columns: East Asian characters take two.
    std::string FitColumns(const std::string& text, std::size_t columns);
    // Joins name and suffix within that width. A last "[...]" of the name stays
    // readable, since it tells an update or DLC from its game.
    std::string FitRow(const std::string& name, const std::string& suffix, std::size_t columns);
    // Breaks at spaces, or inside words that are too long for one line.
    std::string WrapColumns(const std::string& text, std::size_t columns, std::size_t maxLines);
}
