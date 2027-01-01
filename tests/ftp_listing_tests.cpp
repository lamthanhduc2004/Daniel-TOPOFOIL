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

static std::vector<TreeFolder> ParseRecursiveList(const std::string& body, const std::string& root)
{
    // Arrives in pieces that end anywhere.
    for (std::size_t piece : {body.size() + 1, std::size_t{7}}) {
        std::vector<TreeFolder> folders;
        RecursiveListParser parser(root, [&](TreeFolder&& folder) { folders.push_back(std::move(folder)); });
        bool ok = true;
        for (std::size_t at = 0; ok && at < body.size(); at += piece) ok = parser.Feed(body.data() + at, std::min(piece, body.size() - at));
        if (!ok) folders.clear();
        if (piece == 7) return folders;
    }
    return {};
}

// A Synology NAS sends this for folders with brackets in their name.
static void TestUnnamedBlocks()
{
    const auto folders = ParseRecursiveList(
        "drwxr-xr-x 1 u g 1 Jul 27 2026 Game [NSZ]\ndrwxr-xr-x 1 u g 1 Jul 27 2026 Plain\n\n./:\n\n./:\n-rw-r--r-- 1 u g 9 Jul 27 2026 lost.nsp\n\n"
        "./Plain:\n-rw-r--r-- 1 u g 5 Jul 27 2026 a.nsp\n\n./:\n\n./Plain/x:\n", "/games");
    CHECK(folders.empty()); // "x" was never listed, so the output is not trusted.
    const auto good = ParseRecursiveList(
        "drwxr-xr-x 1 u g 1 Jul 27 2026 Game [NSZ]\ndrwxr-xr-x 1 u g 1 Jul 27 2026 Plain\n\n./:\n\n./:\n-rw-r--r-- 1 u g 9 Jul 27 2026 lost.nsp\n\n"
        "./Plain:\ndrwxr-xr-x 1 u g 1 Jul 27 2026 x\n\n./:\n\n./Plain:\n\n./Plain/@eaDir:\n-rw-r--r-- 1 u g 9 Jul 27 2026 meta.nsp\n\n./Plain/x:\n-rw-r--r-- 1 u g 5 Jul 27 2026 a.nsp\n", "/games");
    EQ(good.size(), std::size_t(2)); // The last folder may be cut off and is read again.
    if (good.size() != 2) return;
    EQ(good[0].path, "/games");
    EQ(good[0].entries.size(), std::size_t(2));
    EQ(good[1].path, "/games/Plain");
    EQ(good[1].entries.size(), std::size_t(1));
}

static void TestSettledDates()
{
    const std::int64_t now = 1768478400; // 2026-01-15 12:00 UTC
    for (const char* date : {"20260101000000", "20251231235959.123", "L:Jan 10 09:30", "L:Dec 20 23:00", "L:Mar 1 2024", "L:2026-01-10 08:00"})
        CHECK(IsSettledDate(date, now));
    for (const char* date : {"20260114120000", "20260115120000", "20270101000000", "L:Jan 14 09:30", "L:Jan 16 01:00", "L:Jan 1 2030", "L:2026-01-15 08:00",
        "", "L:", "L:Jan", "L:Foo 1 2024", "2026", "20261399000000", "garbage-garbage", "L:2026-xx-10 08:00", "L:Jan 99 2024"})
        CHECK(!IsSettledDate(date, now));
    // A console whose clock was never set must not trust anything recent.
    CHECK(!IsSettledDate("20260101000000", 0));
    const auto list = ParseUnixList("drwxr-xr-x 2 u g 4096 Jan  1  2024 A\n-rw-r--r-- 1 u g 5 Jan  1 2024 a.nsp\n");
    CHECK(list.entries.size() == 2 && list.entries[0].modified == "L:Jan 1 2024" && list.entries[1].modified.empty());
}

static void TestRecursiveList()
{
    const std::string d = "drwxr-xr-x 2 u g 4096 Jan  1 2024 ";
    const std::string f = "-rw-r--r-- 1 u g 5 Jan  1 2024 ";
    const std::string rootBody = "total 8\r\n" + d + "RPG\r\n" + d + "Empty: x\r\n" + f + "a.nsp\r\n";
    const std::string rest = "\r\n%RPG:\r\ntotal 4\r\n" + d + "Sub\r\n" + f + "b c.nsp\r\n\r\n%Empty: x:\r\ntotal 0\r\n\r\n%RPG/Sub:\r\n" + f + "last.nsp\r\n";
    const auto with = [&](const std::string& head, const std::string& prefix) {
        std::string body = head + rootBody + rest;
        for (std::size_t at; (at = body.find('%')) != std::string::npos;) body.replace(at, 1, prefix);
        return ParseRecursiveList(body, "/games");
    };
    // The spellings used by different servers.
    for (const auto& folders : {with("", ""), with(".:\r\n", "./"), with("/games:\r\n", "/games/"), with("\r\n.:\r\n", "")}) {
        // Without the empty folder and the last one, which could be cut short.
        CHECK(folders.size() == 2);
        if (folders.size() != 2) continue;
        CHECK(folders[0].path == "/games" && folders[0].entries.size() == 3);
        CHECK(folders[1].path == "/games/RPG" && folders[1].entries.size() == 2 && folders[1].entries[1].name == "b c.nsp");
    }
    CHECK(with("", "/other/").empty());                               // Not below the root.
    CHECK(ParseRecursiveList(rootBody, "/games").empty());            // The server ignored -R.
    CHECK(ParseRecursiveList("", "/games").empty());
    CHECK(ParseRecursiveList("ls: -R: No such file\r\n", "/games").empty());
    // Unknown lines make a folder unusable, not the others.
    const auto partly = ParseRecursiveList(d + "A\n" + d + "B\n\n./A:\n" + f + "a.nsp\n?? damaged\n\n./B:\n" + f + "b.nsp\n", "/");
    CHECK(partly.size() == 1 && partly[0].path == "/");
}

int main()
{
    TestMlsd();
    TestUnixList();
    TestNamesAndSorting();
    TestPaths();
    TestUrls();
    TestText();
    TestRecursiveList();
    TestUnnamedBlocks();
    TestSettledDates();
    if (failures) return EXIT_FAILURE;
    std::cout << "ftp listing tests passed\n";
}
