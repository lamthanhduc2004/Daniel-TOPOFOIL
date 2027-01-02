#include "util/ftp_library.hpp"
#include "util/ftp_titles.hpp"

#include <iostream>

using namespace inst::ftp;

namespace {
    int failures = 0;
    void Check(bool condition, int line)
    {
        if (condition) return;
        std::cerr << "line " << line << ": check failed\n";
        failures++;
    }

    bool Lookup(std::uint64_t id, std::string& name)
    {
        if (id == 0x0100AAAABBBB0000ULL) name = "Sample Quest";
        else if (id == 0x0100AAAABBBB1002ULL) name = "Sample Quest: Extra Map";
        else return false;
        return true;
    }
}
#define CHECK(condition) Check((condition), __LINE__)

static void TestIdentify()
{
    PackageId id = IdentifyPackage("/games/SQ [0100AAAABBBB0000][v0].nsp");
    CHECK(id.kind == PackageKind::Game && id.baseTitleId == 0x0100AAAABBBB0000ULL && id.version == "0");
    id = IdentifyPackage("sq_0100aaaabbbb0800 (v131072).nsz");
    CHECK(id.kind == PackageKind::Update && id.baseTitleId == 0x0100AAAABBBB0000ULL && id.version == "131072");
    id = IdentifyPackage("SQ [0100AAAABBBB1001].nsp");
    CHECK(id.kind == PackageKind::Dlc && id.baseTitleId == 0x0100AAAABBBB0000ULL && id.version.empty());
    // Too long, wrong prefix, missing, or only in the folder name.
    CHECK(IdentifyPackage("0100AAAABBBB00001.nsp").kind == PackageKind::Unknown);
    CHECK(IdentifyPackage("FF00AAAABBBB0000.nsp").kind == PackageKind::Unknown);
    CHECK(IdentifyPackage("game [v1].xci").kind == PackageKind::Unknown);
    CHECK(IdentifyPackage("/0100AAAABBBB0000/game.xci").kind == PackageKind::Unknown);
}

static void TestTitles()
{
    CHECK(PackageTitle("/g/x [0100AAAABBBB0000].nsp", Lookup) == "Sample Quest");
    CHECK(PackageTitle("/g/x [0100AAAABBBB0800][v65536].nsp", Lookup) == "Sample Quest [Update v65536]");
    CHECK(PackageTitle("/g/x [0100AAAABBBB1003].nsp", Lookup) == "Sample Quest [DLC 3]");
    CHECK(PackageTitle("/g/x [0100AAAABBBB1002].nsp", Lookup) == "Sample Quest: Extra Map [DLC]");
    CHECK(PackageTitle("/g/x [0100CCCCDDDD0000].nsp", Lookup) == "x [0100CCCCDDDD0000].nsp");
    CHECK(PackageTitle("/g/plain.xci", Lookup) == "plain.xci");
}

static void TestText()
{
    CHECK(FitColumns("short", 10) == "short" && FitColumns("0123456789A", 10) == "0123456...");
    CHECK(FitColumns("\xE3\x82\xB2\xE3\x83\xBC\xE3\x83\xA0", 5) == "\xE3\x82\xB2...");
    CHECK(FitRow("short", " [1 MB]", 20) == "short [1 MB]" && FitRow("", "", 20).empty());
    CHECK(FitRow("a long name of a game [Update v1]", " [1 MB]", 32) == "a long nam... [Update v1] [1 MB]");
    CHECK(FitRow("a long name of a game", " [1 MB]", 20) == "a long nam... [1 MB]");
    CHECK(FitRow("ABCDEFGHIJKL", "", 12) == "ABCDEFG...");
    CHECK(WrapColumns("one two three", 7, 5) == "one two\nthree");
    CHECK(WrapColumns("abcdefghij", 4, 5) == "abcd\nefgh\nij");
    CHECK(WrapColumns("one two three four five", 7, 2) == "one two\nthre...");
    CHECK(WrapColumns("", 7, 2).empty());
}

static void TestSearch()
{
    Library library;
    library.root = "/games";
    library.files = {
        {"/games/RPG/x [0100AAAABBBB0000].nsp", true, 10, ""},
        {"/games/RPG/x [0100AAAABBBB0800][v65536].nsp", true, 5, ""},
        {"/games/other.xci", false, 0, ""}
    };
    const auto title = [](const std::string& path) { return PackageTitle(path, Lookup); };
    std::size_t total = 0;
    auto found = SearchLibrary(library, "QUEST sample", title, 10, total);
    CHECK(found.size() == 2 && total == 2 && found[0].name == "RPG/x [0100AAAABBBB0000].nsp" && found[0].size == 10 && !found[0].isDirectory);
    CHECK(JoinPath(library.root, found[0].name) == library.files[0].path);
    CHECK(SearchLibrary(library, "quest update", title, 10, total).size() == 1);
    CHECK(SearchLibrary(library, "rpg 0100aaaa", title, 10, total).size() == 2);
    CHECK(SearchLibrary(library, "OTHER", title, 10, total).size() == 1);
    CHECK(SearchLibrary(library, "games", title, 10, total).empty()); // The root is not part of the names.
    CHECK(SearchLibrary(library, "x", title, 1, total).size() == 1 && total == 3);
    CHECK(SearchLibrary(library, "  ", title, 10, total).empty() && total == 0);
    library.root = "/";
    CHECK(SearchLibrary(library, "games other", title, 10, total).size() == 1);
}

static void TestMarks()
{
    CHECK(WithoutVietnameseMarks("Vi\u1EC7t h\u00F3a \u0110\u1ED3ng \u1EF9 \u1EF8 \u1EA0\u1EA1 \u1EE4\u1EF1") == "Viet hoa Dong y Y Aa Uu");
    CHECK(WithoutVietnameseMarks("Vie\u0323t") == "Viet");
    CHECK(WithoutVietnameseMarks("Pok\u00E9mon") == "Pok\u00E9mon");
    CHECK(WithoutVietnameseMarks("\u30A2 Game") == "\u30A2 Game" && WithoutVietnameseMarks("").empty());
}

int main()
{
    if (!IsCartridge("/a/Game.XCI") || !IsCartridge("b.xcz") || IsCartridge("/x.xci/Game.nsp") || IsCartridge("xci")) {
        std::cerr << "FAILED: IsCartridge\n";
        return 1;
    }
    TestIdentify();
    TestMarks();
    TestTitles();
    TestText();
    TestSearch();
    if (failures == 0) std::cout << "ftp titles tests passed\n";
    return failures == 0 ? 0 : 1;
}
