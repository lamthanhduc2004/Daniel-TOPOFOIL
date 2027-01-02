#include "util/ftp_client.hpp"
#include "util/curl.hpp"
#ifdef DEV_REMOTE
#include "util/dev_remote.hpp"
#include "util/dev_speed.hpp"
#endif

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <curl/curl.h>
#include "util/config.hpp"
#include "util/ftp_library.hpp"
#include "util/ftp_transfer.hpp"
#include "util/json.hpp"

namespace inst::ftp {
    namespace {
        constexpr std::size_t kMaxListingBytes = 16U * 1024U * 1024U;
        const std::string kProfilePath = inst::config::appDir + "/ftp.json";

        struct CurlDeleter { void operator()(CURL* handle) const { curl_easy_cleanup(handle); } };
        struct SlistDeleter { void operator()(curl_slist* list) const { curl_slist_free_all(list); } };
        using CurlHandle = std::unique_ptr<CURL, CurlDeleter>;
        using CurlSlist = std::unique_ptr<curl_slist, SlistDeleter>;

        bool EnsureCurl()
        {
#ifdef __SWITCH__
            return inst::curl::Start();
#else
            static const bool ok = curl_global_init(CURL_GLOBAL_ALL) == CURLE_OK;
            return ok;
#endif
        }

        struct Buffer {
            std::string data;
            std::size_t limit = 0;
        };

        std::size_t WriteBuffer(char* bytes, std::size_t size, std::size_t count, void* userData)
        {
            auto& buffer = *static_cast<Buffer*>(userData);
            const std::size_t length = size * count;
            if (length > buffer.limit - buffer.data.size()) return 0;
            buffer.data.append(bytes, length);
            return length;
        }

        int CheckCancel(void* userData, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
        {
            return static_cast<const std::atomic<bool>*>(userData)->load() ? 1 : 0;
        }

        #ifdef DEV_REMOTE
        // Only command names and reply codes: never the login or the address.
        std::atomic<std::size_t> g_treeBytes{0};

        int TraceCommand(CURL* handle, curl_infotype type, char* data, std::size_t size, void*)
        {
            if (type != CURLINFO_HEADER_IN && type != CURLINFO_HEADER_OUT) return 0;
            std::string word(data, std::min<std::size_t>(size, 4));
            word.resize(std::min(word.find_first_of(" \r\n-"), word.size()));
            const std::string line(data, size);
            const auto port = line.find("(|||");
            if (word == "229" && port != std::string::npos) word += " port " + line.substr(port + 4, 5);
            inst::dev::Log("ftp %04x %s %s", static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(handle) >> 4 & 0xFFFF), type == CURLINFO_HEADER_OUT ? ">" : "<", word.c_str());
            return 0;
        }
        #endif

        Status Fail(const std::string& message) { return {false, false, message}; }

        Status Classify(CURLcode code, const char* detail, const std::atomic<bool>& cancel)
        {
            if (code == CURLE_OK) return {true, false, ""};
            if (code == CURLE_ABORTED_BY_CALLBACK || cancel.load()) return {false, true, "Canceled."};
            switch (code) {
                case CURLE_COULDNT_RESOLVE_HOST:
                    return Fail("Server name not found. Check the address, or use the NAS IP address.");
                case CURLE_COULDNT_CONNECT:
                    return Fail("Could not connect. Check the address and port, and that FTP is enabled on the NAS.");
                case CURLE_OPERATION_TIMEDOUT:
                case CURLE_FTP_ACCEPT_TIMEOUT:
                    return Fail("The server did not respond in time. Check the network and the NAS firewall (passive FTP ports).");
                case CURLE_LOGIN_DENIED:
                    return Fail("Login denied. Check the username and password, and that the account may use FTP.");
                case CURLE_REMOTE_ACCESS_DENIED:
                    return {false, false, "The folder does not exist, or this account has no access to it.", true};
                case CURLE_REMOTE_FILE_NOT_FOUND:
                    return Fail("The file does not exist, or this account may not read it.");
                case CURLE_USE_SSL_FAILED:
                    return Fail("The server does not accept FTPS. Enable FTP over TLS on the NAS, or set Security to FTP.");
                case CURLE_SSL_CONNECT_ERROR:
                    return Fail("The secure connection could not be established.");
                default: {
                    std::string message = curl_easy_strerror(code);
                    if (detail != nullptr && detail[0] != '\0') message += ": " + std::string(detail);
                    return Fail(message);
                }
            }
        }

