#include "util/dev_remote_server.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace inst::dev
{
    namespace {
        using Clock = std::chrono::steady_clock;
        constexpr auto kIdleTimeout = std::chrono::seconds(10);
        constexpr std::size_t kMaxLine = 1024;
        constexpr std::size_t kMaxFile = 256 * 1024 * 1024;

        // The Switch has only a few network sessions and a blocked call keeps one
        // busy, so every socket here is non-blocking.
        bool SetNonBlocking(int socket)
        {
            const int flags = fcntl(socket, F_GETFL, 0);
            return flags >= 0 && fcntl(socket, F_SETFL, flags | O_NONBLOCK) == 0;
        }

        bool WouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR; }
        void Pause(int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); }
    }

    // The network service also reports temporary problems while other parts of the
    // app keep it busy. Only a lost connection is final; the rest ends by timeout.
    bool Server::CanRetry()
    {
        const int error = errno;
        if (error == EAGAIN || error == EWOULDBLOCK || error == EINTR) return true;
        m_errors++;
        m_lastError = error;
        return error != ECONNRESET && error != ENOTCONN && error != EPIPE && error != EBADF;
    }

    bool Server::Start(std::uint16_t port, std::uint32_t peer, Command command, Load load)
    {
        if (m_listener >= 0 || peer == 0) return false;
        m_listener = socket(AF_INET, SOCK_STREAM, 0);
        if (m_listener < 0) return false;
        const int yes = 1;
        setsockopt(m_listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(port);
        address.sin_addr.s_addr = htonl(INADDR_ANY);
        if (!SetNonBlocking(m_listener) || bind(m_listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 ||
            listen(m_listener, 2) != 0) {
            close(m_listener);
            m_listener = -1;
            return false;
        }
        m_peer = peer;
        m_command = std::move(command);
        m_load = std::move(load);
        m_stop = false;
        m_thread = std::thread([this] { Run(); });
        return true;
    }

    void Server::Stop()
    {
        m_stop = true;
        if (m_thread.joinable()) m_thread.join();
        if (m_listener >= 0) close(m_listener);
        m_listener = -1;
    }

    void Server::Run()
    {
        while (!m_stop) {
            sockaddr_in from{};
            socklen_t length = sizeof(from);
            const int client = accept(m_listener, reinterpret_cast<sockaddr*>(&from), &length);
            if (client < 0) {
                Pause(30);
                continue;
            }
            if (from.sin_addr.s_addr == m_peer && SetNonBlocking(client)) {
                try { Serve(client); }
                catch (const std::exception&) {}
            }
            close(client);
        }
    }

    std::size_t Server::Receive(int client, void* data, std::size_t size)
    {
        std::size_t done = 0;
        auto last = Clock::now();
        while (done < size && !m_stop) {
            const auto count = recv(client, static_cast<char*>(data) + done, size - done, 0);
            if (count > 0) {
                done += static_cast<std::size_t>(count);
                last = Clock::now();
            } else if (count == 0 || !CanRetry() || Clock::now() - last > kIdleTimeout) break;
            else Pause(1);
        }
        return done;
    }

    bool Server::Send(int client, const void* data, std::size_t size)
    {
        std::size_t done = 0;
        auto last = Clock::now();
        while (done < size) {
            const auto count = send(client, static_cast<const char*>(data) + done, size - done, 0);
            if (count > 0) {
                done += static_cast<std::size_t>(count);
                last = Clock::now();
            } else if ((count < 0 && !CanRetry()) || Clock::now() - last > kIdleTimeout) return false;
            else Pause(1);
        }
        return true;
    }

    void Server::Serve(int client)
    {
        std::string line;
        char letter = 0;
        while (Receive(client, &letter, 1) == 1 && letter != '\n') {
            if (line.size() >= kMaxLine) return;
            if (letter != '\r') line += letter;
        }
        if (letter != '\n') return;
        std::string id;
        if (!line.empty() && line[0] == '#') {
            id = line.substr(0, line.find(' '));
            line.erase(0, id.size() + 1);
        }

        const auto space = line.find(' ');
        const std::string name = line.substr(0, space);
        const std::string arguments = space == std::string::npos ? "" : line.substr(space + 1);
        Reply reply;
        if (name == "LOAD" || name == "RECEIVE") {
            const std::size_t size = std::strtoull(arguments.c_str(), nullptr, 10);
            if (size == 0 || size > kMaxFile) reply = {false, "Bad file size", {}};
            else reply = m_load(name, size, [&](void* data, std::size_t length) { return Receive(client, data, length); });
        } else if (!id.empty() && id == m_lastId) {
            reply = m_lastReply;
        } else {
            reply = m_command(name, arguments);
            m_lastId = id;
            m_lastReply = reply;
        }
        const std::string header = std::string(reply.ok ? "OK " : "ERR ") + std::to_string(reply.data.size()) + " " + reply.text + "\n";
        if (Send(client, header.data(), header.size()) && !reply.data.empty()) Send(client, reply.data.data(), reply.data.size());
        // The side that closes first keeps the connection for a while longer. That has
        // to be the PC: the Switch runs out of them after some thirty commands.
        char rest[64];
        const auto until = Clock::now() + std::chrono::seconds(2);
        while (Clock::now() < until && !m_stop) {
            const auto count = recv(client, rest, sizeof(rest), 0);
            if (count == 0 || (count < 0 && !WouldBlock())) break;
            if (count < 0) Pause(2);
        }
    }
}
