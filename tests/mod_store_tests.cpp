#include "util/mod_store.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>

using namespace inst::mods;
namespace fs = std::filesystem;

namespace {
    int failures = 0;
    void Check(bool condition, int line)
    {
        if (condition) return;
        std::cerr << "line " << line << ": check failed\n";
        failures++;
    }

    std::string card;
    const std::string game = "atmosphere/contents/0100AAAABBBB0000/";

    void Put(const std::string& path, const std::string& text)
    {
        fs::create_directories(fs::path(path).parent_path());
        std::ofstream(path, std::ios::binary) << text;
    }

    // Everything outside the store: path to contents.
    std::map<std::string, std::string> Card()
    {
        std::map<std::string, std::string> files;
        for (const auto& item : fs::recursive_directory_iterator(card)) {
            const std::string path = item.path().generic_string().substr(card.size() + 1);
            if (path.rfind("store", 0) == 0) continue;
            if (!item.is_regular_file()) {
                if (fs::is_empty(item.path())) files[path + "/"] = "empty";
                continue;
            }
            std::ostringstream text;
            text << std::ifstream(item.path(), std::ios::binary).rdbuf();
            files[path] = text.str();
        }
        return files;
    }

    Package Incoming(Store& store, const std::string& source, bool replace, const std::map<std::string, std::string>& files)
    {
        Package package;
        package.name = package.source = source;
        package.replace = replace;
        for (const auto& [target, text] : files) {
            Put(store.IncomingPath(target), text);
            package.files.push_back({target, text.size()});
        }
        return package;
    }

    void Reset()
    {
        fs::remove_all(card);
        fs::create_directories(card + "/atmosphere/contents");
        fs::create_directories(card + "/switch");
        Put(card + "/atmosphere/keep.txt", "k");
        Put(card + "/switch/keep.nro", "k");
        Put(card + "/" + game + "romfs/a", "first a");
        Put(card + "/" + game + "romfs/deep/old", "first old");
        Put(card + "/" + game + "cheats/x.txt", "cheat");
    }
    struct Stop {};
}
#define CHECK(condition) Check((condition), __LINE__)

static void TestInstallAndRemove(bool replace)
{
    Reset();
    const auto before = Card();
    Store store(card, card + "/store");
    store.Load();
    store.Install(Incoming(store, "one", replace, {{game + "romfs/A", "one a"}, {game + "romfs/new/b", "one b"}, {"switch/port/data", "d"}}), {});
    auto now = Card();
    CHECK(now.count(game + "romfs/deep/old") == (replace ? 0 : 1));
    CHECK(now[game + "romfs/new/b"] == "one b" && now["switch/port/data"] == "d" && now[game + "cheats/x.txt"] == "cheat");
    Store again(card, card + "/store");
    again.Load();
    CHECK(again.Packages().size() == 1 && again.Find("one") != nullptr && again.Packages()[0].files.size() == 3);
    CHECK(again.Remove(again.Find("one")->number, {}) == 0);
    CHECK(Card() == before);
    CHECK(again.Packages().empty());
    CHECK(fs::is_empty(card + "/store"));
}

// Packages can be removed in any order.
static void TestLayers(const std::vector<std::string>& order, bool replace)
{
    Reset();
    const auto before = Card();
    Store store(card, card + "/store");
    store.Load();
    std::map<std::string, std::map<std::string, std::string>> after;
    store.Install(Incoming(store, "one", replace, {{game + "romfs/a", "one"}, {game + "romfs/only1", "1"}}), {});
    after["one"] = Card();
    store.Install(Incoming(store, "two", replace, {{game + "romfs/a", "two two"}, {game + "romfs/only2", "2"}}), {});
    store.Install(Incoming(store, "three", replace, {{game + "romfs/a", "three 3 3 3"}, {game + "romfs/only1", "31"}}), {});
    for (std::size_t i = 0; i < order.size(); i++) {
        CHECK(store.Remove(store.Find(order[i])->number, {}) == 0);
        if (i == 1 && order[2] == "one") CHECK(Card() == after["one"]);
    }
    CHECK(Card() == before);
    CHECK(fs::is_empty(card + "/store"));
}