        Status Describe(CURLcode code, const char* detail, const std::atomic<bool>& cancel)
        {
            Status status = Classify(code, detail, cancel);
            if (status.ok || status.canceled) return status;
            // A server at its connection limit may also refuse a login that worked before.
            status.transient = !status.accessDenied && code != CURLE_REMOTE_FILE_NOT_FOUND && code != CURLE_USE_SSL_FAILED;
            status.detail = "curl " + std::to_string(static_cast<int>(code));
            if (detail != nullptr && detail[0] != '\0') status.detail += ": " + std::string(detail);
            return status;
        }

        // Owns everything curl keeps pointers to for the duration of a request.
        class Request {
        public:
            Request(const Profile& profile, std::size_t limit, const std::atomic<bool>& cancel)
                : host_(profile.host), port_(profile.port), cancel_(cancel)
            {
                buffer_.limit = limit;
                if (!EnsureCurl()) return;
                // Ask for UTF-8 names; '*' ignores servers without the command.
                quote_.reset(curl_slist_append(nullptr, "*OPTS UTF8 ON"));
                handle_.reset(curl_easy_init());
                if (!handle_) return;
                Set(CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_FTP));
                Set(CURLOPT_PROXY, "");
                if (!profile.username.empty()) {
                    Set(CURLOPT_USERNAME, profile.username.c_str());
                    Set(CURLOPT_PASSWORD, profile.password.c_str());
                }
                if (quote_) Set(CURLOPT_QUOTE, quote_.get());
                Set(CURLOPT_FTP_FILEMETHOD, static_cast<long>(CURLFTPMETHOD_SINGLECWD));
                // Reuse the control address: a NAS may advertise an unreachable one.
                Set(CURLOPT_FTP_SKIP_PASV_IP, 1L);
                if (profile.useTls) {
                    // Require TLS for commands and data; never fall back to plain FTP.
                    // NAS certificates are normally self-signed, so, as for existing
                    // Remote requests, the certificate itself is not verified.
                    Set(CURLOPT_USE_SSL, static_cast<long>(CURLUSESSL_ALL));
                    Set(CURLOPT_SSL_VERIFYPEER, 0L);
                    Set(CURLOPT_SSL_VERIFYHOST, 0L);
                }
                Set(CURLOPT_NOSIGNAL, 1L);
                #ifdef DEV_REMOTE
                Set(CURLOPT_VERBOSE, 1L);
                Set(CURLOPT_DEBUGFUNCTION, TraceCommand);
                if (inst::dev::curlBufferSize > 0) Set(CURLOPT_BUFFERSIZE, inst::dev::curlBufferSize.load());
                #endif
                Set(CURLOPT_CONNECTTIMEOUT_MS, 15000L);
                Set(CURLOPT_FTP_RESPONSE_TIMEOUT, 20L);
                Set(CURLOPT_LOW_SPEED_LIMIT, 1L);
                Set(CURLOPT_LOW_SPEED_TIME, 20L);
                Set(CURLOPT_ERRORBUFFER, error_);
                Set(CURLOPT_NOPROGRESS, 0L);
                Set(CURLOPT_XFERINFOFUNCTION, CheckCancel);
                Set(CURLOPT_XFERINFODATA, const_cast<std::atomic<bool>*>(&cancel_));
                ReceiveListing();
                ready_ = true;
            }

            // The normal state: replies are collected in memory.
            void ReceiveListing()
            {
                Set(CURLOPT_CUSTOMREQUEST, static_cast<char*>(nullptr));
                Set(CURLOPT_WRITEFUNCTION, WriteBuffer);
                Set(CURLOPT_WRITEDATA, &buffer_);
            }

