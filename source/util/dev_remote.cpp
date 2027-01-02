#ifdef DEV_REMOTE
#include "util/dev_remote.hpp"
#include "util/ftp_queue.hpp"
#include "util/app_update.hpp"
#include "util/curl.hpp"
#include "util/ftp_bundle.hpp"
#include "ui/ftpInstallPage.hpp"

#include <iomanip>
#include <map>
#include <sstream>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <mutex>
#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <poll.h>
#include <set>
#include <sys/socket.h>
#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <switch.h>
#include "ui/MainApplication.hpp"
#include "util/dev_remote_server.hpp"
#include "util/dev_speed.hpp"
#include "util/ftp_client.hpp"

// The Makefile links with --wrap for these, so the pages and Plutonium stay unchanged.
extern "C" {
    void __real_padUpdate(PadState* pad);
    void __real_SDL_RenderPresent(SDL_Renderer* renderer);
    Result __real_swkbdShow(SwkbdConfig* config, char* out, size_t size);
    size_t __real_hidGetTouchScreenStates(HidTouchScreenState* states, size_t count);
    ssize_t __real_recv(int socket, void* data, size_t size, int flags);
    ssize_t __real_send(int socket, const void* data, size_t size, int flags);
    int __real_poll(struct pollfd* list, nfds_t count, int timeout);
    int __real_connect(int socket, const struct sockaddr* address, socklen_t size);
}

namespace inst::dev
{
    std::atomic<std::uint64_t> pretendInstalled{0};
    std::atomic<bool> stopBeforeInstall{false};
    std::atomic<bool> pretendUnsigned{false};
    std::string pretendVersion;

    namespace {
        constexpr std::uint16_t kPort = 28780;
        constexpr int kPressFrames = 3;
        constexpr int kSettleFrames = 4;
        constexpr std::size_t kLogLines = 4000;
        const char* const kSlots[] = {"cyberfoil-dev-a.nro", "cyberfoil-dev-b.nro"};

        Server g_server;
        std::string g_folder = "sdmc:/switch/";
        int g_slot = -1;
        const auto g_started = std::chrono::steady_clock::now();

        std::mutex g_mutex;
        std::condition_variable g_changed;
        // Buttons stay down for whole frames, as on a real controller, because one
        // frame can read the controller more than once.
        std::atomic<u64> g_buttons{0};
        int g_framesDown = 0;
        int g_framesSettle = 0;
        struct { bool down = false; int fromX = 0, fromY = 0, toX = 0, toY = 0, frames = 1; } g_touch;
        bool g_wantShot = false;
        std::vector<std::uint8_t> g_shot;
        std::string g_keyboardText;
        bool g_hasKeyboardText = false;
        std::deque<std::string> g_log;
        std::atomic<bool> g_wantClose{false};
        std::atomic<bool> g_closing{false};

        struct Button { const char* name; u64 value; };
        constexpr Button kButtons[] = {
            {"A", HidNpadButton_A}, {"B", HidNpadButton_B}, {"X", HidNpadButton_X}, {"Y", HidNpadButton_Y},
            {"L", HidNpadButton_L}, {"R", HidNpadButton_R}, {"ZL", HidNpadButton_ZL}, {"ZR", HidNpadButton_ZR},
            {"PLUS", HidNpadButton_Plus}, {"MINUS", HidNpadButton_Minus},
            {"UP", HidNpadButton_Up}, {"DOWN", HidNpadButton_Down}, {"LEFT", HidNpadButton_Left}, {"RIGHT", HidNpadButton_Right},
            {"LSTICK", HidNpadButton_StickL}, {"RSTICK", HidNpadButton_StickR},
        };

        // Starts the input, which the drawing of frames ends, and waits for that.
        Reply HoldFor(int frames, const std::function<void()>& start)
        {
            std::unique_lock lock(g_mutex);
            g_framesDown = frames;
            g_framesSettle = kSettleFrames;
            start();
            if (!g_changed.wait_for(lock, std::chrono::seconds(15), [] { return g_framesDown == 0 && g_framesSettle == 0; })) {
                g_buttons = 0;
                g_touch.down = false;
                g_framesDown = g_framesSettle = 0;
                return {false, "The app did not draw for 15 seconds", {}};
            }
            return {};
        }

