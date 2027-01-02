#pragma once

#include <cstdint>
#include <string>
#include "util/ftp_client.hpp"
#include "util/ftp_localization.hpp"
#include "util/mod_store.hpp"

// Copies translations from the FTP server to the SD card.
namespace localInst {
    struct Job {
        inst::ftp::LocalizationPackage package;
        inst::ftp::LocalizationPlan plan;
        bool replace = true; // Earlier mods of the game are put aside first.
        std::uint64_t downgradeGame = 0; // Remove updates newer than this one.
        std::uint32_t downgradeVersion = 0;
    };

    // UI thread only, like the rest. Keeps what is installed on the SD card.
    inst::mods::Store& Store();
    // Blocks until the work has ended and shows the result.
    bool Install(const inst::ftp::Profile& profile, const Job& job);
    // Which language the player has to choose; empty when the notes do not say.
    std::string LanguageHint(const std::vector<std::string>& notes);
    bool Remove(const inst::mods::Package& package);
}
