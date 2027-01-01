#pragma once

#include <cstdint>
#include <optional>
#include <string>

// What GitHub says about the newest release. Free of libnx and curl so that it
// can be tested on a host compiler.
namespace inst::update {
    struct Release {
        std::string version; // Without a leading "v".
        std::string url;
        std::string sha256;  // 64 lowercase hex digits.
        std::uint64_t size = 0;
        std::string notes;
    };

    // Compares numbers separated by dots; anything else is never newer.
    bool IsNewer(const std::string& candidate, const std::string& current);
    // Reads the answer of releases/latest. Empty unless the release has the app's
    // file, stored in the same repository, with its size and checksum.
    std::optional<Release> ParseRelease(const std::string& json, const std::string& repo);
}