            template<class T> void Set(CURLoption option, T value) { curl_easy_setopt(handle_.get(), option, value); }
            bool Ready() const { return ready_; }
            // The connection is kept, so the next target needs no new login.
            bool SetTarget(const std::string& path, bool directory)
            {
                if (!ready_) return false;
                const std::string url = BuildUrl(host_, port_, path, directory);
                if (url.empty()) return false;
                Set(CURLOPT_URL, url.c_str());
                return true;
            }
            CURLcode Perform()
            {
                buffer_.data.clear();
                error_[0] = '\0';
                return curl_easy_perform(handle_.get());
            }
            // A busy NAS, or one waking its disks, can be silent for a long time.
            // curl also counts the login time against the data connection limit.
            void AllowSlowReplies()
            {
                Set(CURLOPT_CONNECTTIMEOUT_MS, 45000L);
                Set(CURLOPT_FTP_RESPONSE_TIMEOUT, 45L);
                Set(CURLOPT_LOW_SPEED_TIME, 45L);
            }
            long ResponseCode() const
            {
                long response = 0;
                curl_easy_getinfo(handle_.get(), CURLINFO_RESPONSE_CODE, &response);
                return response;
            }
            Status Result(CURLcode code) const { return Describe(code, error_, cancel_); }
            const std::string& Data() const { return buffer_.data; }

        private:
            std::string host_;
            int port_;
            const std::atomic<bool>& cancel_;
            Buffer buffer_;
            char error_[CURL_ERROR_SIZE] = {};
            CurlSlist quote_;
            CurlHandle handle_; // Destroyed first: curl still references the members above.
            bool ready_ = false;
        };

