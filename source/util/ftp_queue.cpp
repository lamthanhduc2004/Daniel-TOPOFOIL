#include "util/ftp_queue.hpp"

#include <charconv>
#include <filesystem>
#include <sstream>
#include <unordered_set>
#include "util/config.hpp"

namespace inst::ftp {
    namespace {
        const std::string kHeader = "cyberfoil-ftp-queue 1";

        template<class Number> bool ParseNumber(const std::string& text, Number& value)
        {
            const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
            return !text.empty() && result.ec == std::errc() && result.ptr == text.data() + text.size();
        }

        // The last field takes the rest of the line, so it may contain tabs.
        std::vector<std::string> Split(const std::string& line, std::size_t count)
        {
            std::vector<std::string> fields;
            std::size_t start = 0;
            while (fields.size() + 1 < count) {
                const auto tab = line.find('\t', start);
                if (tab == std::string::npos) break;
                fields.push_back(line.substr(start, tab - start));
                start = tab + 1;
            }
            fields.push_back(line.substr(start));
            return fields;
        }
    }

    bool QueueMatches(const SavedQueue& queue, const Profile& profile)
    {
        return !queue.host.empty() && queue.host == profile.host && queue.port == profile.port && queue.username == profile.username;
    }

    void AppendQueue(std::vector<QueuedFile>& files, const std::vector<QueuedFile>& more)
    {
        std::unordered_set<std::string> paths;
        for (const auto& item : files) paths.insert(item.file.path);
        for (const auto& item : more)
            if (paths.insert(item.file.path).second) files.push_back(item);
    }

    std::string SerializeQueue(const SavedQueue& queue)
    {
        std::ostringstream out;
        out << kHeader << '\n' << "host\t" << queue.host << '\n' << "port\t" << queue.port << '\n' << "user\t" << queue.username << '\n';
        for (const auto& item : queue.files) {
            out << "file\t" << (item.nand ? 1 : 0) << '\t' << ((item.reinstall ? 1 : 0) | (item.xciUpdate ? 0 : 2) | (item.xciDlc ? 0 : 4)) << '\t';
            if (item.file.hasSize) out << item.file.size;
            out << '\t' << item.file.path << '\n';
        }
        out << "end\t" << queue.files.size() << '\n';
        return out.str();
    }

    bool ParseQueue(const std::string& text, SavedQueue& queue)
    {
        SavedQueue parsed;
        bool first = true;
        bool complete = false;
        std::size_t start = 0;
        while (start < text.size()) {
            const auto end = text.find('\n', start);
            if (end == std::string::npos || complete) return false;
            const std::string line = text.substr(start, end - start);
            start = end + 1;
            if (first) {
                if (line != kHeader) return false;
                first = false;
                continue;
            }
            const auto fields = Split(line, line.compare(0, 5, "file\t") == 0 ? 5 : 2);
            if (fields[0] == "file") {
                if (fields.size() != 5) return false;
                QueuedFile item;
                item.nand = fields[1] == "1";
                unsigned flags = 0;
                if (!ParseNumber(fields[2], flags)) return false;
                item.reinstall = flags & 1;
                item.xciUpdate = !(flags & 2);
                item.xciDlc = !(flags & 4);
                item.file.hasSize = !fields[3].empty();
                if (item.file.hasSize && !ParseNumber(fields[3], item.file.size)) return false;
                item.file.path = fields[4];
                if (item.file.path.empty() || item.file.path != NormalizePath(item.file.path)) return false;
                parsed.files.push_back(std::move(item));
                continue;
            }
            if (fields.size() != 2) return false;
            if (fields[0] == "host") parsed.host = fields[1];
            else if (fields[0] == "port") { if (!ParseNumber(fields[1], parsed.port)) return false; }
            else if (fields[0] == "user") parsed.username = fields[1];
            else if (fields[0] == "end") {
                std::size_t count = 0;
                if (!ParseNumber(fields[1], count) || count != parsed.files.size()) return false;
                complete = true;
            } else return false;
        }
        if (!complete || parsed.host.empty()) return false;
        queue = std::move(parsed);
        return true;
    }

    std::string QueuePath() { return inst::config::appDir + "/ftp_queue.txt"; }

    bool SaveQueue(const SavedQueue& queue, const std::string& file)
    {
        if (!queue.files.empty()) return SaveText(file, SerializeQueue(queue));
        bool removed = true;
        for (const char* suffix : {".tmp", ".bak", ""}) {
            std::error_code ec;
            std::filesystem::remove(file + suffix, ec);
            if (ec) removed = false;
        }
        return removed;
    }

    bool LoadQueue(SavedQueue& queue, const std::string& file)
    {
        return LoadText(file, [&](const std::string& text) { return ParseQueue(text, queue); });
    }
}
