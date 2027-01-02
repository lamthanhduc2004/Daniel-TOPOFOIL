#pragma once

#include <cstdint>
#include <string>
#include <map>
#include <vector>
#include "util/ftp_library.hpp"

// Translations and other changes to games that are copied to the SD card. Free of
// curl and libnx, see tests/ftp_localization_tests.cpp.
namespace inst::ftp {
    struct LocalizationPackage {
        std::string path; // The folder on the server.
        std::string name;
        std::vector<std::uint64_t> games;
        bool system = false; // Also changes the console itself, such as its font.
    };
    // The folders directly below one named "Viet Hoa", from the list of a scan.
    std::vector<LocalizationPackage> FindLocalizations(const Library& library);

    struct CopyFile {
        std::string source; // Absolute path on the server.
        std::string target; // Relative to the SD card, such as "atmosphere/contents/...".
        std::uint64_t size = 0;
    };
    struct LocalizationPlan {
        std::vector<CopyFile> files;
        std::vector<LibraryFile> packages;  // NSP files, usually the update it was made for.
        std::vector<std::string> notes;     // Instructions, which are the names of text files.
        std::vector<LibraryFile> texts;     // Text files that also say something inside.
        std::vector<std::string> unknown;   // Files without a known place.
        std::vector<std::uint64_t> games;
        std::vector<std::uint64_t> system;
        std::uint64_t bytes = 0;
        std::string version; // Of the update it was made for; empty when unknown.
    };
    // The language that the instructions say to choose, such as "Japanese", because a
    // translation takes the place of another language.
    struct LanguageChoice {
        std::string language; // Empty when unknown.
        bool console = false; // In the settings of the console instead of the game.
    };
    LanguageChoice FindLanguage(const std::vector<std::string>& notes);
    // UTF-8 from a text file, which Windows may have saved as UTF-16.
    std::string DecodeText(const std::vector<std::uint8_t>& data);

    // A multiple of 65536 after a "v", such as "v196608"; empty when there is none.
    std::string UpdateVersion(const std::string& name);

    // What an NSP in a package means for the console. Installed versions are by
    // title ID, as in ftp_bundle.hpp.
    enum class PackageNeed { Install, Downgrade, Installed };
    struct PackageCheck {
        PackageNeed need = PackageNeed::Install;
        std::uint64_t game = 0;      // 0 when unknown.
        bool update = false;
        std::uint32_t version = 0;
        std::uint32_t installed = 0; // Version of the update that is installed.
    };
    PackageCheck CheckPackage(const LibraryFile& file, const LocalizationPlan& plan, const std::map<std::uint64_t, std::uint32_t>& installed);

    // Decides where each file below the folder belongs.
    LocalizationPlan PlanLocalization(const std::string& folder, const std::vector<LibraryFile>& files);
}