        bool HasContainerMagic(const std::string& name, const std::vector<std::uint8_t>& head)
        {
            const auto dot = name.rfind('.');
            const bool cartridge = dot != std::string::npos && dot + 1 < name.size() && (name[dot + 1] == 'x' || name[dot + 1] == 'X');
            const std::size_t offset = cartridge ? 0x100 : 0;
            const char* magic = cartridge ? "HEAD" : "PFS0";
            return head.size() >= offset + 4 && std::memcmp(head.data() + offset, magic, 4) == 0;
        }
    }

    struct DirectoryLister::State {
        Request request;
        bool useList = false; // The server rejected MLSD.
        // Once logged in, only the data connection is opened, which takes
        // milliseconds. Some networks drop one now and then; do not wait long for it.
        void LoggedIn() { request.Set(CURLOPT_CONNECTTIMEOUT_MS, 5000L); loggedIn = true; }
        bool loggedIn = false;
    };

    DirectoryLister::DirectoryLister(const Profile& profile, const std::atomic<bool>& cancel)
        : state(new State{Request(profile, kMaxListingBytes, cancel)}) {}
    DirectoryLister::~DirectoryLister() = default;

    void DirectoryLister::AllowSlowReplies()
    {
        if (!this->state->request.Ready()) return;
        this->state->request.AllowSlowReplies();
        if (this->state->loggedIn) this->state->LoggedIn();
    }

    Status DirectoryLister::List(const std::string& path, std::vector<Entry>& entries)
    {
        entries.clear();
        Request& request = this->state->request;
        if (!request.SetTarget(path, true)) return Fail("Invalid server address, port or folder.");

        // MLSD is unambiguous; fall back to LIST for servers that reject it.
        CURLcode code = CURLE_OK;
        Listing listing;
        if (!this->state->useList) {
            request.Set(CURLOPT_CUSTOMREQUEST, "MLSD");
            code = request.Perform();
            if (code == CURLE_OK) listing = ParseMlsd(request.Data());
        }
        // A 4xx reply only means "not now", so it says nothing about MLSD support.
        const bool rejected = code == CURLE_FTP_COULDNT_RETR_FILE && request.ResponseCode() / 100 != 4;
        if (this->state->useList || rejected || (code == CURLE_OK && listing.entries.empty() && listing.unparsedLines > 0)) {
            request.Set(CURLOPT_CUSTOMREQUEST, static_cast<char*>(nullptr));
            code = request.Perform();
            if (code == CURLE_OK) {
                listing = ParseUnixList(request.Data());
                this->state->useList = true;
            }
        }
        // Some servers let an account enter a folder but refuse to list it.
        // 4xx replies are temporary, such as no free data port or too many users.
        if (code == CURLE_FTP_COULDNT_RETR_FILE) {
            Status refused = request.Result(code);
            if (!refused.canceled) {
                refused.transient = request.ResponseCode() / 100 == 4;
                refused.accessDenied = !refused.transient;
                refused.error = refused.transient ? "The server is busy and could not send the folder list." : "The server refused to list this folder.";
            }
            return refused;
        }
        const Status status = request.Result(code);
        if (!status.ok) return status;
        this->state->LoggedIn();
        if (listing.entries.empty() && listing.unparsedLines > 0)
            return Fail("The server returned a folder listing in an unsupported format.");
        entries = std::move(listing.entries);
        SortEntries(entries);
        return status;
    }

    void DirectoryLister::UseList() { this->state->useList = true; }

    bool DirectoryLister::ListTree(const std::string& root, const std::function<void(TreeFolder&&)>& onFolder)
    {
        Request& request = this->state->request;
        if (!request.SetTarget(root, true)) return false;
        RecursiveListParser parser(root, onFolder);
        curl_write_callback write = [](char* bytes, std::size_t size, std::size_t count, void* userData) -> std::size_t {
            #ifdef DEV_REMOTE
            g_treeBytes += size * count;
            #endif
            return static_cast<RecursiveListParser*>(userData)->Feed(bytes, size * count) ? size * count : 0;
        };
        request.Set(CURLOPT_CUSTOMREQUEST, "LIST -R");
        request.Set(CURLOPT_WRITEFUNCTION, write);
        request.Set(CURLOPT_WRITEDATA, &parser);
        // It may take minutes as long as data arrives. Some servers read many
        // folders before they send anything.
        request.Set(CURLOPT_FTP_RESPONSE_TIMEOUT, 90L);
        request.Set(CURLOPT_LOW_SPEED_TIME, 90L);
        const CURLcode code = request.Perform();
        #ifdef DEV_REMOTE
        inst::dev::Log("tree: curl %d, %zu bytes, stopped at: %s", static_cast<int>(code), g_treeBytes.exchange(0), parser.Rejected().c_str());
        #endif
        request.ReceiveListing();
        request.AllowSlowReplies();
        if (code == CURLE_OK) this->state->LoggedIn();
        // What arrived before a lost connection is still good.
        return code != CURLE_WRITE_ERROR;
    }

    Status ListAllFiles(const Profile& profile, const std::string& root, std::vector<LibraryFile>& files, const std::atomic<bool>& cancel)
    {
        constexpr std::size_t kMaxFiles = 50'000;
        files.clear();
        std::set<std::string> read, wanted{root};
        const auto add = [&](const std::string& path, const std::vector<Entry>& entries) {
            if (!read.insert(path).second) return;
            for (const auto& entry : entries) {
                const std::string full = JoinPath(path, entry.name);
                if (!entry.isDirectory) files.push_back({full, entry.hasSize, entry.size, entry.modified});
                else if (!entry.isSymlink) wanted.insert(full);
            }
        };
        DirectoryLister lister(profile, cancel);
        // One request for everything, then what it has left out.
        if (!lister.ListTree(root, [&](TreeFolder&& folder) { add(folder.path, folder.entries); })) {
            read.clear();
            wanted = {root};
            files.clear();
        }
        for (;;) {
            const auto next = std::find_if(wanted.begin(), wanted.end(), [&](const std::string& path) { return read.count(path) == 0; });
            if (next == wanted.end()) break;
            const std::string path = *next;
            std::vector<Entry> entries;
            Status status;
            for (int attempt = 0; attempt < 4; attempt++) {
                for (int waited = 0; waited < attempt * 2000 && !cancel; waited += 100) std::this_thread::sleep_for(std::chrono::milliseconds(100));
                if (cancel) return {false, true, "Canceled."};
                entries.clear();
                status = lister.List(path, entries);
                if (status.ok || status.canceled || !status.transient) break;
            }
            if (!status.ok) return status;
            add(path, entries);
            if (files.size() > kMaxFiles) return Fail("The folder contains too many files.");
        }
        std::sort(files.begin(), files.end(), [](const LibraryFile& a, const LibraryFile& b) { return a.path < b.path; });
        return {true, false, ""};
    }

    Status ListDirectory(const Profile& profile, const std::string& path, std::vector<Entry>& entries, const std::atomic<bool>& cancel)
    {
        return DirectoryLister(profile, cancel).List(path, entries);
    }

    Status ReadRange(const Profile& profile, const std::string& path, std::uint64_t offset, std::size_t size,
        std::vector<std::uint8_t>& data, const std::atomic<bool>& cancel)
    {
        data.clear();
        if (size == 0) return {true, false, ""};
        Request request(profile, size, cancel);
        if (!request.SetTarget(path, false)) return Fail("Invalid server address, port or file path.");
        const std::string range = std::to_string(offset) + "-" + std::to_string(offset + size - 1);
        request.Set(CURLOPT_RANGE, range.c_str());
        const Status status = request.Result(request.Perform());
        if (!status.ok) return status;
        if (request.Data().size() != size)
            return Fail("The server returned " + std::to_string(request.Data().size()) + " of " + std::to_string(size) + " requested bytes.");
        data.assign(request.Data().begin(), request.Data().end());
        return status;
    }

    struct RangeReader::State {
        Profile profile;
        std::string path;
        StreamControl control;
        std::atomic<bool> stop{false};
        std::unique_ptr<Request> request;
        bool connected = false; // The server has sent data before.
        const Sink* sink = nullptr;

        static std::size_t Write(char* bytes, std::size_t size, std::size_t count, void* userData)
        {
            const std::size_t length = size * count;
            return (*static_cast<State*>(userData)->sink)(reinterpret_cast<const std::uint8_t*>(bytes), length) ? length : 0;
        }

        static int Progress(void* userData, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
        {
            auto& state = *static_cast<State*>(userData);
            if (state.control.canceled && state.control.canceled()) state.stop = true;
            return state.stop.load() ? 1 : 0;
        }

        Status Fetch(std::uint64_t offset, std::uint64_t size, const Sink& target)
        {
            const bool reuse = this->request != nullptr;
            if (!reuse) {
                this->request = std::make_unique<Request>(this->profile, 0, this->stop);
                if (!this->request->SetTarget(this->path, false)) {
                    this->request.reset();
                    return Fail("Invalid server address, port or file path.");
                }
                this->request->Set(CURLOPT_WRITEFUNCTION, &State::Write);
                this->request->Set(CURLOPT_WRITEDATA, this);
                this->request->Set(CURLOPT_XFERINFOFUNCTION, &State::Progress);
                this->request->Set(CURLOPT_XFERINFODATA, this);
                if (this->connected) this->request->AllowSlowReplies();
            }
            const std::string range = std::to_string(offset) + "-" + std::to_string(offset + size - 1);
            this->request->Set(CURLOPT_RANGE, range.c_str());
            bool gotData = false;
            const Sink counting = [&](const std::uint8_t* data, std::size_t length) {
                gotData = true;
                return target(data, length);
            };
            this->sink = &counting;
            const CURLcode code = this->request->Perform();
            this->sink = nullptr;
            Status status = this->request->Result(code);
            if (gotData) this->connected = true;
            if (status.ok) return status;
            // Never continue on a connection in an unknown state.
            this->request.reset();
            if (code == CURLE_FTP_COULDNT_USE_REST || code == CURLE_BAD_DOWNLOAD_RESUME) {
                status.transient = false;
                status.error = code == CURLE_BAD_DOWNLOAD_RESUME
                    ? "The file on the server is smaller than expected. It may have changed."
                    : "The server cannot send a file from the middle, so it cannot be used for installing.";
            }
            // A wrong password stays wrong, but a busy server may refuse a later login.
            if (code == CURLE_LOGIN_DENIED && !this->connected) status.transient = false;
            return status;
        }
    };

    RangeReader::RangeReader(const Profile& profile, const std::string& path, const StreamControl& control)
        : state(new State{})
    {
        this->state->profile = profile;
        this->state->path = path;
        this->state->control = control;
    }
    RangeReader::~RangeReader() = default;

    void RangeReader::Open(const std::string& path)
    {
        this->state->path = path;
        // Otherwise the next request starts with a new connection.
        if (this->state->request && !this->state->request->SetTarget(path, false)) this->state->request.reset();
    }

    Status RangeReader::Stream(std::uint64_t offset, std::uint64_t size, const Sink& sink)
    {
        this->state->stop = false;
        return StreamResumable(offset, size, [this](std::uint64_t from, std::uint64_t count, const Sink& target) {
            return this->state->Fetch(from, count, target);
        }, sink, this->state->control);
    }

    Status RangeReader::Read(std::uint64_t offset, void* buffer, std::size_t size)
    {
        auto* output = static_cast<std::uint8_t*>(buffer);
        return this->Stream(offset, size, [&output](const std::uint8_t* data, std::size_t length) {
            std::memcpy(output, data, length);
            output += length;
            return true;
        });
    }

    Status TestRandomAccess(const Profile& profile, const std::string& path, std::uint64_t fileSize,
        RandomAccessReport& report, const std::atomic<bool>& cancel)
    {
        report = {};
        constexpr std::uint64_t kHeadSize = 1024U * 1024U;
        constexpr std::uint64_t kSampleSize = 64U * 1024U;
        if (fileSize < 2) return Fail("The file is too small to test.");

        const std::size_t headSize = static_cast<std::size_t>(std::min(fileSize, kHeadSize));
        std::vector<std::uint8_t> head;
        Status status = ReadRange(profile, path, 0, headSize, head, cancel);
        if (!status.ok) return status;
        report.containerRecognized = HasContainerMagic(BaseName(path), head);

        // The same bytes must come back when requested by offset. This catches
        // servers that ignore the restart position and send from the beginning.
        const std::size_t middle = headSize / 2;
        const std::size_t sampleSize = std::min<std::size_t>(headSize - middle, kSampleSize);
        std::vector<std::uint8_t> sample;
        status = ReadRange(profile, path, middle, sampleSize, sample, cancel);
        if (!status.ok) return status;
        if (!std::equal(sample.begin(), sample.end(), head.begin() + middle))
            return Fail("The server ignored the requested file position.");

        // The end of the file covers offsets beyond 4 GB on large files.
        const std::size_t tailSize = static_cast<std::size_t>(std::min(fileSize, kSampleSize));
        report.testedOffset = fileSize - tailSize;
        return ReadRange(profile, path, report.testedOffset, tailSize, sample, cancel);
    }

    Profile LoadProfile()
    {
        Profile profile;
        try {
            std::ifstream file(kProfilePath);
            if (!file) return profile;
            const nlohmann::json j = nlohmann::json::parse(file);
            profile.host = NormalizeHost(j.value("host", ""));
            profile.port = j.value("port", 21);
            if (profile.port < 1 || profile.port > 65535) profile.port = 21;
            profile.username = j.value("username", "");
            profile.password = j.value("password", "");
            profile.path = NormalizePath(j.value("path", "/"));
            profile.useTls = j.value("useTls", false);
        } catch (...) {
            return {};
        }
        return profile;
    }

    bool SaveProfile(const Profile& profile)
    {
        try {
            const nlohmann::json j = {
                {"host", profile.host},
                {"port", profile.port},
                {"username", profile.username},
                {"password", profile.password},
                {"path", profile.path},
                {"useTls", profile.useTls}
            };
            const std::string text = j.dump(4);
            std::ofstream file(kProfilePath, std::ios::out | std::ios::trunc);
            file << text << std::endl;
            return file.good();
        } catch (...) {
            return false;
        }
    }
}
