#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <thread>
#include <vector>

// Small TCP server used only by test builds (make DEV_REMOTE=1). One command per
// connection: "NAME arguments\n", answered with "OK <bytes> <text>\n<data>" or
// "ERR 0 <text>\n". LOAD and RECEIVE are followed by that many bytes. A command may
// start with "#ID ": sent again with the same ID, it is answered but not repeated.
namespace inst::dev
{
    struct Reply
    {
        bool ok = true;
        std::string text;
        std::vector<std::uint8_t> data;
    };

    class Server
    {
        public:
            // Returns the number of bytes read; less than asked means the connection ended.
            using Read = std::function<std::size_t(void*, std::size_t)>;
            using Command = std::function<Reply(const std::string& name, const std::string& arguments)>;
            using Load = std::function<Reply(const std::string& name, std::size_t size, const Read& read)>;

            ~Server() { Stop(); }
            // peer: the only address allowed to send commands, in network byte order.
            bool Start(std::uint16_t port, std::uint32_t peer, Command command, Load load);
            void Stop();
            // Network calls that failed for another reason than having to wait.
            int Errors() const { return m_errors; }
            int LastError() const { return m_lastError; }

        private:
            bool CanRetry();
            void Run();
            void Serve(int client);
            std::size_t Receive(int client, void* data, std::size_t size);
            bool Send(int client, const void* data, std::size_t size);

            int m_listener = -1;
            std::uint32_t m_peer = 0;
            std::atomic<bool> m_stop{false};
            std::thread m_thread;
            Command m_command;
            Load m_load;
            std::string m_lastId;
            Reply m_lastReply;
            std::atomic<int> m_errors{0};
            std::atomic<int> m_lastError{0};
    };
}
