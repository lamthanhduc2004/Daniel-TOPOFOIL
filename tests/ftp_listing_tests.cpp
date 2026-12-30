#include "util/ftp_listing.hpp"

#include <cstdlib>
#include <iostream>

using namespace inst::ftp;

namespace {
    int failures = 0;
    template<class A, class B>
    void Equal(const A& actual, const B& expected, int line)
    {
        if (actual == expected) return;
        std::cerr << "line " << line << ": got [" << actual << "], expected [" << expected << "]\n";
        failures++;
    }
}
#define EQ(actual, expected) Equal((actual), (expected), __LINE__)
#define CHECK(condition) Equal(static_cast<bool>(condition), true, __LINE__)

static void TestMlsd()
{
    const auto r = ParseMlsd(
        "type=cdir;modify=20260101000000; .\r\n"
        "type=pdir;modify=20260101000000; ..\r\n"
        "Type=dir;Modify=20260101000000; My Games\r\n"
        "modify=20260101000000;size=5368709121;type=file;UNIX.mode=0644; Big; file [v0].nsp\r\n"
        "type=OS.unix=slink:/volume1/x; link\r\n"
        "type=file;size=1; ../escape.nsp\r\n"
        "500 garbage\r\n");
    EQ(r.entries.size(), std::size_t(3));
    if (r.entries.size() != 3) return;
    EQ(r.entries[0].name, "My Games");
    CHECK(r.entries[0].isDirectory && !r.entries[0].hasSize);
    EQ(r.entries[1].name, "Big; file [v0].nsp");
    CHECK(!r.entries[1].isDirectory && r.entries[1].hasSize);
    EQ(r.entries[1].size, std::uint64_t(5368709121));
    CHECK(r.entries[2].isDirectory);
    EQ(r.unparsedLines, std::size_t(2));
}

static void TestUnixList()
{
    const auto r = ParseUnixList(
        "total 12\r\n"
        "drwxrwxrwx   1 root     root         4096 Jan  5 12:34 switch\r\n"
        "drwxr-xr-x   2 root     root         4096 Jan  5 12:34 .\r\n"
        "-rw-r--r--   1 admin    users  7516192768 Dec 30  2025 Game with  two spaces.XCI\n"
        "-rw-r--r--   1 HOME\\me  HOME\\Domain Users 42 Mar 01 09:05 small.nsz\r\n"
        "-rw-r--r--   1 admin    users          10 2026-01-05 12:34 iso.nsp\r\n"
        "lrwxrwxrwx   1 root     root           11 Jan  5 12:34 games -> /volume1/g\r\n"
        "-rw-r--r--   1 admin    users          10 Jan  5 12:34  leading.nsp\r\n"
        "-rw-r--r--   1 admin    users          10 Jan  5 12:34 Tr\xC3\xB2 ch\xC6\xA1i.nsp\r\n"
        "nonsense\r\n");
    EQ(r.entries.size(), std::size_t(7));
    if (r.entries.size() != 7) return;
    CHECK(r.entries[0].isDirectory);
    EQ(r.entries[1].name, "Game with  two spaces.XCI");
    EQ(r.entries[1].size, std::uint64_t(7516192768));
    EQ(r.entries[2].name, "small.nsz");
    EQ(r.entries[2].size, std::uint64_t(42));
    EQ(r.entries[3].name, "iso.nsp");
    EQ(r.entries[4].name, "games");
    CHECK(r.entries[4].isDirectory);
    EQ(r.entries[5].name, " leading.nsp");
    EQ(r.entries[6].name, "Tr\xC3\xB2 ch\xC6\xA1i.nsp");
    EQ(r.unparsedLines, std::size_t(1));
    EQ(ParseUnixList("").entries.size(), std::size_t(0));
}

static void TestNamesAndSorting()
{
    CHECK(IsInstallableName("a.NSP") && IsInstallableName("a.b.xcz"));
    CHECK(!IsInstallableName("a.txt") && !IsInstallableName(".nsp") && !IsInstallableName("nsp"));
    CHECK(IsHiddenName("@eaDir") && IsHiddenName("#recycle") && IsHiddenName(".DS_Store") && !IsHiddenName("games"));
    std::vector<Entry> entries(3);
    entries[0].name = "b.nsp";
    entries[1].name = "A.nsp";
    entries[2].name = "z";
    entries[2].isDirectory = true;
    SortEntries(entries);
    EQ(entries[0].name, "z");
    EQ(entries[1].name, "A.nsp");
    EQ(entries[2].name, "b.nsp");
}

static void TestPaths()
{
    EQ(NormalizePath(""), "/");
    EQ(NormalizePath("games//switch/"), "/games/switch");
    EQ(NormalizePath("/a/../../b/."), "/b");
    EQ(JoinPath("/", "a b"), "/a b");
    EQ(JoinPath("/a", "b"), "/a/b");
    EQ(ParentPath("/a/b"), "/a");
    EQ(ParentPath("/a"), "/");
    EQ(ParentPath("/"), "/");
    EQ(BaseName("/a/b.nsp"), "b.nsp");
}

static void TestUrls()
{
    EQ(NormalizeHost(" ftp://NAS.local/share "), "NAS.local");
    EQ(NormalizeHost("[fe80::1]"), "fe80::1");
    EQ(NormalizeHost("http://nas"), "");
    EQ(NormalizeHost("nas:21"), "");
    EQ(NormalizeHost("user@nas"), "");
    EQ(NormalizeHost("nas local"), "");
    EQ(BuildUrl("192.168.1.10", 21, "/", true), "ftp://192.168.1.10:21/%2F/");
    EQ(BuildUrl("nas", 2121, "/My Games", true), "ftp://nas:2121/%2FMy%20Games/");
    EQ(BuildUrl("nas", 21, "/a/100% #1?;x.nsp", false), "ftp://nas:21/%2Fa/100%25%20%231%3F%3Bx.nsp");
    EQ(BuildUrl("::1", 21, "/a", true), "ftp://[::1]:21/%2Fa/");
    EQ(BuildUrl("nas", 21, "/a\r\nDELE x", false), "");
    EQ(BuildUrl("nas", 0, "/a", true), "");
    EQ(BuildUrl("nas", 21, "/", false), "");
}

static void TestText()
{
    EQ(FormatSize(512), "512 B");
    EQ(FormatSize(1536), "1.5 KB");
    EQ(FormatSize(5368709120ULL), "5.0 GB");
    EQ(Ellipsize("short", 10), "short");
    EQ(Ellipsize("0123456789", 10), "0123456789");
    EQ(Ellipsize("0123456789A", 10), "0123456...");
    EQ(Ellipsize("\xC3\xB2\xC3\xB2\xC3\xB2\xC3\xB2\xC3\xB2", 4), "\xC3\xB2...");
}

int main()
{
    TestMlsd();
    TestUnixList();
    TestNamesAndSorting();
    TestPaths();
    TestUrls();
    TestText();
    if (failures) return EXIT_FAILURE;
    std::cout << "ftp listing tests passed\n";
}