        // "A" or "DOWN 30": a button and, optionally, how many frames to hold it.
        Reply Press(const std::string& arguments)
        {
            const auto space = arguments.find(' ');
            const std::string name = arguments.substr(0, space);
            const int frames = space == std::string::npos ? kPressFrames : std::atoi(arguments.c_str() + space);
            u64 value = 0;
            for (const auto& button : kButtons) if (name == button.name) value = button.value;
            if (value == 0) return {false, "Unknown button", {}};
            if (frames < 1 || frames > 600) return {false, "Hold for 1 to 600 frames", {}};

            return HoldFor(frames, [value] { g_buttons = value; });
        }

        // "X Y [FRAMES [X2 Y2]]": a finger, which moves to the second place if given.
        Reply TouchScreen(const std::string& arguments)
        {
            std::istringstream in(arguments);
            int x = -1, y = -1, frames = 4, toX, toY;
            in >> x >> y;
            if (!(in >> frames)) frames = 4;
            if (!(in >> toX >> toY)) toX = x, toY = y;
            for (const int value : {x, toX}) if (value < 0 || value > 1279) return {false, "X is 0 to 1279", {}};
            for (const int value : {y, toY}) if (value < 0 || value > 719) return {false, "Y is 0 to 719", {}};
            if (frames < 1 || frames > 600) return {false, "Touch for 1 to 600 frames", {}};
            return HoldFor(frames, [=] { g_touch = {true, x, y, toX, toY, frames}; });
        }

        // A lost network, for everything but the control connection.
        std::atomic<std::int64_t> g_offlineUntil{0};
        std::atomic<bool> g_offlineBreaks{false}; // Connections do not survive it.
        std::set<int> g_broken; // Under g_mutex.

