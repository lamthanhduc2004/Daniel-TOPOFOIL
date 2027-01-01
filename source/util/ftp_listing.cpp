#include "util/ftp_listing.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <limits>
#include <utility>

namespace inst::ftp {
    namespace {
        char LowerChar(char c)
        {
            return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        }

        std::string Lower(std::string value)
        {
            std::transform(value.begin(), value.end(), value.begin(), LowerChar);
            return value;
        }

        bool IsDigit(char c) { return c >= '0' && c <= '9'; }

        bool HasControlCharacter(const std::string& value)
        {
            return std::any_of(value.begin(), value.end(), [](char c) {
                const auto byte = static_cast<unsigned char>(c);
                return byte < 0x20 || byte == 0x7F;
            });
        }

        // A listing is untrusted input: a name must stay inside its folder.
        bool IsUsableName(const std::string& name)
        {
            return !name.empty() && name != "." && name != ".." &&
                name.find('/') == std::string::npos && !HasControlCharacter(name);
        }

        bool ParseSize(const std::string& text, std::uint64_t& out)
        {
            if (text.empty()) return false;
            std::uint64_t value = 0;
            for (char c : text) {
                if (!IsDigit(c)) return false;
                const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
                if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) return false;
                value = value * 10 + digit;
            }
            out = value;
            return true;
        }

        template<class F>
        void ForEachLine(const std::string& body, F callback)
        {
            std::size_t start = 0;
            while (start < body.size()) {
                std::size_t end = body.find('\n', start);
                if (end == std::string::npos) end = body.size();
                std::string line = body.substr(start, end - start);
                while (!line.empty() && line.back() == '\r') line.pop_back();
                if (!line.empty()) callback(line);
                start = end + 1;
            }
        }

        bool IsMonth(const std::string& token)
        {
            static const char* months[] = {"jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"};
            const std::string lower = Lower(token);
            return std::any_of(std::begin(months), std::end(months), [&](const char* month) { return lower == month; });
        }

        bool IsDay(const std::string& token)
        {
            std::uint64_t day = 0;
            return token.size() <= 2 && ParseSize(token, day) && day >= 1 && day <= 31;
        }

        bool IsTime(const std::string& token)
        {
            const auto colon = token.find(':');
            return colon != std::string::npos && colon >= 1 && colon <= 2 && token.size() >= colon + 3 &&
                std::all_of(token.begin(), token.end(), [](char c) { return IsDigit(c) || c == ':'; });
        }

        bool IsYear(const std::string& token)
        {
            return token.size() == 4 && std::all_of(token.begin(), token.end(), IsDigit);
        }

        bool IsIsoDate(const std::string& token)
        {
            if (token.size() != 10 || token[4] != '-' || token[7] != '-') return false;
            for (std::size_t i = 0; i < token.size(); i++)
                if (i != 4 && i != 7 && !IsDigit(token[i])) return false;
            return true;
        }

        // The target type of a symbolic link is unknown without another request.
        // Installable-looking names are treated as files, the rest as folders.
        void ApplySymlink(Entry& entry)
        {
            entry.isSymlink = true;
            entry.isDirectory = !IsInstallableName(entry.name);
            entry.hasSize = false;
            entry.size = 0;
        }

        bool ParseUnixLine(const std::string& line, Entry& out, bool& ignored)
        {
            ignored = false;
            const char type = line[0];
            if (Lower(line).rfind("total ", 0) == 0) {
                ignored = true;
                return false;
            }
            if (line.size() < 10 || (type != 'd' && type != '-' && type != 'l')) return false;

            struct Token { std::string text; std::size_t end; };
            std::vector<Token> tokens;
            std::size_t pos = 0;
            while (pos < line.size()) {
                while (pos < line.size() && line[pos] == ' ') pos++;
                if (pos >= line.size()) break;
                const std::size_t start = pos;
                while (pos < line.size() && line[pos] != ' ') pos++;
                tokens.push_back({line.substr(start, pos - start), pos});
            }

            // Owner and group names may contain spaces (domain accounts), so locate
            // the size by the date that follows it instead of by a fixed column.
            for (std::size_t i = 1; i + 2 < tokens.size(); i++) {
                std::uint64_t size = 0;
                if (!ParseSize(tokens[i].text, size)) continue;
                std::size_t last = 0;
                if (i + 3 < tokens.size() && IsMonth(tokens[i + 1].text) && IsDay(tokens[i + 2].text) &&
                    (IsTime(tokens[i + 3].text) || IsYear(tokens[i + 3].text)))
                    last = i + 3;
                else if (IsIsoDate(tokens[i + 1].text) && IsTime(tokens[i + 2].text))
                    last = i + 2;
                else
                    continue;

                // One separator, then the name verbatim: it may start with spaces.
                const std::size_t nameStart = tokens[last].end + 1;
                if (nameStart >= line.size()) return false;
                out = {};
                out.name = line.substr(nameStart);
                if (type == 'l') {
                    const auto arrow = out.name.find(" -> ");
                    if (arrow != std::string::npos) out.name.erase(arrow);
                    ApplySymlink(out);
                } else {
                    out.isDirectory = type == 'd';
                    out.hasSize = type == '-';
                    out.size = out.hasSize ? size : 0;
                    if (out.isDirectory) {
                        out.modified = "L:";
                        for (std::size_t j = i + 1; j <= last; j++) out.modified += (j > i + 1 ? " " : "") + tokens[j].text;
                    }
                }
                if (out.name == "." || out.name == "..") {
                    ignored = true;
                    return false;
                }
                return IsUsableName(out.name);
            }
            return false;
        }

