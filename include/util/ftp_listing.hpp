#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// FTP path and directory-listing helpers. Free of curl and libnx so that they
// can be tested on a host compiler (tests/ftp_listing_tests.cpp).
namespace inst::ftp {
    struct Entry {
        std::string name;
        bool isDirectory = false;
        bool hasSize = false;
        std::uint64_t size = 0;
        bool isSymlink = false;
        std::string modified; // Only sent by machine listings.
    };

    struct Listing {
        std::vector<Entry> entries;
        std::size_t unparsedLines = 0;
    };

    // RFC 3659 machine listing, and the "ls -l" style output of plain LIST.
    Listing ParseMlsd(const std::string& body);
    Listing ParseUnixList(const std::string& body);

    // Folders first, then case-insensitive by name.
    void SortEntries(std::vector<Entry>& entries);

    bool IsInstallableName(const std::string& name);
    // Dotfiles plus NAS/desktop metadata such as Synology's @eaDir and #recycle.
    bool IsHiddenName(const std::string& name);

    // Absolute paths with single separators and no trailing slash (except "/").
    std::string NormalizePath(const std::string& path);
    std::string JoinPath(const std::string& directory, const std::string& name);
    std::string ParentPath(const std::string& path);
    std::string BaseName(const std::string& path);

    // Accepts "nas.local", "192.168.1.10", "[fe80::1]" or a pasted ftp:// URL.
    // Returns an empty string when the host is not usable.
    std::string NormalizeHost(const std::string& input);
    // Returns an empty string for an invalid host, port or path.
    std::string BuildUrl(const std::string& host, int port, const std::string& path, bool directory);

    std::string FormatSize(std::uint64_t bytes);
    // Shortens without splitting a UTF-8 sequence.
    std::string Ellipsize(const std::string& text, std::size_t maxCharacters);
}
