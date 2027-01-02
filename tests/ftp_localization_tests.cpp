#include "util/ftp_localization.hpp"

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
    std::string OnlyTarget(const std::string& file)
    {
        const auto plan = PlanLocalization("/p", {{"/p/" + file, true, 5, ""}});
        return plan.files.size() == 1 ? plan.files[0].target : "";
    }
}
#define CHECK(condition) Check((condition), __LINE__)

static void TestTargets()
{
    const std::string base = "atmosphere/contents/0100AAAABBBB0000/";
    CHECK(OnlyTarget("0100aaaabbbb0000/romfs/Data/a.bin") == base + "romfs/Data/a.bin");
    CHECK(OnlyTarget("Extra/0100AAAABBBB0000/romfs/a.bin") == base + "romfs/a.bin");
    CHECK(OnlyTarget("0100AAAABBBB0000/Viet Hoa/romfs/a.bin") == base + "romfs/a.bin");
    CHECK(OnlyTarget("0100AAAABBBB0000/exefs.nsp") == base + "exefs.nsp");
    CHECK(OnlyTarget("x/atmosphere/contents/0100AAAABBBB0000/romfs/a.nsp") == base + "romfs/a.nsp");
    CHECK(OnlyTarget("Switch/port/data.pak") == "switch/port/data.pak");
    // Below a title, "Switch" is a folder of the game.
    CHECK(OnlyTarget("0100AAAABBBB0000/romfs/aa/Switch/a.bundle") == base + "romfs/aa/Switch/a.bundle");
    CHECK(OnlyTarget("0100AAAABBBB0000/romfs/read me.txt") == base + "romfs/read me.txt");
    CHECK(OnlyTarget("0100AAAABBBB0000/info.txt").empty());
    CHECK(OnlyTarget("romfs/a.bin").empty());
    CHECK(OnlyTarget("atmosphere/../../secret").empty());
    CHECK(OnlyTarget("0100AAAABBBB0000/romfs/what?.bin").empty());
}

static void TestPlan()
{
    const auto plan = PlanLocalization("/vh/Sample", {
        {"/vh/Sample/Sample [0100AAAABBBB0800][v196608].nsp", true, 100, ""},
        {"/vh/Sample/install the update first.txt", true, 0, ""},
        {"/vh/Sample/romfs/a.bin", true, 7, ""},
        {"/vh/Sample/0100000000000811/romfs/font.bfttf", true, 3, ""},
        {"/vh/Sample/data.rar", true, 9, ""},
        {"/vh/Sample 2/romfs/b.bin", true, 7, ""}});
    CHECK(plan.packages.size() == 1 && plan.version == "196608");
    CHECK(plan.notes.size() == 1 && plan.notes[0] == "install the update first");
    CHECK(plan.files.size() == 2 && plan.bytes == 10);
    CHECK(plan.files[1].target == "atmosphere/contents/0100AAAABBBB0000/romfs/a.bin");
    CHECK(plan.games.size() == 1 && plan.system.size() == 1 && plan.system[0] == 0x0100000000000811ULL);
    CHECK(plan.unknown.size() == 1 && plan.unknown[0] == "data.rar");
    CHECK(PlanLocalization("/p", {{"/p/for update v131072.txt", true, 0, ""}}).version == "131072");
    CHECK(PlanLocalization("/p", {{"/p/for v1.0.2.txt", true, 0, ""}}).version.empty());
    CHECK(PlanLocalization("/p", {{"/p/Only for v1.1", true, 0, ""}}).notes.size() == 1);
    // Two names for one file on the SD card.
    const auto twice = PlanLocalization("/p", {{"/p/0100AAAABBBB0000/romfs/A", true, 1, ""}, {"/p/0100aaaabbbb0000/romfs/a", true, 1, ""}});
    CHECK(twice.files.size() == 1 && twice.unknown.size() == 1);
}

static void TestCheck()
{
    const std::uint64_t game = 0x0100AAAABBBB0000ULL;
    LocalizationPlan plan;
    plan.games = {game};
    const auto check = [&](const std::string& name, const std::map<std::uint64_t, std::uint32_t>& installed) { return CheckPackage({"/p/" + name, true, 1, ""}, plan, installed); };
    const std::string update = "S [0100AAAABBBB0800][v196608].nsp";
    CHECK(check(update, {}).need == PackageNeed::Install);
    CHECK(check(update, {{game, 0}}).need == PackageNeed::Install);
    CHECK(check(update, {{game, 0}, {game | 0x800, 131072}}).need == PackageNeed::Install);
    CHECK(check(update, {{game, 0}, {game | 0x800, 196608}}).need == PackageNeed::Installed);
    const auto down = check("s_v131072 UP1.02.nsp", {{game, 0}, {game | 0x800, 196608}});
    CHECK(down.need == PackageNeed::Downgrade && down.update && down.game == game && down.version == 131072 && down.installed == 196608);
    CHECK(check("S [0100AAAABBBB0000][v0].nsp", {{game, 0}}).need == PackageNeed::Installed);
    CHECK(check("S [0100AAAABBBB0000][v0].nsp", {}).need == PackageNeed::Install);
    CHECK(check("translated.nsp", {{game, 0}}).need == PackageNeed::Installed && !check("translated.nsp", {}).update);
}

static void TestFind()
{
    Library library;
    for (const char* path : {"/s", "/s/VIET HOA - MOD", "/s/VIET HOA - MOD/VIET HOA", "/s/VIET HOA - MOD/VIET HOA/Viet Hoa",
        "/s/VIET HOA - MOD/VIET HOA/Viet Hoa/One", "/s/VIET HOA - MOD/VIET HOA/Viet Hoa/One/0100AAAABBBB0000", "/s/VIET HOA - MOD/VIET HOA/Viet Hoa/One/0100AAAABBBB0000/romfs",
        "/s/VIET HOA - MOD/VIET HOA/Viet Hoa/One/0100000000000811", "/s/VIET HOA - MOD/VIET HOA/Viet Hoa/Two", "/s/VIET HOA - MOD/Mod/Three/0100AAAACCCC0000"})
        library.folders.push_back({path, "", false});
    library.files.push_back({"/s/VIET HOA - MOD/VIET HOA/Viet Hoa/Two/Two [0100AAAACCCC0000][v0].nsp", true, 1, ""});
    library.files.push_back({"/s/Other [0100AAAADDDD0000][v0].nsp", true, 1, ""});
    const auto found = FindLocalizations(library);
    CHECK(found.size() == 2);
    if (found.size() != 2) return;
    CHECK(found[0].name == "One" && found[0].system && found[0].games.size() == 1 && found[0].games[0] == 0x0100AAAABBBB0000ULL);
    CHECK(found[1].name == "Two" && !found[1].system && found[1].games.size() == 1);
}

int main()
{
    TestTargets();
    TestPlan();
    TestFind();
    TestCheck();
    if (failures == 0) std::cout << "ftp localization tests passed\n";
    return failures == 0 ? 0 : 1;
}
