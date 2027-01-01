#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <set>
#include <optional>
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
        // As sent by the server. Plain LIST only fills it in for folders, as "L:"
        // and the text of the date.
        std::string modified;
    };

    struct Listing {
        std::vector<Entry> entries;
        std::size_t unparsedLines = 0;
    };

    // RFC 3659 machine listing, and the "ls -l" style output of plain LIST.
    Listing ParseMlsd(const std::string& body);
    Listing ParseUnixList(const std::string& body);

    struct TreeFolder {
        std::string path;
        std::vector<Entry> entries;
    };
    // Reads the output of "LIST -R" as it arrives. Not every server supports it
    // and some cut it short, so only folders that are certainly complete are
    // reported; the caller has to list the others.
    class RecursiveListParser {
    public:
        RecursiveListParser(const std::string& root, std::function<void(TreeFolder&&)> onFolder);
        // False when this is not a recursive listing of root.
        bool Feed(const char* data, std::size_t size);
        const std::string& Rejected() const { return rejected; } // The line that made Feed fail.
    private:
        struct Block { TreeFolder folder; bool clean = true; };
        bool ParseLine(const std::string& line);
        std::string top;
        std::function<void(TreeFolder&&)> report;
        std::set<std::string> known; // Folders that a parent has listed and that have not started.
        std::set<std::string> begun; // Folders that have started.
        std::string rest;
        std::string rejected;
        Block current;
        Block held;                  // Complete as soon as a later folder has entries.
        bool started = false;
        bool unnamed = false;        // Inside a block that does not say which folder it is.
        bool afterBlank = true;
        bool failed = false;
    };

    // Days since 1970, or nothing when the date is missing or not understood.
    std::optional<int> DayOf(const std::string& modified, std::int64_t now);
    // True when a folder date is at least two days old, whatever the time zone of
    // the server. Only then can the date show every later change, because files may
    // still be growing in a folder that was changed recently.
    bool IsSettledDate(const std::string& modified, std::int64_t now);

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
