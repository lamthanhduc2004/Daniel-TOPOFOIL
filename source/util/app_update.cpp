#include "util/app_update.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <curl/curl.h>
#include <mutex>
#include <switch.h>
#include <unistd.h>
#include <vector>
#include "util/config.hpp"
#include "util/curl.hpp"
#include "util/dev_remote.hpp"

extern "C" {
    extern int __system_argc;
    extern char** __system_argv;
}

namespace inst::update {
    namespace {
        std::mutex g_mutex;
        std::optional<Release> g_found;
        std::atomic<bool> g_canceled{false};

        struct Transfer {
            std::string* text = nullptr;
            FILE* file = nullptr;
            std::uint64_t done = 0, limit = 0;
            Sha256Context hash;
            const Progress* progress = nullptr;
            std::chrono::steady_clock::time_point shown;
        };

        bool Report(Transfer& transfer)
        {
            const auto now = std::chrono::steady_clock::now();
            if (!*transfer.progress || now - transfer.shown < std::chrono::milliseconds(50)) return true;
            transfer.shown = now;
            return (*transfer.progress)(transfer.done, transfer.limit);
        }

        std::size_t Write(char* data, std::size_t size, std::size_t count, void* user)
        {
            auto& transfer = *static_cast<Transfer*>(user);
            const std::size_t length = size * count;
            if (length > transfer.limit - transfer.done) return 0;
            if (transfer.file && std::fwrite(data, 1, length, transfer.file) != length) return 0;
            if (transfer.text) transfer.text->append(data, length);
            sha256ContextUpdate(&transfer.hash, data, length);
            transfer.done += length;
            return Report(transfer) ? length : 0;
        }

        int Continue(void* user, curl_off_t, curl_off_t, curl_off_t, curl_off_t) { return !g_canceled && Report(*static_cast<Transfer*>(user)) ? 0 : 1; }

        // The file this app was started from, or the usual place.
        std::string OwnPath()
        {
            const std::string path = __system_argc > 0 && __system_argv && __system_argv[0] ? __system_argv[0] : "";
            const bool usable = path.rfind("sdmc:/", 0) == 0 && path.size() > 4 && path.compare(path.size() - 4, 4, ".nro") == 0;
            return usable ? path : inst::config::appDir + "/cyberfoil.nro";
        }

        bool IsNro(const std::string& path)
        {
            char start[0x14] = {};
            FILE* file = std::fopen(path.c_str(), "rb");
            if (!file) return false;
            const bool read = std::fread(start, 1, sizeof(start), file) == sizeof(start);
            std::fclose(file);
            return read && std::memcmp(start + 0x10, "NRO0", 4) == 0;
        }
    }

    std::string Fetch(const std::string& url, std::uint64_t limit, std::string* text, const std::string& path, std::string* sha256, const Progress& progress)
    {
        if (!inst::curl::Start()) return "The network is not ready.";
        CURL* handle = curl_easy_init();
        if (!handle) return "The network is not ready.";
        Transfer transfer;
        transfer.text = text;
        transfer.limit = limit;
        transfer.progress = &progress;
        sha256ContextCreate(&transfer.hash);
        if (!path.empty() && !(transfer.file = std::fopen(path.c_str(), "wb"))) {
            curl_easy_cleanup(handle);
            return "Could not write to the SD card.";
        }
        curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
        curl_easy_setopt(handle, CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
        curl_easy_setopt(handle, CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
        curl_easy_setopt(handle, CURLOPT_FOLLOWLOCATION, 1L);
        curl_easy_setopt(handle, CURLOPT_MAXREDIRS, 5L);
        curl_easy_setopt(handle, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(handle, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(handle, CURLOPT_USERAGENT, "CYBER-TOPOFOIL"); // GitHub requires a name.
        curl_easy_setopt(handle, CURLOPT_FAILONERROR, 1L);
        curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT_MS, 15000L);
        curl_easy_setopt(handle, CURLOPT_LOW_SPEED_LIMIT, 1L);
        curl_easy_setopt(handle, CURLOPT_LOW_SPEED_TIME, 20L);
        curl_easy_setopt(handle, CURLOPT_NOPROGRESS, 0L);
        curl_easy_setopt(handle, CURLOPT_XFERINFOFUNCTION, Continue);
        curl_easy_setopt(handle, CURLOPT_XFERINFODATA, &transfer);
        curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, Write);
        curl_easy_setopt(handle, CURLOPT_WRITEDATA, &transfer);
        const CURLcode code = curl_easy_perform(handle);
        long status = 0;
        curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
        curl_easy_cleanup(handle);

        bool stored = true;
        if (transfer.file) {
            stored = std::fflush(transfer.file) == 0 && fsync(fileno(transfer.file)) == 0;
            stored = std::fclose(transfer.file) == 0 && stored;
        }
        if (code == CURLE_HTTP_RETURNED_ERROR) return "GitHub answered with error " + std::to_string(status) + ".";
        if (code != CURLE_OK) return std::string("Download failed: ") + curl_easy_strerror(code) + ".";
        if (!stored) return "Could not write to the SD card.";
        if (sha256) {
            std::uint8_t hash[SHA256_HASH_SIZE];
            sha256ContextGetHash(&transfer.hash, hash);
            char hex[3];
            sha256->clear();
            for (const auto byte : hash) {
                std::snprintf(hex, sizeof(hex), "%02x", byte);
                *sha256 += hex;
            }
        }
        return "";
    }

    Result Check()
    {
        if (inst::config::updateRepo.empty()) return Result::Current;
        std::string answer;
        const std::string error = Fetch("https://api.github.com/repos/" + inst::config::updateRepo + "/releases/latest", 1024 * 1024, &answer, "", nullptr, {});
        if (!error.empty()) return Result::Failed;
        const auto release = ParseRelease(answer, inst::config::updateRepo);
        if (!release) return Result::Failed;
        std::string own = inst::config::appVersion;
#ifdef DEV_REMOTE
        if (!inst::dev::pretendVersion.empty()) own = inst::dev::pretendVersion;
#endif
        if (!IsNewer(release->version, own)) return Result::Current;
        std::lock_guard lock(g_mutex);
        g_found = release;
        return Result::Found;
    }

    std::optional<Release> TakeFound()
    {
        std::lock_guard lock(g_mutex);
        auto found = std::move(g_found);
        g_found.reset();
        return found;
    }

    void Cancel() { g_canceled = true; }

    std::string Install(const Release& release, const Progress& progress)
    {
        const std::string target = OwnPath(), download = target + ".new", old = target + ".old";
        std::string hash;
        std::string error = Fetch(release.url, release.size, nullptr, download, &hash, progress);
        if (error.empty() && (hash != release.sha256 || !IsNro(download))) error = "The downloaded file is damaged.";
        if (!error.empty()) {
            std::remove(download.c_str());
            return error;
        }
        // The running app keeps its own file open to read pictures from it.
        romfsExit();
        std::remove(old.c_str());
        const bool hadOld = std::rename(target.c_str(), old.c_str()) == 0;
        const bool replaced = std::rename(download.c_str(), target.c_str()) == 0;
        if (!replaced && hadOld) std::rename(old.c_str(), target.c_str());
        romfsInit();
        if (!replaced) {
            std::remove(download.c_str());
            return "Could not replace the app on the SD card.";
        }
        if (envHasNextLoad()) envSetNextLoad(target.c_str(), ("\"" + target + "\"").c_str());
        return "";
    }
}
