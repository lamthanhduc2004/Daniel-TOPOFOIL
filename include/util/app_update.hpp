#pragma once

#include <functional>
#include <optional>
#include <string>
#include "util/app_release.hpp"

// Replaces this app with a newer release from inst::config::updateRepo.
// Unlike other downloads these check the server's certificate.
namespace inst::update {
    enum class Result { Found, Current, Failed };

    // Blocking. A release that was found is kept for TakeFound().
    Result Check();
    std::optional<Release> TakeFound();
    void Cancel(); // Ends a running check; call before waiting for its thread.

    // Called several times per second, also while nothing arrives. False ends the transfer.
    using Progress = std::function<bool(std::uint64_t done, std::uint64_t total)>;
    // Downloads and verifies the release, puts it in place of the running app and
    // selects it as the next app to start. Returns an error text, empty if it worked.
    // The previous version stays next to it with ".old" added to its name.
    std::string Install(const Release& release, const Progress& progress);

    // Returns an error text. With a file the answer goes there, otherwise into text.
    std::string Fetch(const std::string& url, std::uint64_t limit, std::string* text, const std::string& file, std::string* sha256, const Progress& progress);
}
