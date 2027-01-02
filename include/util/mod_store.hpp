#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

// Puts files of a translation or mod on the SD card and takes them away again.
// Free of libnx, see tests/mod_store_tests.cpp.
namespace inst::mods {
    struct File {
        std::string target; // Relative to the SD card.
        std::uint64_t size = 0;
    };

    // One installed package. What it replaced is kept until it is removed, also
    // when that belongs to an earlier package.
    struct Package {
        int number = 0; // Order of installation.
        std::string name;
        std::string source; // Folder on the server.
        std::int64_t installedAt = 0;
        std::vector<std::uint64_t> titles;
        std::vector<File> files;
        std::vector<std::string> saved; // Earlier files that were moved away.
        bool replace = false; // All earlier files of its titles, not only those with the same name.
        enum class State { Done, Installing, Removing } state = State::Done;
    };

    class Store {
    public:
        // Called with the number of files handled so far.
        using Progress = std::function<void(std::size_t done, std::size_t total)>;

        // "sdmc:" and the folder for records and earlier files, which must be on
        // the same card.
        Store(std::string card, std::string folder);

        // Completes what was interrupted, for example by an empty battery, and reads
        // the records. Throws std::runtime_error, like the calls below.
        void Load();
        const std::vector<Package>& Packages() const { return packages; }
        const Package* Find(const std::string& source) const;

        // Downloads go here first, so that a canceled one changes nothing.
        std::string IncomingPath(const std::string& target) const;
        void ClearIncoming();
        // Creates the folders above a file.
        void MakeParent(const std::string& path);

        // Files already in use by the same titles, without cheats and settings.
        std::vector<std::string> ExistingFiles(const std::vector<File>& files) const;
        // Moves the incoming files to their places. With package.replace, all files from
        // ExistingFiles are moved away, otherwise only those with the same name.
        // Replaces an earlier installation of the same source.
        void Install(Package package, const Progress& progress);
        // Puts back what was there before. Returns the number of files that were
        // left alone because they have been changed since.
        std::size_t Remove(int number, const Progress& progress);

    private:
        std::string card;
        std::string folder;
        std::vector<Package> packages; // By number.
        std::string lastParent;

        std::string recordPath(int number) const;
        std::string savedPath(int number, const std::string& target) const;
        std::string livePath(const std::string& target) const { return card + "/" + target; }
        void move(const std::string& from, const std::string& to);
        void write(const Package& package);
        void finishInstall(Package& package, const Progress& progress);
        std::size_t finishRemove(int number, const Progress& progress);
        void removeEmptyFolders(const std::vector<std::string>& targets);
    };
}
