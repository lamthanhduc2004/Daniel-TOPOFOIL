#include "util/app_release.hpp"

#include <algorithm>
#include <vector>
#include "util/json.hpp"

namespace inst::update {
    namespace {
        constexpr const char* kFile = "cyberfoil.nro";
        constexpr std::uint64_t kSmallest = 1024 * 1024, kLargest = 128 * 1024 * 1024;

        std::string WithoutV(const std::string& tag) { return !tag.empty() && (tag[0] == 'v' || tag[0] == 'V') ? tag.substr(1) : tag; }

        std::optional<std::vector<unsigned>> Numbers(const std::string& version)
        {
            std::vector<unsigned> numbers(1, 0);
            bool digit = false;
            for (const char c : WithoutV(version)) {
                if (c >= '0' && c <= '9' && numbers.back() < 100000) {
                    numbers.back() = numbers.back() * 10 + static_cast<unsigned>(c - '0');
                    digit = true;
                } else if (c == '.' && digit) {
                    numbers.push_back(0);
                    digit = false;
                } else return std::nullopt;
            }
            if (!digit) return std::nullopt;
            while (numbers.size() > 1 && numbers.back() == 0) numbers.pop_back(); // 1.6 and 1.6.0 are the same.
            return numbers;
        }
    }

    bool IsNewer(const std::string& candidate, const std::string& current)
    {
        const auto a = Numbers(candidate), b = Numbers(current);
        return a && b && *a > *b;
    }

    std::optional<Release> ParseRelease(const std::string& text, const std::string& repo)
    {
        const auto json = nlohmann::json::parse(text, nullptr, false);
        const auto string = [](const nlohmann::json& object, const char* key) {
            const auto found = object.find(key);
            return found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
        };
        if (!json.is_object() || repo.empty() || !json.contains("assets") || !json["assets"].is_array()) return std::nullopt;
        Release release;
        release.version = WithoutV(string(json, "tag_name"));
        if (!Numbers(release.version)) return std::nullopt;
        for (const char c : string(json, "body")) if (c != '\r') release.notes += c;
        for (const auto& asset : json["assets"]) {
            if (!asset.is_object() || string(asset, "name") != kFile) continue;
            release.url = string(asset, "browser_download_url");
            const std::string digest = string(asset, "digest");
            const auto size = asset.find("size");
            if (size == asset.end() || !size->is_number_unsigned() || release.url.rfind("https://github.com/" + repo + "/releases/download/", 0) != 0 ||
                digest.rfind("sha256:", 0) != 0) return std::nullopt;
            release.size = size->get<std::uint64_t>();
            release.sha256 = digest.substr(7);
            if (release.size < kSmallest || release.size > kLargest || release.sha256.size() != 64 ||
                release.sha256.find_first_not_of("0123456789abcdef") != std::string::npos) return std::nullopt;
            return release;
        }
        return std::nullopt;
    }
}