        std::int64_t Now() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - g_started).count(); }

        bool IsControl(int socket)
        {
            sockaddr_in own{};
            socklen_t size = sizeof(own);
            return getsockname(socket, reinterpret_cast<sockaddr*>(&own), &size) == 0 && ntohs(own.sin_port) == kPort;
        }

        bool IsOffline(int socket)
        {
            if (Now() >= g_offlineUntil || IsControl(socket)) return false;
            if (g_offlineBreaks) {
                std::lock_guard lock(g_mutex);
                g_broken.insert(socket);
            }
            return true;
        }

        bool IsBroken(int socket)
        {
            std::lock_guard lock(g_mutex);
            return g_broken.count(socket) != 0;
        }

        int g_freeHandles = 0;

        // The launcher keeps its process, so services that an app does not close take
        // handles away from the next one. Fills the table for a moment: only call this
        // before other threads exist.
        int CountFreeHandles()
        {
            std::vector<Handle> handles;
            handles.reserve(2048);
            u64 value = 0;
            while (handles.size() < handles.capacity() && R_SUCCEEDED(svcGetInfo(&value, InfoType_ResourceLimit, INVALID_HANDLE, 0)))
                handles.push_back(static_cast<Handle>(value));
            for (const Handle handle : handles) svcCloseHandle(handle);
            return static_cast<int>(handles.size());
        }

        Reply Screenshot()
        {
            std::unique_lock lock(g_mutex);
            g_shot.clear();
            g_wantShot = true;
            if (!g_changed.wait_for(lock, std::chrono::seconds(15), [] { return !g_wantShot; })) {
                g_wantShot = false;
                return {false, "The app did not draw for 15 seconds", {}};
            }
            if (g_shot.empty()) return {false, "Could not read the screen", {}};
            return {true, "png", std::move(g_shot)};
        }

        // Runs on the drawing thread, just before the frame is shown.
        void Capture(SDL_Renderer* renderer)
        {
            int width = 0, height = 0;
            if (SDL_GetRendererOutputSize(renderer, &width, &height) != 0) return;
            SDL_Surface* surface = SDL_CreateRGBSurfaceWithFormat(0, width, height, 24, SDL_PIXELFORMAT_RGB24);
            if (!surface) return;
            std::vector<std::uint8_t> png(static_cast<std::size_t>(width) * height * 3 + 65536);
            if (SDL_RenderReadPixels(renderer, nullptr, SDL_PIXELFORMAT_RGB24, surface->pixels, surface->pitch) == 0) {
                if (SDL_RWops* out = SDL_RWFromMem(png.data(), static_cast<int>(png.size()))) {
                    if (IMG_SavePNG_RW(surface, out, 0) == 0) {
                        png.resize(static_cast<std::size_t>(SDL_RWtell(out)));
                        g_shot = std::move(png);
                    }
                    SDL_RWclose(out);
                }
            }
            SDL_FreeSurface(surface);
        }

        bool WaitUntilClosing()
        {
            g_wantClose = true;
            for (int i = 0; i < 100 && !g_closing; i++) svcSleepThread(50'000'000);
            if (!g_closing) g_wantClose = false;
            return g_closing;
        }

        Reply Load(const std::string& name, std::size_t size, const Server::Read& read)
        {
            if (name == "RECEIVE") return TestReceive(size, read);
            if (!envHasNextLoad()) return {false, "This launcher cannot start another build", {}};
            if (inst::ui::mainApp->IsInstallWorkActive()) return {false, "An installation is running", {}};
            // The running file stays open, so the two names take turns.
            const int slot = g_slot == 0 ? 1 : 0;
            const std::string path = g_folder + kSlots[slot];
            FILE* file = std::fopen(path.c_str(), "wb");
            if (!file) return {false, "Could not write to the SD card", {}};
            std::vector<std::uint8_t> buffer(1024 * 1024);
            std::size_t done = 0;
            bool valid = true;
            while (valid && done < size) {
                const std::size_t wanted = std::min(buffer.size(), size - done);
                valid = read(buffer.data(), wanted) == wanted && std::fwrite(buffer.data(), 1, wanted, file) == wanted;
                if (valid && done == 0) valid = wanted > 0x14 && std::memcmp(buffer.data() + 0x10, "NRO0", 4) == 0;
                done += wanted;
            }
            if (std::fclose(file) != 0) valid = false;
            if (!valid) {
                std::remove(path.c_str());
                return {false, "The file is not a complete NRO", {}};
            }
            char host[20];
            std::snprintf(host, sizeof(host), "%08x_NXLINK_", static_cast<unsigned>(__nxlink_host.s_addr));
            if (R_FAILED(envSetNextLoad(path.c_str(), (path + " " + host).c_str()))) return {false, "Could not select the new build", {}};
            if (!WaitUntilClosing()) return {false, "The app is busy or shows a dialog", {}};
            return {true, kSlots[slot], {}};
        }

        Reply Command(const std::string& name, const std::string& arguments)
        {
            if (name == "DOWNLOAD") return TestDownload(arguments);
            if (name == "PARALLEL") return TestParallel(arguments);
            if (name == "MODE") {
                const bool wlan = arguments.find("wlan") != std::string::npos, boost = arguments.find("boost") != std::string::npos;
                const Result first = appletSetWirelessPriorityMode(wlan ? AppletWirelessPriorityMode_OptimizedForWlan : AppletWirelessPriorityMode_Default);
                const Result second = appletSetCpuBoostMode(boost ? ApmCpuBoostMode_FastLoad : ApmCpuBoostMode_Normal);
                s32 signal = 0;
                if (R_SUCCEEDED(wlaninfInitialize())) {
                    wlaninfGetRSSI(&signal);
                    wlaninfExit();
                }
                char text[96];
                std::snprintf(text, sizeof(text), "wireless 0x%x, cpu 0x%x, signal %d dBm", first, second, static_cast<int>(signal));
                return {R_SUCCEEDED(first) && R_SUCCEEDED(second), text, {}};
            }
            if (name == "UDP") return TestUdp(arguments);
            if (name == "WRITE") return TestWrite(arguments);
            if (name == "OFFLINE") {
                // SECONDS [break]
                const int seconds = std::atoi(arguments.c_str());
                if (seconds < 1 || seconds > 600) return {false, "For 1 to 600 seconds", {}};
                g_offlineBreaks = arguments.find("break") != std::string::npos;
                g_offlineUntil = Now() + seconds * 1000;
                Log("offline for %d s%s", seconds, g_offlineBreaks ? ", connections break" : "");
                return {true, arguments, {}};
            }
            if (name == "VERSION") {
                pretendVersion = arguments;
                return {true, arguments, {}};
            }
            if (name == "CONTENT") return CheckContent(arguments);
            if (name == "DRYRUN") {
                stopBeforeInstall = arguments != "off";
                // Files in the SD card's content storage, to see whether anything is left behind.
                s32 count = -1;
                NcmContentStorage storage{};
                if (R_SUCCEEDED(ncmInitialize())) {
                    if (R_SUCCEEDED(ncmOpenContentStorage(&storage, NcmStorageId_SdCard))) {
                        if (R_FAILED(ncmContentStorageGetContentCount(&storage, &count))) count = -1;
                        ncmContentStorageClose(&storage);
                    }
                    ncmExit();
                }
                return {true, std::string(stopBeforeInstall ? "on" : "off") + ", files on the SD card: " + std::to_string(count), {}};
            }
            if (name == "FIND") {
                inst::ftp::Library library;
                inst::ftp::LoadLibrary(library);
                std::string lines;
                for (const auto& file : library.files)
                    if (lines.size() < 60000 && file.path.find(arguments) != std::string::npos) lines += std::to_string(file.size / 1048576) + " MB  " + file.path + "\n";
                return {true, "text", std::vector<std::uint8_t>(lines.begin(), lines.end())};
            }
            if (name == "TREE") {
                // DEPTH PATH: every file below a folder of the server, not only games.
                const auto space = arguments.find(' ');
                const int depth = std::atoi(arguments.c_str());
                if (space == std::string::npos || depth < 1) return {false, "Give a depth and a folder", {}};
                std::atomic<bool> cancel{false};
                inst::ftp::DirectoryLister lister(inst::ftp::LoadProfile(), cancel);
                std::deque<std::pair<std::string, int>> folders{{arguments.substr(space + 1), depth}};
                std::string lines;
                const auto until = Now() + 50'000;
                if (depth == 99) {
                    // All at once, which needs only one data connection.
                    const std::string root = arguments.substr(space + 1);
                    const bool ok = lister.ListTree(root, [&](inst::ftp::TreeFolder&& folder) {
                        for (const auto& entry : folder.entries)
                            lines += (entry.isDirectory ? std::string("dir") : std::to_string(entry.size / 1024) + " KB") + "  " + inst::ftp::JoinPath(folder.path, entry.name).substr(root.size() + 1) + "\n";
                        if (Now() > until || lines.size() > 30'000'000) cancel = true;
                    });
                    lines += ok && !cancel ? "... complete\n" : "... not complete\n";
                    folders.clear();
                }
                while (!folders.empty() && lines.size() < 400000 && Now() < until) {
                    const auto [path, left] = folders.front();
                    folders.pop_front();
                    std::vector<inst::ftp::Entry> entries;
                    const auto status = lister.List(path, entries);
                    if (!status.ok) { lines += "! " + path + "  " + status.error + "\n"; continue; }
                    for (const auto& entry : entries) {
                        const std::string full = inst::ftp::JoinPath(path, entry.name);
                        lines += (entry.isDirectory ? std::string("dir") : std::to_string(entry.size / 1024) + " KB") + "  " + full + "\n";
                        if (entry.isDirectory && left > 1) folders.emplace_back(full, left - 1);
                    }
                }
                if (!folders.empty()) lines += "... " + std::to_string(folders.size()) + " folders not read\n";
                return {true, "text", std::vector<std::uint8_t>(lines.begin(), lines.end())};
            }
            if (name == "CARD") {
                // FOLDER: files and empty folders below a folder of the SD card.
                if (arguments.empty() || arguments.find("..") != std::string::npos) return {false, "Give a folder", {}};
                const std::string root = "sdmc:/" + arguments;
                std::error_code error;
                std::string lines;
                int count = 0;
                if (!std::filesystem::is_directory(root, error)) lines = "(no such folder)\n";
                else for (std::filesystem::recursive_directory_iterator it(root, error), end; !error && it != end && count < 2000; it.increment(error), count++) {
                    std::error_code ignored;
                    const std::string path = it->path().string().substr(root.size());
                    if (!it->is_directory(ignored)) lines += std::to_string(it->file_size(ignored)) + "  " + path + "\n";
                    else if (std::filesystem::is_empty(it->path(), ignored)) lines += "empty  " + path + "\n";
                }
                if (lines.empty()) lines = "(empty)\n";
                return {true, "text", std::vector<std::uint8_t>(lines.begin(), lines.end())};
            }
            if (name == "MANY") {
                // CONNECTIONS SECONDS FOLDER: reads every file below a folder and discards it.
                int connections = 0, seconds = 0;
                std::string folder;
                std::istringstream in(arguments);
                in >> connections >> seconds;
                std::getline(in >> std::ws, folder);
                if (connections < 1 || connections > 3 || seconds < 1 || folder.empty()) return {false, "Bad arguments", {}};
                const auto profile = inst::ftp::LoadProfile();
                std::atomic<bool> cancel{false};
                std::vector<std::pair<std::string, std::uint64_t>> files;
                inst::ftp::DirectoryLister(profile, cancel).ListTree(folder, [&](inst::ftp::TreeFolder&& part) {
                    for (const auto& entry : part.entries) if (!entry.isDirectory && entry.size > 0) files.emplace_back(inst::ftp::JoinPath(part.path, entry.name), entry.size);
                });
                const auto start = Now();
                std::atomic<std::size_t> next{0}, done{0};
                std::atomic<std::uint64_t> bytes{0};
                std::atomic<int> retries{0};
                std::atomic<std::int64_t> longest{0};
                std::vector<std::thread> threads;
                for (int i = 0; i < connections; i++) threads.emplace_back([&] {
                    inst::ftp::StreamControl control;
                    control.canceled = [&] { return Now() > start + seconds * 1000; };
                    control.onRetry = [&](int) { retries++; };
                    inst::ftp::RangeReader reader(profile, "/", control);
                    for (std::size_t index; (index = next++) < files.size() && !control.canceled();) {
                        const auto began = Now();
                        reader.Open(files[index].first);
                        if (!reader.Stream(0, files[index].second, [&](const std::uint8_t*, std::size_t size) { bytes += size; return true; }).ok) break;
                        done++;
                        longest = std::max<std::int64_t>(longest, Now() - began);
                    }
                });
                for (auto& thread : threads) thread.join();
                char text[160];
                std::snprintf(text, sizeof(text), "%d of %d files, %.1f MB in %.1f s, %d retries, longest %.1f s", static_cast<int>(done), static_cast<int>(files.size()), bytes / 1048576.0, (Now() - start) / 1000.0, retries.load(), longest / 1000.0);
                return {true, text, {}};
            }
            if (name == "HTTPS") {
                std::string hash;
                const std::string error = inst::update::Fetch(arguments, 64 * 1024 * 1024, nullptr, "", &hash, {});
                return {error.empty(), error.empty() ? hash : error, {}};
            }
            if (name == "LEAK") {
                inst::curl::leakOnStop = true;
                return {};
            }
            if (name == "UNSIGNED") {
                pretendUnsigned = arguments != "off";
                return {true, std::string(inst::config::validateNCAs ? "signatures are checked" : "signatures are not checked"), {}};
            }
            if (name == "PRETEND") {
                pretendInstalled = std::strtoull(arguments.c_str(), nullptr, 16);
                return {};
            }
            if (name == "INSTALLED") {
                // What the console reports, next to the newest file on the server.
                inst::ftp::Library library;
                inst::ftp::LoadLibrary(library);
                std::map<std::uint64_t, std::uint32_t> newest;
                std::map<std::uint64_t, int> dlc;
                for (const auto& file : library.files) {
                    const auto id = inst::ftp::IdentifyPackage(file.path);
                    if (id.kind == inst::ftp::PackageKind::Update) newest[id.titleId] = std::max(newest[id.titleId], inst::ftp::PackageVersion(id));
                    if (id.kind == inst::ftp::PackageKind::Dlc) dlc[id.baseTitleId]++;
                }
                const auto installed = inst::ui::PlayablePackages();
                std::ostringstream text;
                text << installed.size() << " titles";
                for (const auto& title : installed) {
                    text << "\n" << std::hex << std::setw(16) << std::setfill('0') << title.first << std::dec << " v" << title.second;
                    if ((title.first & 0xFFF) == 0) text << "; server: update v" << newest[title.first | 0x800] << ", DLC files " << dlc[title.first];
                }
                const std::string lines = text.str() + "\n";
                return {true, "text", std::vector<std::uint8_t>(lines.begin(), lines.end())};
            }
            if (name == "QUEUE") {
                // "missing" puts a file that does not exist at the front, to see how a failure is handled.
                inst::ftp::SavedQueue queue;
                if (!inst::ftp::LoadQueue(queue)) return {true, "empty", {}};
                if (arguments == "missing") {
                    if (inst::ui::mainApp->IsInstallWorkActive()) return {false, "An installation is running", {}};
                    queue.files.insert(queue.files.begin(), {{"/cyberfoil-test-missing.nsp", true, 1000, ""}, false, false});
                    if (!inst::ftp::SaveQueue(queue)) return {false, "Could not save the queue", {}};
                }
                std::string text = std::to_string(queue.files.size()) + " waiting";
                for (const auto& item : queue.files) text += "; " + item.file.path.substr(item.file.path.rfind('/') + 1) + (item.reinstall ? " (reinstall)" : "");
                return {true, text, {}};
            }
            if (name == "NETWORK") return SetNetwork(arguments);
            if (name == "PRESS") return Press(arguments);
            if (name == "TOUCH") return TouchScreen(arguments);
            if (name == "SHOT") return Screenshot();
            if (name == "PING") {
                const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - g_started).count();
                return {true, std::string(g_slot < 0 ? "other" : kSlots[g_slot]) + " up " + std::to_string(seconds) + "s " + APP_VERSION_FULL +
                    (appletGetAppletType() == AppletType_Application ? " application" : " applet") + ", free handles at start " + std::to_string(g_freeHandles) +
                    ", network errors " + std::to_string(g_server.Errors()) + " (last " + std::to_string(g_server.LastError()) + ")", {}};
            }
            if (name == "TEXT") {
                std::lock_guard lock(g_mutex);
                g_keyboardText = arguments;
                g_hasKeyboardText = true;
                return {};
            }
            if (name == "LOG") {
                std::lock_guard lock(g_mutex);
                Reply reply;
                for (const auto& line : g_log) {
                    reply.data.insert(reply.data.end(), line.begin(), line.end());
                    reply.data.push_back('\n');
                }
                return reply;
            }
            if (name == "QUIT") {
                if (inst::ui::mainApp->IsInstallWorkActive()) return {false, "An installation is running", {}};
                if (!WaitUntilClosing()) return {false, "The app is busy or shows a dialog", {}};
                return {};
            }
            return {false, "Unknown command", {}};
        }
    }

    void Start(int argc, char** argv)
    {
        g_freeHandles = CountFreeHandles();
        if (argc > 0 && argv[0]) {
            const std::string path = argv[0];
            const auto slash = path.rfind('/');
            const std::string file = slash == std::string::npos ? path : path.substr(slash + 1);
            for (int i = 0; i < 2; i++) if (file == kSlots[i]) g_slot = i;
            if (g_slot >= 0 && slash != std::string::npos) g_folder = path.substr(0, slash + 1);
        }
        if (__nxlink_host.s_addr != 0) appletSetAutoSleepDisabled(true);
    }

    void AttachToUi()
    {
        inst::ui::mainApp->AddThread([] {
            if (!g_wantClose || g_closing || inst::ui::mainApp->IsDialogOpen()) return;
            inst::ui::mainApp->Close(); // Refuses while the library is being refreshed.
            g_closing = !inst::ui::mainApp->IsShown();
        });
        if (g_server.Start(kPort, __nxlink_host.s_addr, Command, Load)) Log("Remote control ready");
    }

    void Stop()
    {
        g_server.Stop();
        if (__nxlink_host.s_addr != 0) appletSetAutoSleepDisabled(false);
    }

    void Log(const char* format, ...)
    {
        char text[512];
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_started).count();
        const int start = std::snprintf(text, sizeof(text), "%7.2f  ", seconds);
        va_list arguments;
        va_start(arguments, format);
        std::vsnprintf(text + start, sizeof(text) - start, format, arguments);
        va_end(arguments);
        std::lock_guard lock(g_mutex);
        g_log.emplace_back(text);
        if (g_log.size() > kLogLines) g_log.pop_front();
    }
}

