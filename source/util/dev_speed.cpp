#ifdef DEV_REMOTE
#include "util/dev_speed.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <sstream>
#include <vector>
#include <switch.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>
#include "util/ftp_client.hpp"

namespace inst::dev
{
    std::atomic<long> curlBufferSize{0};

    namespace {
        using Clock = std::chrono::steady_clock;
        constexpr double kMegabyte = 1024.0 * 1024.0;
        const char* const kNetworkFile = "sdmc:/switch/cyberfoil-dev-network.txt";

        double Seconds(Clock::time_point from) { return std::chrono::duration<double>(Clock::now() - from).count(); }

        template<class... Values> std::string Format(const char* format, Values... values)
        {
            char text[256];
            std::snprintf(text, sizeof(text), format, values...);
            return text;
        }

        // Largest file directly in the start folder; the folder is read only once.
        const inst::ftp::Entry* TestFile(const inst::ftp::Profile& profile, std::string& error)
        {
            static inst::ftp::Entry best;
            if (best.size > 0) return &best;
            std::vector<inst::ftp::Entry> entries;
            const std::atomic<bool> cancel{false};
            const auto status = inst::ftp::ListDirectory(profile, profile.path, entries, cancel);
            if (!status.ok) error = status.error;
            for (const auto& entry : entries) if (!entry.isDirectory && entry.hasSize && entry.size > best.size) best = entry;
            return best.size > 0 ? &best : nullptr;
        }
    }

    // Network speed without FTP and the FTP server: the computer sends, nothing is kept.
    Reply TestReceive(std::size_t size, const Server::Read& read)
    {
        std::vector<std::uint8_t> buffer(256 * 1024);
        std::size_t done = 0;
        const auto start = Clock::now();
        while (done < size) {
            const std::size_t count = read(buffer.data(), std::min(buffer.size(), size - done));
            if (count == 0) return {false, "The connection ended", {}};
            done += count;
        }
        const double seconds = Seconds(start);
        int actual = 0;
        socklen_t length = sizeof(actual);
        const int probe = socket(AF_INET, SOCK_STREAM, 0);
        if (probe >= 0) {
            getsockopt(probe, SOL_SOCKET, SO_RCVBUF, &actual, &length);
            close(probe);
        }
        return {true, Format("%.1f MB/s, receive buffer %d KB", done / kMegabyte / seconds, actual / 1024), {}};
    }

