#include "util/ftp_localization.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include "util/ftp_titles.hpp"

namespace inst::ftp {
    namespace {
        std::string Lower(std::string text)
        {
            for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return text;
        }

        std::vector<std::string> Split(const std::string& path)
        {
            std::vector<std::string> parts;
            for (std::size_t start = 0; start <= path.size();) {
                const auto end = std::min(path.find('/', start), path.size());
                if (end > start) parts.push_back(path.substr(start, end - start));
                start = end + 1;
            }
            return parts;
        }

        std::string Join(const std::vector<std::string>& parts, std::size_t from)
        {
            std::string path;
            for (std::size_t i = from; i < parts.size(); i++) path += (path.empty() ? "" : "/") + parts[i];
            return path;
        }

        // The name of a folder in atmosphere/contents, or 0.
        std::uint64_t TitleId(const std::string& name)
        {
            if (name.size() != 16 || name[0] != '0') return 0;
            if (!std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isxdigit(c) != 0; })) return 0;
            return std::stoull(name, nullptr, 16);
        }

        // Programs of the console come first; games start far above them.
        bool IsSystem(std::uint64_t id) { return id < 0x0100000000010000ULL; }

        bool IsTranslationFolder(const std::string& name)
        {
            const std::string lower = Lower(name);
            return lower == "viet hoa" || lower == "viethoa" || lower == "vi\xe1\xbb\x87t ho\xc3\xa1" || lower == "vi\xe1\xbb\x87t h\xc3\xb3" "a";
        }

        // What Atmosphere reads below the folder of a title.
        bool IsContentFolder(const std::string& name)
        {
            const std::string lower = Lower(name);
            return lower == "romfs" || lower == "exefs" || lower == "cheats" || lower == "flags" || lower == "manual_html";
        }

        bool IsContentFile(const std::string& name)
        {
            const std::string lower = Lower(name);
            return lower == "exefs.nsp" || lower == "toolbox.json" || lower == "config.ini";
        }

        bool IsNote(const std::string& name)
        {
            const auto dot = name.rfind('.');
            if (dot == std::string::npos) return false;
            const std::string extension = Lower(name.substr(dot));
            for (const char* known : {".txt", ".png", ".jpg", ".jpeg", ".url", ".doc", ".docx", ".pdf", ".db", ".html", ".htm"})
                if (extension == known) return true;
            return false;
        }

        bool IsSafe(const std::vector<std::string>& parts)
        {
            return std::all_of(parts.begin(), parts.end(), [](const std::string& part) {
                return part != "." && part != ".." && part.back() != '.' && part.back() != ' ' && part.find_first_of("\\:*?\"<>|") == std::string::npos &&
                    std::none_of(part.begin(), part.end(), [](unsigned char c) { return c < 32; });
            });
        }

        std::string TitleFolder(std::uint64_t id)
        {
            static const char digits[] = "0123456789ABCDEF";
            std::string text(16, '0');
            for (int i = 15; i >= 0; i--, id >>= 4) text[i] = digits[id & 15];
            return "atmosphere/contents/" + text;
        }

        // Empty when the place is not known. "loose" becomes the path from romfs or
        // exefs on when no title is named above it.
        std::string Target(const std::vector<std::string>& parts, std::string& loose)
        {
            const std::size_t folders = parts.size() - 1;
            for (std::size_t i = 0; i < folders; i++) {
                if (Lower(parts[i]) == "atmosphere") return "atmosphere/" + Join(parts, i + 1);
                if (const auto id = TitleId(parts[i])) {
                    // Some packages have one more folder between the title and romfs.
                    for (std::size_t j = i + 1; j < folders; j++)
                        if (IsContentFolder(parts[j])) return TitleFolder(id) + "/" + Lower(parts[j]) + "/" + Join(parts, j + 1);
                    return IsContentFile(parts.back()) ? TitleFolder(id) + "/" + parts.back() : "";
                }
                const std::string lower = Lower(parts[i]);
                if (lower == "switch") return "switch/" + Join(parts, i + 1);
                if (lower == "romfs" || lower == "exefs") {
                    loose = lower + "/" + Join(parts, i + 1);
                    return "";
                }
            }
            return "";
        }

        template<class T> void AddOnce(std::vector<T>& list, const T& value)
        {
            if (std::find(list.begin(), list.end(), value) == list.end()) list.push_back(value);
        }

        void AddTitle(std::uint64_t id, std::vector<std::uint64_t>& games, std::vector<std::uint64_t>& system)
        {
            AddOnce(IsSystem(id) ? system : games, id);
        }
    }

    std::string UpdateVersion(const std::string& name)
    {
        for (std::size_t i = 0; i + 1 < name.size(); i++) {
            if (name[i] != 'v' && name[i] != 'V') continue;
            std::size_t end = i + 1;
            while (end < name.size() && std::isdigit(static_cast<unsigned char>(name[end]))) end++;
            const std::string digits = name.substr(i + 1, end - i - 1);
            // Smaller numbers are versions as shown by the game.
            if (digits.size() >= 5 && digits.size() <= 9 && std::stoul(digits) % 65536 == 0) return digits;
        }
        return "";
    }

    PackageCheck CheckPackage(const LibraryFile& file, const LocalizationPlan& plan, const std::map<std::uint64_t, std::uint32_t>& installed)
    {
        PackageCheck check;
        const auto id = IdentifyPackage(file.path);
        const std::string version = UpdateVersion(BaseName(file.path));
        if (!version.empty()) check.version = static_cast<std::uint32_t>(std::stoul(version));
        check.game = id.baseTitleId != 0 ? id.baseTitleId : plan.games.size() == 1 ? plan.games[0] : 0;
        // Some names only have the version.
        check.update = id.kind == PackageKind::Update || (id.kind == PackageKind::Unknown && check.version != 0 && check.game != 0);
        if (check.update) {
            const auto found = installed.find(check.game | 0x800);
            if (found == installed.end()) return check;
            check.installed = found->second;
            if (check.version == 0 || check.installed == check.version) check.need = PackageNeed::Installed;
            else if (check.installed > check.version) check.need = PackageNeed::Downgrade;
        } else if (installed.count(id.titleId != 0 ? id.titleId : check.game) != 0) check.need = PackageNeed::Installed;
        return check;
    }

    std::vector<LocalizationPackage> FindLocalizations(const Library& library)
    {
        std::map<std::string, LocalizationPackage> found;
        std::vector<std::uint64_t> ignored;
        // The package a path belongs to, if any.
        const auto package = [&](const std::vector<std::string>& parts, std::size_t count) -> LocalizationPackage* {
            std::size_t start = 0;
            for (std::size_t i = 0; i < count; i++) {
                if (TitleId(parts[i]) != 0) break;
                if (IsTranslationFolder(parts[i])) start = i + 1;
            }
            if (start == 0 || start >= count) return nullptr;
            std::string path;
            for (std::size_t i = 0; i <= start; i++) path += "/" + parts[i];
            auto& entry = found[path];
            if (entry.path.empty()) {
                entry.path = path;
                entry.name = parts[start];
            }
            return &entry;
        };
        for (const auto& folder : library.folders) {
            const auto parts = Split(folder.path);
            auto* entry = package(parts, parts.size());
            if (entry == nullptr) continue;
            for (const auto& part : parts) {
                const auto id = TitleId(part);
                if (id == 0) continue;
                if (IsSystem(id)) entry->system = true;
                else AddOnce(entry->games, id);
                break;
            }
        }
        // Some only consist of a changed NSP.
        for (const auto& file : library.files) {
            const auto parts = Split(file.path);
            if (parts.size() < 2) continue;
            auto* entry = package(parts, parts.size() - 1);
            const auto id = IdentifyPackage(file.path);
            if (entry != nullptr && id.baseTitleId != 0) AddOnce(entry->games, id.baseTitleId);
        }
        // "Viet Hoa" may contain another folder of that name.
        std::vector<LocalizationPackage> packages;
        for (auto& [path, entry] : found)
            if (!IsTranslationFolder(entry.name)) packages.push_back(std::move(entry));
        return packages;
    }

    LanguageChoice FindLanguage(const std::vector<std::string>& notes)
    {
        struct Name { const char* text; const char* language; };
        static constexpr Name kNames[] = {
            {"tieng viet", "Vietnamese"}, {"vietnamese", "Vietnamese"}, {"tieng nhat", "Japanese"}, {"japan", "Japanese"}, {"tieng anh", "English"},
            {"english", "English"}, {"endlish", "English"}, {"tieng phap", "French"}, {"french", "French"}, {"tieng nga", "Russian"}, {"russian", "Russian"},
            {"tieng trung", "Chinese"}, {"trung quoc", "Chinese"}, {"chinese", "Chinese"}, {"simplified chinese", "Simplified Chinese"},
            {"traditional chinese", "Traditional Chinese"}, {"tieng han", "Korean"}, {"korean", "Korean"}, {"tieng duc", "German"}, {"german", "German"},
            {"tieng y", "Italian"}, {"italian", "Italian"}, {"tay ban nha", "Spanish"}, {"spanish", "Spanish"}, {"bo dao nha", "Portuguese"},
            {"portuguese", "Portuguese"}, {"ba lan", "Polish"}, {"polish", "Polish"}, {"magya", "Hungarian (Magyar)"}, {"hungarian", "Hungarian (Magyar)"},
            {"ngon ngu dau tien", "the first one in the list"}};
        LanguageChoice choice;
        for (const auto& note : notes) {
            const std::string text = Lower(WithoutVietnameseMarks(note));
            const auto has = [&](const char* word) { return text.find(word) != std::string::npos; };
            if (!has("ngon ngu") && !has("language") && !has("chon ") && !has("chuyen ") && !has("chinh ") && !has("doi ")) continue;
            // The last one counts: "if there is no Vietnamese, change it to Chinese".
            std::size_t end = 0, length = 0;
            std::string language;
            for (const auto& name : kNames) {
                const std::string word = name.text;
                const auto at = text.rfind(word);
                if (at == std::string::npos || (at + word.size() < text.size() && word == "tieng y" && text[at + word.size()] != ' ')) continue;
                if (at + word.size() < end || (at + word.size() == end && word.size() < length)) continue;
                end = at + word.size();
                length = word.size();
                language = name.language;
            }
            if (has("ngon ngu dau tien")) language = "the first one in the list";
            if (language.empty()) continue;
            if (!choice.language.empty() && choice.language != language) return {}; // Better nothing than the wrong one.
            choice.language = language;
            choice.console = has("ngon ngu may") || has("cua may") || has("may switch");
        }
        return choice;
    }

    std::string DecodeText(const std::vector<std::uint8_t>& data)
    {
        std::string text;
        const bool little = data.size() > 1 && data[0] == 0xFF && data[1] == 0xFE;
        const bool big = data.size() > 1 && data[0] == 0xFE && data[1] == 0xFF;
        if (little || big) {
            for (std::size_t i = 2; i + 1 < data.size(); i += 2) {
                const unsigned code = little ? data[i] | data[i + 1] << 8 : data[i] << 8 | data[i + 1];
                if (code >= 0xD800 && code < 0xE000) continue; // Pictures; no font has them.
                if (code < 0x80) text += static_cast<char>(code);
                else if (code < 0x800) { text += static_cast<char>(0xC0 | code >> 6); text += static_cast<char>(0x80 | (code & 0x3F)); }
                else { text += static_cast<char>(0xE0 | code >> 12); text += static_cast<char>(0x80 | (code >> 6 & 0x3F)); text += static_cast<char>(0x80 | (code & 0x3F)); }
            }
        } else {
            text.assign(data.begin(), data.end());
            if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
            // Only the beginning of a long file is read, which may cut a letter.
            std::size_t tail = text.size();
            while (tail > 0 && text.size() - tail < 3 && (static_cast<unsigned char>(text[tail - 1]) & 0xC0) == 0x80) tail--;
            if (tail > 0) {
                const auto lead = static_cast<unsigned char>(text[tail - 1]);
                const std::size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
                if (tail - 1 + length > text.size()) text.resize(tail - 1);
            }
        }
        std::string clean;
        for (const char c : text) {
            if (c == '\t') clean += "    ";
            else if (c == '\n' || static_cast<unsigned char>(c) >= 0x20) clean += c;
        }
        while (!clean.empty() && (clean.back() == '\n' || clean.back() == ' ')) clean.pop_back();
        return clean;
    }

    LocalizationPlan PlanLocalization(const std::string& folder, const std::vector<LibraryFile>& files)
    {
        LocalizationPlan plan;
        std::vector<std::pair<std::string, const LibraryFile*>> loose;
        std::set<std::string> targets;
        const std::string root = folder == "/" ? "/" : folder + "/";
        const auto add = [&](const std::string& target, const LibraryFile& file) {
            // The SD card does not tell capitals apart.
            if (target.back() == '/' || !targets.insert(Lower(target)).second) {
                plan.unknown.push_back(file.path.substr(root.size()));
                return;
            }
            plan.files.push_back({file.path, target, file.size});
            plan.bytes += file.size;
            const auto parts = Split(target);
            if (parts.size() > 3 && parts[0] == "atmosphere" && Lower(parts[1]) == "contents")
                if (const auto id = TitleId(parts[2])) AddTitle(id, plan.games, plan.system);
        };
        for (const auto& file : files) {
            if (file.path.compare(0, root.size(), root) != 0) continue;
            const std::string relative = file.path.substr(root.size());
            const auto parts = Split(relative);
            // Atmosphere makes its own.
            if (parts.empty() || Lower(parts.back()) == "romfs_metadata.bin") continue;
            if (!IsSafe(parts)) {
                plan.unknown.push_back(relative);
                continue;
            }
            std::string place;
            const std::string target = Target(parts, place);
            if (!target.empty()) add(target, file);
            else if (!place.empty()) loose.emplace_back(place, &file);
            else if (IsInstallableName(parts.back())) plan.packages.push_back(file);
            else if (IsNote(parts.back())) {
                const auto dot = parts.back().rfind('.');
                if (Lower(parts.back().substr(dot)) == ".txt") {
                    plan.notes.push_back(parts.back().substr(0, dot));
                    if (file.hasSize && file.size > 3) plan.texts.push_back(file);
                }
            // An empty file only exists for its name.
            } else if (file.hasSize && file.size == 0) plan.notes.push_back(parts.back());
            else plan.unknown.push_back(relative);
        }
        for (const auto& file : plan.packages) {
            const auto id = IdentifyPackage(file.path);
            if (id.baseTitleId == 0) continue;
            AddOnce(plan.games, id.baseTitleId);
            if (id.kind == PackageKind::Update && !id.version.empty()) plan.version = id.version;
        }
        // Only certain when everything else is about one game.
        for (const auto& [place, file] : loose) {
            if (plan.games.size() == 1) add(TitleFolder(plan.games[0]) + "/" + place, *file);
            else plan.unknown.push_back(file->path.substr(root.size()));
        }
        if (plan.version.empty()) for (const auto& note : plan.notes) if (plan.version.empty()) plan.version = UpdateVersion(note);
        if (plan.version.empty()) plan.version = UpdateVersion(BaseName(folder));
        std::sort(plan.notes.begin(), plan.notes.end());
        return plan;
    }
}