extern "C" ssize_t __wrap_recv(int socket, void* data, size_t size, int flags)
{
    using namespace inst::dev;
    if (IsOffline(socket)) { errno = EAGAIN; return -1; }
    if (IsBroken(socket)) { errno = ECONNRESET; return -1; }
    return __real_recv(socket, data, size, flags);
}

extern "C" ssize_t __wrap_send(int socket, const void* data, size_t size, int flags)
{
    using namespace inst::dev;
    if (IsOffline(socket)) { errno = EAGAIN; return -1; }
    if (IsBroken(socket)) { errno = ECONNRESET; return -1; }
    return __real_send(socket, data, size, flags);
}

extern "C" int __wrap_connect(int socket, const struct sockaddr* address, socklen_t size)
{
    using namespace inst::dev;
    {
        std::lock_guard lock(g_mutex);
        g_broken.erase(socket); // The number is used again.
    }
    if (Now() < g_offlineUntil) { errno = ENETUNREACH; return -1; }
    return __real_connect(socket, address, size);
}

extern "C" int __wrap_poll(struct pollfd* list, nfds_t count, int timeout)
{
    using namespace inst::dev;
    bool offline = false;
    for (nfds_t i = 0; i < count; i++) offline = (list[i].fd >= 0 && IsOffline(list[i].fd)) || offline;
    if (!offline) return __real_poll(list, count, timeout);
    // Nothing arrives.
    for (nfds_t i = 0; i < count; i++) list[i].revents = 0;
    std::this_thread::sleep_for(std::chrono::milliseconds(timeout < 0 ? 100 : std::min(timeout, 1000)));
    return 0;
}

