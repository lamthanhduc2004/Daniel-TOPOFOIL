#include "util/ftp_library.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <algorithm>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>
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
    CHECK(!ParseLibrary("TOPOFOIL-FTP-LIBRARY\t3\n" + text.substr(text.find('\n') + 1), r));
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
    CHECK(progress.Found().size() == 2);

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

static void TestScanHelpers()
{
    // 200 folders with one file each; every tenth folder is not readable.
    const FolderLister lister = [](const std::string& path, std::vector<Entry>& entries) -> Status {
        std::this_thread::sleep_for(std::chrono::microseconds(200));
        if (path == "/g") {
            for (int i = 0; i < 200; i++) entries.push_back(Dir("d" + std::to_string(i)));
            return {true, false, ""};
        }
        if (path.back() == '0') return {false, false, "denied", true};
        entries = {FileEntry("a.nsp")};
        return {true, false, ""};
    };
    std::atomic<int> calls{0};
    const FolderLister counting = [&](const std::string& path, std::vector<Entry>& entries) { calls++; return lister(path, entries); };
    // Refused at once, after some folders, or by an exception.
    const FolderLister refused = [&](const std::string& path, std::vector<Entry>&) -> Status { CHECK(path != "/g"); return {false, false, "too many users"}; };
    std::atomic<int> left{5};
    const FolderLister dropped = [&](const std::string& path, std::vector<Entry>& entries) -> Status {
        return left-- > 0 ? lister(path, entries) : Status{false, false, "connection lost"};
    };
    const FolderLister throwing = [](const std::string&, std::vector<Entry>&) -> Status { throw std::runtime_error("memory"); };
    for (const auto& helpers : std::vector<std::vector<FolderLister>>{{counting}, {refused}, {dropped}, {throwing}, {counting, dropped, throwing}}) {
        std::vector<LibraryFile> files;
        std::size_t unreadable = 0;
        ScanProgress progress;
        std::atomic<bool> cancel{false};
        CHECK(ScanFolders("/g", lister, files, unreadable, progress, cancel, helpers).ok);
        CHECK(files.size() == 180 && unreadable == 20 && progress.files == 180 && progress.Found().size() == 180);
        CHECK(std::is_sorted(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.path < b.path; }));
    }
    CHECK(calls > 0);

    std::vector<LibraryFile> files;
    std::size_t unreadable = 0;
    ScanProgress progress;
    std::atomic<bool> cancel{false};
    std::atomic<int> seen{0};
    const FolderLister canceling = [&](const std::string& path, std::vector<Entry>& entries) { if (++seen == 20) cancel = true; return lister(path, entries); };
    CHECK(ScanFolders("/g", canceling, files, unreadable, progress, cancel, {canceling}).canceled && seen < 30);
    cancel = false;
    // A wrong password is not tried a second time.
    CHECK(!ScanFolders("/g", throwing, files, unreadable, progress, cancel, {counting}).ok);
}

