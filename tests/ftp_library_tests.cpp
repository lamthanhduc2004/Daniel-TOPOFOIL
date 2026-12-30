#include "util/ftp_library.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>

using namespace inst::ftp;

namespace {
    int failures = 0;
    void Check(bool condition, int line)
    {
        if (condition) return;
        std::cerr << "line " << line << ": check failed\n";
        failures++;
    }

    Library Sample()
    {
        Library l;
        l.host = "nas";
        l.port = 2121;
        l.username = "reader";
        l.root = "/games";
        l.syncedAt = 1798620000;
        l.files = {
            {"/games/a.nsp", true, 5368709121ULL, "20260101000000"},
            {"/games/rpg/b \xC3\xB2.xci", true, 10, ""},
            {"/games/rpg/dlc/c.nsz", false, 0, ""}
        };
        return l;
    }

    Entry Dir(const std::string& name) { Entry e; e.name = name; e.isDirectory = true; return e; }
    Entry FileEntry(const std::string& name) { Entry e; e.name = name; e.hasSize = true; e.size = 1; return e; }
}
#define CHECK(condition) Check((condition), __LINE__)

static void TestFormat()
{
    const Library l = Sample();
    const std::string text = SerializeLibrary(l);
    Library r;
    CHECK(ParseLibrary(text, r));
    CHECK(r.host == l.host && r.port == l.port && r.username == l.username && r.root == l.root && r.syncedAt == l.syncedAt);
    CHECK(r.files.size() == 3 && r.files[0].size == 5368709121ULL && r.files[0].modified == "20260101000000");
    CHECK(r.files.size() == 3 && r.files[1].path == "/games/rpg/b \xC3\xB2.xci" && !r.files[2].hasSize);
    CHECK(SerializeLibrary(r) == text);

    // Every truncation must be rejected and leave the previous value alone.
    for (std::size_t i = 0; i < text.size(); i++) {
        Library kept = l;
        CHECK(!ParseLibrary(text.substr(0, i), kept) && kept.files.size() == 3);
    }
    CHECK(!ParseLibrary(text + "x\n", r));
    CHECK(!ParseLibrary("TOPOFOIL-FTP-LIBRARY\t2\n" + text.substr(text.find('\n') + 1), r));
}

static void TestMatchingAndChanges()
{
    const Library l = Sample();
    Profile p;
    p.host = "NAS"; p.port = 2121; p.username = "reader"; p.path = "/games/";
    CHECK(LibraryMatches(l, p));
    auto q = p; q.path = "/"; CHECK(!LibraryMatches(l, q));
    q = p; q.username = "x"; CHECK(!LibraryMatches(l, q));
    q = p; q.port = 21; CHECK(!LibraryMatches(l, q));
    q = p; q.host = "nas2"; CHECK(!LibraryMatches(l, q));
    CHECK(!LibraryMatches(Library{}, Profile{}));

    Library n = l;
    CHECK(CompareLibraries(l, n).added == 0 && CompareLibraries(l, n).removed == 0 && CompareLibraries(l, n).changed == 0);
    n.files[0].size++;
    n.files.erase(n.files.begin() + 1);
    n.files.push_back({"/games/z.nsp", true, 1, ""});
    const auto c = CompareLibraries(l, n);
    CHECK(c.added == 1 && c.removed == 1 && c.changed == 1);
}

static void TestFolders()
{
    const Library l = Sample();
    auto e = ListLibraryFolder(l, "/games");
    CHECK(e.size() == 2 && e[0].name == "rpg" && e[0].isDirectory && e[1].name == "a.nsp" && e[1].size == 5368709121ULL);
    e = ListLibraryFolder(l, "/games/rpg");
    CHECK(e.size() == 2 && e[0].name == "dlc" && e[1].name == "b \xC3\xB2.xci");
    e = ListLibraryFolder(l, "/");
    CHECK(e.size() == 1 && e[0].name == "games" && e[0].isDirectory);
    CHECK(ListLibraryFolder(l, "/game").empty());
}