// Stops after every possible step and goes on with a new store.
static void TestInterruption(bool replace)
{
    for (std::size_t stop = 1; stop < 8; stop++) {
        Reset();
        const auto before = Card();
        Store store(card, card + "/store");
        store.Load();
        const auto interrupt = [&](std::size_t done, std::size_t) { if (done == stop) throw Stop{}; };
        try { store.Install(Incoming(store, "one", replace, {{game + "romfs/a", "one"}, {game + "romfs/b", "b"}, {game + "exefs/main", "m"}}), interrupt); } catch (const Stop&) {}
        Store second(card, card + "/store");
        second.Load();
        auto now = Card();
        CHECK(now[game + "romfs/a"] == "one" && now[game + "romfs/b"] == "b" && now[game + "exefs/main"] == "m");
        CHECK(now.count(game + "romfs/deep/old") == (replace ? 0 : 1));
        try { second.Remove(1, interrupt); } catch (const Stop&) {}
        Store third(card, card + "/store");
        third.Load();
        CHECK(third.Packages().empty());
        CHECK(Card() == before);
    }
}

static void TestInterruptedLayers()
{
    for (std::size_t stop = 1; stop < 6; stop++) {
        Reset();
        const auto before = Card();
        Store store(card, card + "/store");
        store.Load();
        store.Install(Incoming(store, "one", true, {{game + "romfs/a", "one"}, {game + "romfs/only1", "1"}}), {});
        store.Install(Incoming(store, "two", true, {{game + "romfs/a", "two two"}}), {});
        const auto both = Card();
        try { store.Remove(store.Find("one")->number, [&](std::size_t done, std::size_t) { if (done == stop) throw Stop{}; }); } catch (const Stop&) {}
        Store second(card, card + "/store");
        second.Load();
        CHECK(second.Packages().size() == 1 && Card() == both);
        second.Remove(second.Find("two")->number, {});
        CHECK(Card() == before);
    }
}

static void TestChanges()
{
    Reset();
    Store store(card, card + "/store");
    store.Load();
    // An incomplete download changes nothing.
    const auto before = Card();
    auto broken = Incoming(store, "one", true, {{game + "romfs/a", "one"}});
    broken.files[0].size++;
    bool failed = false;
    try { store.Install(broken, {}); } catch (const std::runtime_error&) { failed = true; }
    CHECK(failed && Card() == before && store.Packages().empty());
    store.ClearIncoming();

    store.Install(Incoming(store, "one", true, {{game + "romfs/a", "one"}, {game + "romfs/b", "b"}}), {});
    // Installing again replaces the earlier one.
    store.Install(Incoming(store, "one", true, {{game + "romfs/a", "one newer"}}), {});
    CHECK(store.Packages().size() == 1 && Card()[game + "romfs/a"] == "one newer" && Card().count(game + "romfs/b") == 0);
    // The user has copied another file in the meantime.
    Put(card + "/" + game + "romfs/a", "by hand");
    CHECK(store.Remove(store.Packages()[0].number, {}) == 1);
    CHECK(Card()[game + "romfs/a"] == "by hand" && Card()[game + "romfs/deep/old"] == "first old");
    CHECK(store.ExistingFiles({{game + "romfs/zzz", 1}}).size() == 2);
    CHECK(store.ExistingFiles({{game + "cheats/zzz", 1}}).empty());
}

// Atmosphere adds a file of its own when the game starts.
static void TestGenerated()
{
    const std::string other = "atmosphere/contents/0100CCCCDDDD0000/";
    Reset();
    Store store(card, card + "/store");
    store.Load();
    const auto before = Card();
    store.Install(Incoming(store, "one", true, {{other + "romfs/a", "one"}}), {});
    Put(card + "/" + other + "romfs_metadata.bin", "made");
    CHECK(store.ExistingFiles({{other + "romfs/a", 3}}).size() == 1);
    CHECK(store.Remove(store.Packages()[0].number, {}) == 0);
    CHECK(Card() == before);
    // It stays while another mod is there.
    Put(card + "/" + game + "romfs_metadata.bin", "made");
    store.Install(Incoming(store, "two", false, {{game + "romfs/zzz", "two"}}), {});
    store.Remove(store.Packages()[0].number, {});
    CHECK(Card().count(game + "romfs_metadata.bin") == 1);
}

int main(int, char** arguments)
{
    card = fs::path(std::string(arguments[1]) + ".card").generic_string();
    for (const bool replace : {true, false}) {
        TestInstallAndRemove(replace);
        for (const auto& order : std::vector<std::vector<std::string>>{{"three", "two", "one"}, {"one", "two", "three"}, {"two", "three", "one"}, {"two", "one", "three"}, {"one", "three", "two"}, {"three", "one", "two"}})
            TestLayers(order, replace);
        TestInterruption(replace);
    }
    TestInterruptedLayers();
    TestChanges();
    TestGenerated();
    fs::remove_all(card);
    if (failures == 0) std::cout << "mod store tests passed\n";
    return failures == 0 ? 0 : 1;
}