    // Counts datagrams from the computer: what the Wi-Fi can carry without TCP.
    Reply TestUdp(const std::string& arguments)
    {
        const double limit = std::clamp(std::atof(arguments.c_str()), 1.0, 10.0);
        const int receiver = socket(AF_INET, SOCK_DGRAM, 0);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(28781);
        if (receiver < 0 || bind(receiver, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
            if (receiver >= 0) close(receiver);
            return {false, "UDP is not available", {}};
        }
        fcntl(receiver, F_SETFL, fcntl(receiver, F_GETFL, 0) | O_NONBLOCK);
        std::vector<std::uint8_t> buffer(2048);
        std::size_t bytes = 0, packets = 0;
        const auto start = Clock::now();
        Clock::time_point first = start, last = start;
        while (Seconds(start) < limit + 1.5) {
            const auto count = recv(receiver, buffer.data(), buffer.size(), 0);
            if (count > 0) {
                last = Clock::now();
                if (packets++ == 0) first = last;
                bytes += count;
            } else svcSleepThread(200'000);
        }
        close(receiver);
        const double seconds = std::chrono::duration<double>(last - first).count();
        if (packets < 2 || seconds <= 0.0) return {false, "No datagrams arrived", {}};
        return {true, Format("received %.1f MB/s, %zu packets", bytes / kMegabyte / seconds, packets), {}};
    }

    void ChangeNetworkConfig(SocketInitConfig& config)
    {
        if (FILE* file = std::fopen(kNetworkFile, "r")) {
            unsigned receive = 0, maximum = 0, efficiency = 0, system = 0;
            if (std::fscanf(file, "%u %u %u %u", &receive, &maximum, &efficiency, &system) >= 3) {
                config.udp_rx_buf_size = 512 * 1024;
                if (system) config.bsd_service_type = BsdServiceType_System;
                config.tcp_rx_buf_size = receive * 1024;
                config.tcp_rx_buf_max_size = maximum * 1024;
                config.sb_efficiency = efficiency;
            }
            std::fclose(file);
        }
    }

    // "RECEIVE MAXIMUM EFFICIENCY" in KB, used from the next start on; empty restores the defaults.
    Reply SetNetwork(const std::string& arguments)
    {
        if (arguments.empty()) {
            std::remove(kNetworkFile);
            return {true, "defaults", {}};
        }
        FILE* file = std::fopen(kNetworkFile, "w");
        if (!file) return {false, "Could not write the settings", {}};
        std::fputs(arguments.c_str(), file);
        return {std::fclose(file) == 0, arguments, {}};
    }

    // "MEGABYTES CONNECTIONS OFFSET_MB": the same over several connections at once, each with its own part.
    Reply TestParallel(const std::string& arguments)
    {
        std::uint64_t megabytes = 0, offset = 0;
        unsigned connections = 0;
        std::istringstream(arguments) >> megabytes >> connections >> offset;
        const auto profile = inst::ftp::LoadProfile();
        std::string error = "No file with a known size";
        const auto* file = TestFile(profile, error);
        if (!file) return {false, error, {}};
        const std::uint64_t size = megabytes * 1024 * 1024;
        if (size == 0 || connections < 1 || connections > 4 || (offset + megabytes) * 1024 * 1024 > file->size) return {false, "Bad arguments", {}};
        const std::uint64_t part = size / connections;
        std::vector<std::thread> threads;
        std::vector<inst::ftp::Status> results(connections);
        const auto start = Clock::now();
        for (unsigned i = 0; i < connections; i++) threads.emplace_back([&, i] {
            inst::ftp::StreamControl control;
            control.canceled = [&] { return Seconds(start) > 60.0; };
            inst::ftp::RangeReader reader(profile, inst::ftp::JoinPath(profile.path, file->name), control);
            results[i] = reader.Stream(offset * 1024 * 1024 + part * i, part, [](const std::uint8_t*, std::size_t) { return true; });
        });
        for (auto& thread : threads) thread.join();
        const double seconds = Seconds(start);
        for (const auto& result : results) if (!result.ok) return {false, "Download failed: " + result.error, {}};
        return {true, Format("%.1f MB/s in total with %u connections", part * connections / kMegabyte / seconds, connections), {}};
    }

    // "MEGABYTES CURL_KB OFFSET_MB": downloads part of the largest file and discards it.
    Reply TestDownload(const std::string& arguments)
    {
        std::uint64_t megabytes = 0, offset = 0;
        long buffer = 0;
        std::istringstream(arguments) >> megabytes >> buffer >> offset;
        const auto profile = inst::ftp::LoadProfile();
        std::string error = "No file with a known size";
        const auto* file = TestFile(profile, error);
        if (!file) return {false, error, {}};
        const std::uint64_t size = megabytes * 1024 * 1024;
        offset *= 1024 * 1024;
        if (size == 0 || offset + size > file->size) return {false, "No file is large enough", {}};

        curlBufferSize = buffer * 1024;
        inst::ftp::StreamControl control;
        std::uint64_t done = 0;
        std::size_t calls = 0;
        const auto start = Clock::now();
        Clock::time_point first, second;
        std::uint64_t secondDone = 0;
        std::string parts;
        control.canceled = [&] { return Seconds(start) > 60.0; };
        inst::ftp::RangeReader reader(profile, inst::ftp::JoinPath(profile.path, file->name), control);
        const auto status = reader.Stream(offset, size, [&](const std::uint8_t*, std::size_t length) {
            if (done == 0) first = second = Clock::now();
            done += length;
            calls++;
            if (const double passed = Seconds(second); passed >= 1.0) {
                parts += Format(" %.1f", (done - secondDone) / kMegabyte / passed);
                second = Clock::now();
                secondDone = done;
            }
            return true;
        });
        const double seconds = done ? Seconds(first) : 0.0;
        curlBufferSize = 0;
        if (!status.ok) return {false, "Download failed: " + status.error, {}};
        return {true, Format("%.1f MB/s, first byte after %.2fs, %.0f KB per call, each second:", done / kMegabyte / seconds,
            std::chrono::duration<double>(first - start).count(), done / 1024.0 / calls) + parts, {}};
    }

    // "MEGABYTES sd|nand": writes the way an installation does, then removes the data.
    Reply TestWrite(const std::string& arguments)
    {
        std::int64_t megabytes = 0;
        std::string target;
        std::istringstream(arguments) >> megabytes >> target;
        if (megabytes < 8 || megabytes > 1024 || (target != "sd" && target != "nand")) return {false, "Use: MEGABYTES sd|nand", {}};
        constexpr std::size_t kPart = 8 * 1024 * 1024;
        const std::int64_t size = megabytes / 8 * kPart;
        if (R_FAILED(ncmInitialize())) return {false, "ncm failed", {}};
        NcmContentStorage storage;
        Result result = ncmOpenContentStorage(&storage, target == "sd" ? NcmStorageId_SdCard : NcmStorageId_BuiltInUser);
        Reply reply{false, "", {}};
        if (R_SUCCEEDED(result)) {
            s64 space = 0;
            result = ncmContentStorageGetFreeSpaceSize(&storage, &space);
            NcmPlaceHolderId placeholder{};
            if (R_SUCCEEDED(result) && space > size * 2) result = ncmContentStorageGeneratePlaceHolderId(&storage, &placeholder);
            else if (R_SUCCEEDED(result)) result = MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
            if (R_SUCCEEDED(result)) {
                NcmContentId content{};
                randomGet(&content, sizeof(content));
                result = ncmContentStorageCreatePlaceHolder(&storage, &content, &placeholder, size);
                if (R_SUCCEEDED(result)) {
                    std::vector<std::uint8_t> data(kPart);
                    randomGet(data.data(), data.size());
                    const auto start = Clock::now();
                    for (std::int64_t at = 0; R_SUCCEEDED(result) && at < size; at += kPart)
                        result = ncmContentStorageWritePlaceHolder(&storage, &placeholder, at, data.data(), data.size());
                    const double seconds = Seconds(start);
                    if (R_SUCCEEDED(result)) reply = {true, Format("%.1f MB/s", size / kMegabyte / seconds), {}};
                    if (R_FAILED(ncmContentStorageDeletePlaceHolder(&storage, &placeholder))) reply.text += " (test data was not removed)";
                }
            }
            ncmContentStorageClose(&storage);
        }
        ncmExit();
        if (R_FAILED(result)) reply.text = Format("Write failed: 0x%x", result) + reply.text;
        return reply;
    }

    Reply CheckContent(const std::string& arguments)
    {
        const u64 base = std::strtoull(arguments.c_str(), nullptr, 16);
        if (base == 0 || (base & 0xFFF) != 0) return {false, "Give the title ID of a game", {}};
        if (R_FAILED(ncmInitialize())) return {false, "No access to the content service", {}};
        std::string text;
        for (const NcmStorageId id : {NcmStorageId_SdCard, NcmStorageId_BuiltInUser}) {
            NcmContentMetaDatabase database{};
            NcmContentStorage storage{};
            if (R_FAILED(ncmOpenContentMetaDatabase(&database, id))) continue;
            if (R_SUCCEEDED(ncmOpenContentStorage(&storage, id))) {
                std::vector<NcmContentMetaKey> keys(256);
                s32 total = 0, count = 0;
                if (R_FAILED(ncmContentMetaDatabaseList(&database, &total, &count, keys.data(), keys.size(), NcmContentMetaType_Unknown, 0, base, base + 0x1FFF, NcmContentInstallType_Full))) count = 0;
                for (s32 i = 0; i < count; i++) {
                    std::vector<NcmContentInfo> infos(64);
                    s32 found = 0, good = 0;
                    if (R_FAILED(ncmContentMetaDatabaseListContentInfo(&database, &found, infos.data(), infos.size(), &keys[i], 0))) found = 0;
                    for (s32 k = 0; k < found; k++) {
                        u64 expected = 0;
                        s64 size = -1;
                        ncmContentInfoSizeToU64(&infos[k], &expected);
                        if (R_SUCCEEDED(ncmContentStorageGetSizeFromContentId(&storage, &size, &infos[k].content_id)) && static_cast<u64>(size) == expected) good++;
                    }
                    text += Format("; %s %016lx v%u: %d of %d files complete", id == NcmStorageId_SdCard ? "sd" : "nand", keys[i].id, keys[i].version, good, found);
                }
                ncmContentStorageClose(&storage);
            }
            ncmContentMetaDatabaseClose(&database);
        }
        ncmExit();
        return {true, text.empty() ? "not installed" : text.substr(2), {}};
    }
}
#endif