        bool ParseMlsdLine(const std::string& line, Entry& out, bool& ignored)
        {
            ignored = false;
            // "fact=value;fact=value; name"
            const auto separator = line.find(' ');
            if (separator == std::string::npos || separator == 0) return false;
            const std::string facts = line.substr(0, separator);
            if (facts.back() != ';') return false;

            out = {};
            out.name = line.substr(separator + 1);
            bool hasType = false;
            bool symlink = false;
            std::size_t start = 0;
            while (start < facts.size()) {
                const auto end = facts.find(';', start);
                const std::string fact = facts.substr(start, end - start);
                start = end + 1;
                const auto equals = fact.find('=');
                if (equals == std::string::npos) continue;
                const std::string key = Lower(fact.substr(0, equals));
                const std::string value = Lower(fact.substr(equals + 1));
                if (key == "type") {
                    hasType = true;
                    if (value == "cdir" || value == "pdir") {
                        ignored = true;
                        return false;
                    }
                    out.isDirectory = value == "dir";
                    symlink = value.rfind("os.unix=slink", 0) == 0 || value.rfind("os.unix=symlink", 0) == 0;
                } else if (key == "size") {
                    out.hasSize = ParseSize(value, out.size);
                } else if (key == "modify" && !HasControlCharacter(value)) {
                    out.modified = value;
                }
            }
            if (!hasType) return false;
            if (symlink) ApplySymlink(out);
            if (out.isDirectory) {
                out.hasSize = false;
                out.size = 0;
            }
            if (out.name == "." || out.name == "..") {
                ignored = true;
                return false;
            }
            return IsUsableName(out.name);
        }

        template<class Parser>
        Listing ParseLines(const std::string& body, Parser parser)
        {
            Listing result;
            ForEachLine(body, [&](const std::string& line) {
                Entry entry;
                bool ignored = false;
                if (parser(line, entry, ignored)) result.entries.push_back(std::move(entry));
                else if (!ignored) result.unparsedLines++;
            });
            return result;
        }