static void TestIncrementalScan()
{
    std::map<std::string, std::vector<Entry>> tree;
    const auto dated = [](const std::string& name, const std::string& date) { Entry e = Dir(name); e.modified = date; return e; };
    tree["/g"] = {dated("A", "20250101000000"), dated("A b", "20250101000000"), dated("New", "20260115000000"), dated("Sub", "20250101000000"), dated("Empty", "20250101000000")};
    tree["/g/A"] = {FileEntry("a.nsp")};
    tree["/g/A b"] = {FileEntry("ab.nsp")};
    tree["/g/New"] = {FileEntry("n.nsp")};
    tree["/g/Sub"] = {dated("DLC", "20250101000000"), FileEntry("s.nsp")};
    tree["/g/Sub/DLC"] = {FileEntry("d.nsp")};
    tree["/g/Empty"] = {};
    std::vector<std::string> read;
    const auto lister = [&](const std::string& path, std::vector<Entry>& entries) -> Status { read.push_back(path); entries = tree.at(path); return {true, false, ""}; };
    std::atomic<bool> cancel{false};
    const auto scan = [&](const Library* previous, std::int64_t now) {
        Library next = Sample();
        next.root = "/g";
        std::size_t unreadable = 0;
        ScanProgress progress;
        read.clear();
        CHECK(ScanFolders("/g", lister, next.files, unreadable, progress, cancel, {}, {previous, &next.folders, now}).ok);
        CHECK(progress.Found().size() == next.files.size() && progress.folders == next.folders.size());
        std::sort(read.begin(), read.end());
        // The next scan starts from the saved copy.
        Library loaded;
        CHECK(ParseLibrary(SerializeLibrary(next), loaded) && loaded.folders.size() == next.folders.size());
        return loaded;
    };
    using Paths = std::vector<std::string>;
    const std::int64_t now = 1768478400; // 2026-01-15 12:00 UTC
    const Library first = scan(nullptr, now);
    CHECK(read.size() == 7 && first.files.size() == 5 && first.folders.size() == 7);

    // Recently changed folders and those with subfolders are read again.
    const Library second = scan(&first, now + 60);
    CHECK((read == Paths{"/g", "/g/New", "/g/Sub"}));
    CHECK(second.files.size() == 5 && CompareLibraries(first, second).added + CompareLibraries(first, second).removed == 0);

    // A growing file is noticed, although its folder keeps the date.
    tree["/g/New"][0].size = 999;
    const Library later = scan(&second, now + 10 * 86400);
    CHECK((read == Paths{"/g", "/g/New", "/g/Sub"}));
    CHECK(CompareLibraries(second, later).changed == 1);
    scan(&later, now + 10 * 86400);
    CHECK((read == Paths{"/g", "/g/Sub"}));

    // Added, removed and renamed content.
    tree["/g/A"].push_back(FileEntry("a2.nsp"));
    tree["/g"][0].modified = "20260120000000";
    tree["/g"][1].name = "Renamed";
    tree["/g/Renamed"] = tree["/g/A b"];
    tree["/g/Sub/DLC"].clear();
    tree["/g/Sub"][0].modified = "20260120000000";
    const Library changed = scan(&later, now + 10 * 86400);
    CHECK((read == Paths{"/g", "/g/A", "/g/Renamed", "/g/Sub", "/g/Sub/DLC"}));
    const auto changes = CompareLibraries(later, changed);
    CHECK(changes.added == 2 && changes.removed == 2);
    CHECK(CompareLibraries(changed, scan(nullptr, now + 10 * 86400)).added == 0);

    // Helpers must also end when the last folders are skipped.
    tree["/g"] = {dated("A", "20250101000000"), dated("Renamed", "20250101000000")};
    const Library flat = scan(nullptr, now);
    for (int i = 0; i < 200; i++) {
        std::vector<LibraryFile> files;
        std::vector<LibraryFolder> folders;
        std::size_t unreadable = 0;
        ScanProgress progress;
        const FolderLister quiet = [&](const std::string& path, std::vector<Entry>& entries) -> Status { entries = tree.at(path); return {true, false, ""}; };
        CHECK(ScanFolders("/g", quiet, files, unreadable, progress, cancel, {quiet, quiet}, {&flat, &folders, now}).ok && files.size() == 3 && folders.size() == 3);
    }

    // Lists saved by earlier versions still load.
    Library old;
    CHECK(ParseLibrary("TOPOFOIL-FTP-LIBRARY\t1\nhost\tnas\nport\t21\nuser\t\nroot\t/g\nsynced\t5\nfile\t7\t\t/g/a.nsp\nend\t1\n", old));
    CHECK(old.files.size() == 1 && old.folders.empty() && old.fullScanAt == 0);
}

int main(int argc, char** argv)
{
    TestFormat();
    TestMatchingAndChanges();
    TestFolders();
    TestScan();
    TestScanHelpers();
    TestIncrementalScan();
    TestRetry();
    if (argc > 1) TestStorage(argv[1]);
    if (failures) return EXIT_FAILURE;
    std::cout << "ftp library tests passed\n";
}
