#include "util/ftp_titles.hpp"

#include <algorithm>
#include <cctype>
#include <vector>
#include "util/ftp_listing.hpp"

namespace inst::ftp {
    namespace {
        bool IsHex(char c) { return std::isxdigit(static_cast<unsigned char>(c)) != 0; }

        std::string FindVersion(const std::string& name)
        {
            for (std::size_t i = 0; i + 3 < name.size(); i++) {
                if ((name[i] != '[' && name[i] != '(') || (name[i + 1] != 'v' && name[i + 1] != 'V')) continue;
                std::size_t end = i + 2;
                while (end < name.size() && name[end] >= '0' && name[end] <= '9') end++;
                if (end > i + 2 && end < name.size() && (name[end] == ']' || name[end] == ')')) return name.substr(i + 2, end - i - 2);
            }
            return "";
        }

        struct Glyph { std::size_t size; std::size_t columns; };

        Glyph GlyphAt(const std::string& text, std::size_t pos)
        {
            std::size_t end = pos + 1;
            while (end < text.size() && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) end++;
            const auto lead = static_cast<unsigned char>(text[pos]);
            // U+3000 and above, which covers kana, CJK, hangul and full-width forms.
            return {end - pos, lead >= 0xE3 ? 2U : 1U};
        }

        std::size_t CountColumns(const std::string& text)
        {
            std::size_t columns = 0;
            for (std::size_t i = 0; i < text.size();) {
                const Glyph glyph = GlyphAt(text, i);
                columns += glyph.columns;
                i += glyph.size;
            }
            return columns;
        }

        std::string TakeColumns(const std::string& text, std::size_t columns)
        {
            std::size_t used = 0;
            std::size_t end = 0;
            while (end < text.size()) {
                const Glyph glyph = GlyphAt(text, end);
                if (used + glyph.columns > columns) break;
                used += glyph.columns;
                end += glyph.size;
            }
            return text.substr(0, end);
        }
    }

    bool IsCartridge(const std::string& path)
    {
        const auto dot = path.rfind('.');
        std::string extension = dot == std::string::npos ? "" : path.substr(dot);
        for (char& c : extension) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return extension == ".xci" || extension == ".xcz";
    }

    PackageId IdentifyPackage(const std::string& path)
    {
        PackageId id;
        const std::string name = BaseName(path);
        for (std::size_t start = 0; start < name.size();) {
            if (!IsHex(name[start])) {
                start++;
                continue;
            }
            std::size_t end = start;
            while (end < name.size() && IsHex(name[end])) end++;
            if (end - start == 16 && name.compare(start, 2, "01") == 0) {
                id.titleId = std::stoull(name.substr(start, 16), nullptr, 16);
                break;
            }
            start = end;
        }
        if (id.titleId == 0) return id;
        const std::uint64_t type = id.titleId & 0xFFF;
        id.kind = type == 0 ? PackageKind::Game : type == 0x800 ? PackageKind::Update : PackageKind::Dlc;
        // DLC IDs start 0x1000 above the ID of their game.
        id.baseTitleId = id.kind == PackageKind::Dlc ? (id.titleId ^ 0x1000) & ~0xFFFULL : id.titleId & ~0xFFFULL;
        id.version = FindVersion(name);
        return id;
    }

    std::string PackageTitle(const std::string& path, const TitleLookup& lookup)
    {
        const PackageId id = IdentifyPackage(path);
        std::string name;
        if (id.kind == PackageKind::Unknown) return BaseName(path);
        if (id.kind == PackageKind::Dlc && lookup(id.titleId, name) && !name.empty()) return name + " [DLC]";
        if (!lookup(id.baseTitleId, name) || name.empty()) return BaseName(path);
        if (id.kind == PackageKind::Update) return name + (id.version.empty() ? " [Update]" : " [Update v" + id.version + "]");
        if (id.kind == PackageKind::Dlc) return name + " [DLC " + std::to_string(id.titleId & 0xFFF) + "]";
        return name;
    }