        std::string PercentEncode(const std::string& value)
        {
            static const char hex[] = "0123456789ABCDEF";
            std::string encoded;
            encoded.reserve(value.size() * 3);
            for (char c : value) {
                const auto byte = static_cast<unsigned char>(c);
                const char lower = LowerChar(c);
                if ((lower >= 'a' && lower <= 'z') || IsDigit(c) || c == '-' || c == '.' || c == '_' || c == '~' || c == '/') {
                    encoded.push_back(c);
                } else {
                    encoded.push_back('%');
                    encoded.push_back(hex[byte >> 4]);
                    encoded.push_back(hex[byte & 0x0F]);
                }
            }
            return encoded;
        }
    }

    Listing ParseMlsd(const std::string& body) { return ParseLines(body, ParseMlsdLine); }
    Listing ParseUnixList(const std::string& body) { return ParseLines(body, ParseUnixLine); }

    RecursiveListParser::RecursiveListParser(const std::string& root, std::function<void(TreeFolder&&)> onFolder)
        : top(NormalizePath(root)), report(std::move(onFolder)), known{top}
    {
        this->current.folder.path = this->top;
    }

    bool RecursiveListParser::Feed(const char* data, std::size_t size)
    {
        this->rest.append(data, size);
        std::size_t start = 0;
        for (std::size_t end; !this->failed && (end = this->rest.find('\n', start)) != std::string::npos; start = end + 1) {
            std::string line = this->rest.substr(start, end - start);
            while (!line.empty() && line.back() == '\r') line.pop_back();
            this->failed = !this->ParseLine(line);
            if (this->failed) this->rejected = line;
        }
        this->rest.erase(0, start);
        // No name is this long; do not collect something else without end.
        if (this->rest.size() > 64U * 1024U) this->failed = true;
        return !this->failed;
    }

    bool RecursiveListParser::ParseLine(const std::string& line)
    {
        if (line.empty()) {
            this->afterBlank = true;
            return true;
        }
        const bool mayStart = this->afterBlank;
        this->afterBlank = false;
        Entry entry;
        bool ignored = false;
        if (ParseUnixLine(line, entry, ignored)) {
            if (this->unnamed) return true;
            // The output may end early, in the middle of the last folder that has
            // entries. Empty ones can also mean that a folder is not readable.
            if (this->current.folder.entries.empty() && !this->held.folder.entries.empty()) {
                if (this->held.clean) this->report(std::move(this->held.folder));
                this->held = {};
            }
            if (entry.isDirectory && !entry.isSymlink) this->known.insert(JoinPath(this->current.folder.path, entry.name));
            this->current.folder.entries.push_back(std::move(entry));
            return true;
        }
        if (ignored) return true;
        if (!mayStart || line.back() != ':') {
            this->current.clean = false;
            return true;
        }
        std::string name = line.substr(0, line.size() - 1);
        if (name.rfind("./", 0) == 0) name.erase(0, 2);
        const std::string path = name == "." || name.empty() ? this->top : name.front() == '/' ? NormalizePath(name) : JoinPath(this->top, name);
        // Some servers lose names with brackets and name the parent instead. Those folders
        // are not reported, so the caller reads them one by one.
        if ((path == this->top && (this->started || !this->current.folder.entries.empty())) || this->begun.count(path) != 0) {
            this->unnamed = true;
            return true;
        }
        // Paths written in an unexpected way must not end up in the list.
        if (this->known.erase(path) == 0) {
            // A NAS may send its metadata folders without listing them first.
            for (std::string part = path; part.size() > this->top.size(); part = ParentPath(part)) {
                if (!IsHiddenName(BaseName(part))) continue;
                this->unnamed = true;
                return true;
            }
            return false;
        }
        this->begun.insert(path);
        this->started = true;
        this->unnamed = false;
        if (!this->current.folder.entries.empty()) this->held = std::move(this->current);
        this->current = {};
        this->current.folder.path = path;
        return true;
    }

    std::optional<int> DayOf(const std::string& modified, std::int64_t now)
    {
        using namespace std::chrono;
        const auto number = [&](std::size_t start, std::size_t length) {
            int value = 0;
            for (std::size_t i = start; i < start + length; i++) {
                if (i >= modified.size() || !IsDigit(modified[i])) return -1;
                value = value * 10 + (modified[i] - '0');
            }
            return value;
        };
        const sys_days today = floor<days>(sys_seconds{seconds{now}});
        year_month_day date{};
        if (modified.rfind("L:", 0) != 0) {
            // 20240131235959
            if (number(0, 14 < modified.size() ? 14 : modified.size()) == -1 || modified.size() < 14) return {};
            date = year{number(0, 4)} / month{static_cast<unsigned>(number(4, 2))} / day{static_cast<unsigned>(number(6, 2))};
        } else if (modified.size() > 12 && modified[6] == '-') {
            // L:2024-01-31 23:59
            date = year{number(2, 4)} / month{static_cast<unsigned>(number(7, 2))} / day{static_cast<unsigned>(number(10, 2))};
        } else {
            // L:Jan 31 2024 or, for recent dates, L:Jan 31 23:59
            const auto first = modified.find(' ');
            const auto second = modified.find(' ', first == std::string::npos ? first : first + 1);
            if (second == std::string::npos) return {};
            static const std::string months = "janfebmaraprmayjunjulaugsepoctnovdec";
            const auto month_ = months.find(Lower(modified.substr(2, first - 2)));
            if (month_ == std::string::npos) return {};
            const month_day monthDay = month{static_cast<unsigned>(month_ / 3 + 1)} / day{static_cast<unsigned>(number(first + 1, second - first - 1))};
            const std::string last = modified.substr(second + 1);
            if (IsYear(last)) {
                date = year{number(second + 1, 4)} / monthDay;
            } else {
                date = year_month_day{today}.year() / monthDay;
                if (date.ok() && sys_days{date} > today + days{2}) date = (date.year() - years{1}) / monthDay;
            }
        }
        if (!date.ok()) return {};
        return static_cast<int>(sys_days{date}.time_since_epoch().count());
    }

    bool IsSettledDate(const std::string& modified, std::int64_t now)
    {
        const auto day = DayOf(modified, now);
        return day && now / 86400 - *day > 2;
    }

    void SortEntries(std::vector<Entry>& entries)
    {
        std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
            if (a.isDirectory != b.isDirectory) return a.isDirectory;
            const std::string left = Lower(a.name);
            const std::string right = Lower(b.name);
            return left != right ? left < right : a.name < b.name;
        });
    }

    bool IsInstallableName(const std::string& name)
    {
        const auto dot = name.rfind('.');
        if (dot == std::string::npos || dot == 0) return false;
        const std::string extension = Lower(name.substr(dot));
        return extension == ".nsp" || extension == ".nsz" || extension == ".xci" || extension == ".xcz";
    }

    bool IsHiddenName(const std::string& name)
    {
        if (name.empty() || name.front() == '.') return true;
        const std::string lower = Lower(name);
        return lower == "@eadir" || lower == "#recycle" || lower == "#snapshot" || lower == "@tmp" ||
            lower == "$recycle.bin" || lower == "system volume information";
    }

    std::string NormalizePath(const std::string& path)
    {
        std::vector<std::string> parts;
        std::size_t start = 0;
        while (start <= path.size()) {
            std::size_t end = path.find('/', start);
            if (end == std::string::npos) end = path.size();
            const std::string part = path.substr(start, end - start);
            if (part == "..") {
                if (!parts.empty()) parts.pop_back();
            } else if (!part.empty() && part != ".") {
                parts.push_back(part);
            }
            start = end + 1;
        }
        std::string normalized;
        for (const auto& part : parts) normalized += "/" + part;
        return normalized.empty() ? "/" : normalized;
    }

    std::string JoinPath(const std::string& directory, const std::string& name)
    {
        return NormalizePath(directory + "/" + name);
    }

    std::string ParentPath(const std::string& path)
    {
        const std::string normalized = NormalizePath(path);
        const auto slash = normalized.rfind('/');
        return slash == 0 ? "/" : normalized.substr(0, slash);
    }

    std::string BaseName(const std::string& path)
    {
        const std::string normalized = NormalizePath(path);
        return normalized.substr(normalized.rfind('/') + 1);
    }

    std::string NormalizeHost(const std::string& input)
    {
        const auto first = input.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return "";
        std::string host = input.substr(first, input.find_last_not_of(" \t\r\n") - first + 1);
        const auto scheme = host.find("://");
        if (scheme != std::string::npos) {
            const std::string name = Lower(host.substr(0, scheme));
            if (name != "ftp" && name != "ftps") return "";
            host.erase(0, scheme + 3);
        }
        const auto slash = host.find('/');
        if (slash != std::string::npos) host.erase(slash);

        if (!host.empty() && host.front() == '[') {
            if (host.back() != ']') return "";
            host = host.substr(1, host.size() - 2);
        }
        const bool ipv6 = std::count(host.begin(), host.end(), ':') >= 2;
        // Ports have their own field; credentials are never read from the host.
        if (host.empty() || (!ipv6 && host.find(':') != std::string::npos)) return "";
        const bool valid = std::all_of(host.begin(), host.end(), [ipv6](char c) {
            const char lower = LowerChar(c);
            if (ipv6) return IsDigit(c) || (lower >= 'a' && lower <= 'f') || c == ':' || c == '.';
            return IsDigit(c) || (lower >= 'a' && lower <= 'z') || c == '.' || c == '-' || c == '_';
        });
        return valid ? host : "";
    }

    std::string BuildUrl(const std::string& host, int port, const std::string& path, bool directory)
    {
        const std::string normalizedHost = NormalizeHost(host);
        if (normalizedHost.empty() || port < 1 || port > 65535 || HasControlCharacter(path)) return "";
        const std::string normalizedPath = NormalizePath(path);
        if (!directory && normalizedPath == "/") return "";

        std::string url = "ftp://";
        url += normalizedHost.find(':') == std::string::npos ? normalizedHost : "[" + normalizedHost + "]";
        url += ":" + std::to_string(port) + "/";
        // An encoded leading slash makes the path absolute rather than relative to
        // the login folder. A trailing slash asks curl for a folder listing.
        url += "%2F" + PercentEncode(normalizedPath.substr(1));
        if (directory) url += "/";
        return url;
    }

    std::string FormatSize(std::uint64_t bytes)
    {
        static const char* units[] = {"B", "KB", "MB", "GB", "TB"};
        double value = static_cast<double>(bytes);
        std::size_t unit = 0;
        while (value >= 1024.0 && unit + 1 < std::size(units)) {
            value /= 1024.0;
            unit++;
        }
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), unit == 0 ? "%.0f %s" : "%.1f %s", value, units[unit]);
        return buffer;
    }

    std::string Ellipsize(const std::string& text, std::size_t maxCharacters)
    {
        if (maxCharacters < 4) return text;
        std::size_t characters = 0;
        std::size_t cut = text.size();
        for (std::size_t i = 0; i < text.size(); i++) {
            if ((static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) continue;
            if (characters == maxCharacters - 3) cut = i;
            characters++;
        }
        return characters <= maxCharacters ? text : text.substr(0, cut) + "...";
    }
}