static void TestScan()
{
    std::map<std::string, std::vector<Entry>> tree;
    Entry loop = Dir("loop");
    loop.isSymlink = true;
    tree["/g"] = {Dir("sub"), Dir("@eaDir"), Dir("locked"), loop, FileEntry("z.nsp"), FileEntry("readme.txt")};
    tree["/g/sub"] = {FileEntry("a.xcz")};
    tree["/g/@eaDir"] = {FileEntry("hidden.nsp")};
    const auto lister = [&](const std::string& path, std::vector<Entry>& entries) -> Status {
        const auto found = tree.find(path);
        if (found == tree.end()) return {false, false, "denied", true};
        entries = found->second;
        return {true, false, ""};
    };
    std::vector<LibraryFile> files;
    std::size_t unreadable = 0;
    ScanProgress progress;
    std::atomic<bool> cancel{false};
    CHECK(ScanFolders("/g", lister, files, unreadable, progress, cancel).ok);
    CHECK(files.size() == 2 && files[0].path == "/g/sub/a.xcz" && files[1].path == "/g/z.nsp");
    CHECK(unreadable == 1 && progress.folders == 2 && progress.files == 2);
    CHECK(!ScanFolders("/missing", lister, files, unreadable, progress, cancel).ok);

    // A lost connection must fail the whole scan, not look like removed files.
    const auto flaky = [&](const std::string& path, std::vector<Entry>& entries) -> Status {
        if (path == "/g/sub") return {false, false, "timeout"};
        return lister(path, entries);
    };
    CHECK(!ScanFolders("/g", flaky, files, unreadable, progress, cancel).ok);
    // A folder that always contains itself ends at the depth limit.
    const auto endless = [&](const std::string&, std::vector<Entry>& entries) -> Status {
        entries = {Dir("again")};
        return {true, false, ""};
    };
    CHECK(ScanFolders("/", endless, files, unreadable, progress, cancel).ok);
    cancel = true;
    CHECK(ScanFolders("/g", lister, files, unreadable, progress, cancel).canceled);
}

static void TestRetry()
{
    ScanProgress progress;
    std::atomic<bool> cancel{false};
    int calls = 0;
    const auto failing = [&](bool transient, int succeedAt) {
        calls = 0;
        return [&calls, transient, succeedAt](int retry) -> Status {
            calls++;
            if (retry == succeedAt) return {true, false, ""};
            Status s{false, false, "x"};
            s.transient = transient;
            return s;
        };
    };
    CHECK(RetryTransient({1, 1, 1}, failing(true, 2), progress, cancel).ok && calls == 3 && progress.retry == 0);
    CHECK(!RetryTransient({1, 1}, failing(true, 9), progress, cancel).ok && calls == 3);
    CHECK(!RetryTransient({1, 1}, failing(false, 1), progress, cancel).ok && calls == 1);
    CHECK(!RetryTransient({}, failing(true, 1), progress, cancel).ok && calls == 1);
    cancel = true;
    CHECK(RetryTransient({60000}, failing(true, 1), progress, cancel).canceled && calls == 1);
}

static void TestStorage(const std::string& file)
{
    const auto clean = [&] { for (const char* s : {"", ".tmp", ".bak"}) std::remove((file + s).c_str()); };
    clean();
    Library r;
    CHECK(!LoadLibrary(r, file));
    Library l = Sample();
    CHECK(SaveLibrary(l, file) && LoadLibrary(r, file) && r.files.size() == 3);
    l.files.pop_back();
    CHECK(SaveLibrary(l, file) && LoadLibrary(r, file) && r.files.size() == 2);
    CHECK(!std::ifstream(file + ".tmp") && !std::ifstream(file + ".bak"));

    // Stopped after moving the old file away: the new or the old copy loads.
    std::rename(file.c_str(), (file + ".bak").c_str());
    CHECK(LoadLibrary(r, file) && r.files.size() == 2);
    std::ofstream(file + ".tmp") << "TOPOFOIL-FTP-LIBRARY\t1\nhost\tn";
    CHECK(LoadLibrary(r, file) && r.files.size() == 2);
    CHECK(SaveLibrary(Sample(), file) && LoadLibrary(r, file) && r.files.size() == 3);
    CHECK(!SaveLibrary(l, file + "-missing-folder/x"));
    clean();
}

int main(int argc, char** argv)
{
    TestFormat();
    TestMatchingAndChanges();
    TestFolders();
    TestScan();
    TestRetry();
    if (argc > 1) TestStorage(argv[1]);
    if (failures) return EXIT_FAILURE;
    std::cout << "ftp library tests passed\n";
}