extern "C" void __wrap_padUpdate(PadState* pad)
{
    __real_padUpdate(pad);
    pad->buttons_cur |= inst::dev::g_buttons.load();
}

extern "C" size_t __wrap_hidGetTouchScreenStates(HidTouchScreenState* states, size_t count)
{
    using namespace inst::dev;
    const auto found = __real_hidGetTouchScreenStates(states, count);
    std::lock_guard lock(g_mutex);
    if (!g_touch.down || count == 0) return found;
    const int step = g_touch.frames - g_framesDown, last = std::max(1, g_touch.frames - 1);
    states[0].count = 1;
    states[0].touches[0].x = g_touch.fromX + (g_touch.toX - g_touch.fromX) * step / last;
    states[0].touches[0].y = g_touch.fromY + (g_touch.toY - g_touch.fromY) * step / last;
    return std::max<size_t>(found, 1);
}

extern "C" void __wrap_SDL_RenderPresent(SDL_Renderer* renderer)
{
    using namespace inst::dev;
    {
        std::lock_guard lock(g_mutex);
        if (g_wantShot && !g_closing) {
            Capture(renderer);
            g_wantShot = false;
            g_changed.notify_all();
        }
        if (g_framesDown > 0) {
            if (--g_framesDown == 0) {
                g_buttons = 0;
                g_touch.down = false;
            }
        } else if (g_framesSettle > 0 && --g_framesSettle == 0) {
            g_changed.notify_all();
        }
    }
    __real_SDL_RenderPresent(renderer);
}

// The system keyboard is outside the app, so TEXT answers it in advance.
extern "C" Result __wrap_swkbdShow(SwkbdConfig* config, char* out, size_t size)
{
    using namespace inst::dev;
    {
        std::lock_guard lock(g_mutex);
        if (g_hasKeyboardText && size > 0) {
            std::snprintf(out, size, "%s", g_keyboardText.c_str());
            g_hasKeyboardText = false;
            // The app resets its controller now and would see the button pressed again.
            g_buttons = 0;
            return 0;
        }
    }
    return __real_swkbdShow(config, out, size);
}
#endif