    std::string WithoutVietnameseMarks(const std::string& text)
    {
        struct Letter { char16_t code; char plain; };
        static constexpr Letter kLetters[] = {
            {0xC0,'A'},{0xC1,'A'},{0xC2,'A'},{0xC3,'A'},{0xC8,'E'},{0xC9,'E'},{0xCA,'E'},{0xCC,'I'},{0xCD,'I'},{0xD2,'O'},{0xD3,'O'},{0xD4,'O'},{0xD5,'O'},{0xD9,'U'},{0xDA,'U'},{0xDD,'Y'},
            {0xE0,'a'},{0xE1,'a'},{0xE2,'a'},{0xE3,'a'},{0xE8,'e'},{0xE9,'e'},{0xEA,'e'},{0xEC,'i'},{0xED,'i'},{0xF2,'o'},{0xF3,'o'},{0xF4,'o'},{0xF5,'o'},{0xF9,'u'},{0xFA,'u'},{0xFD,'y'},
            {0x102,'A'},{0x103,'a'},{0x110,'D'},{0x111,'d'},{0x128,'I'},{0x129,'i'},{0x168,'U'},{0x169,'u'},{0x1A0,'O'},{0x1A1,'o'},{0x1AF,'U'},{0x1B0,'u'}};
        // Capital and small letters take turns from U+1EA0 on.
        static constexpr char kMarked[] = "AAAAAAAAAAAAEEEEEEEEIIOOOOOOOOOOOOUUUUUUUYYYY";
        std::string plain;
        bool found = false;
        for (std::size_t i = 0; i < text.size();) {
            const auto byte = [&](std::size_t at) { return at < text.size() ? static_cast<unsigned char>(text[at]) : 0u; };
            const std::size_t length = byte(i) < 0x80 ? 1 : byte(i) < 0xE0 ? 2 : byte(i) < 0xF0 ? 3 : 4;
            const unsigned code = length == 2 ? (byte(i) & 0x1F) << 6 | (byte(i + 1) & 0x3F) : length == 3 ? (byte(i) & 0x0F) << 12 | (byte(i + 1) & 0x3F) << 6 | (byte(i + 2) & 0x3F) : 0;
            char letter = 0;
            if (code >= 0x1EA0 && code <= 0x1EF9) {
                letter = kMarked[(code - 0x1EA0) / 2];
                if (code % 2 != 0) letter = static_cast<char>(letter + 32);
            } else for (const auto& known : kLetters) if (known.code == code) letter = known.plain;
            const bool mark = code >= 0x300 && code <= 0x36F; // Written after its letter.
            if (mark || code >= 0x1EA0 || (code >= 0x102 && code <= 0x1B0 && letter != 0)) found = found || mark || letter != 0;
            if (letter != 0) plain += letter;
            else if (!mark) plain += text.substr(i, length);
            i += length;
        }
        return found ? plain : text;
    }

    std::string Displayable(const std::string& text)
    {
        for (std::size_t i = 0; i + 1 < text.size(); i++) {
            const auto first = static_cast<unsigned char>(text[i]), second = static_cast<unsigned char>(text[i + 1]);
            if (first == 0xCC || (first == 0xCD && second < 0xB0)) return WithoutVietnameseMarks(text);
        }
        return text;
    }

    std::string FitColumns(const std::string& text, std::size_t columns)
    {
        if (columns < 4 || CountColumns(text) <= columns) return text;
        return TakeColumns(text, columns - 3) + "...";
    }

    std::string FitRow(const std::string& name, const std::string& suffix, std::size_t columns)
    {
        // Capitals are wider than the average letter.
        const auto capitals = static_cast<std::size_t>(std::count_if(name.begin(), name.end(), [](char c) { return c >= 'A' && c <= 'Z'; }));
        const std::size_t taken = CountColumns(suffix) + capitals / 6;
        const std::size_t room = columns > taken + 4 ? columns - taken : 4;
        if (CountColumns(name) <= room) return name + suffix;
        const auto tag = name.back() == ']' ? name.rfind(" [") : std::string::npos;
        if (tag != std::string::npos && CountColumns(name.substr(tag)) + 8 <= room)
            return FitColumns(name.substr(0, tag), room - CountColumns(name.substr(tag))) + name.substr(tag) + suffix;
        return FitColumns(name, room) + suffix;
    }

    std::string WrapColumns(const std::string& text, std::size_t columns, std::size_t maxLines)
    {
        if (columns < 4 || maxLines == 0) return "";
        std::string result;
        std::string rest = text;
        for (std::size_t line = 1; !rest.empty(); line++) {
            if (line > 1) result += "\n";
            if (line == maxLines) return result + FitColumns(rest, columns);
            std::string part = TakeColumns(rest, columns);
            if (part.size() < rest.size() && rest[part.size()] != ' ') {
                const auto space = part.rfind(' ');
                if (space != std::string::npos && space > 0) part.resize(space);
            }
            result += part;
            rest.erase(0, part.size());
            rest.erase(0, rest.find_first_not_of(' '));
        }
        return result;
    }
}
