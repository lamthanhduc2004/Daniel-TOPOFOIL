#pragma once

// Speed measurements for test builds, see dev_remote.hpp.
#ifdef DEV_REMOTE
#include <atomic>
#include <string>
#include <switch.h>
#include "util/dev_remote_server.hpp"

namespace inst::dev
{
    extern std::atomic<long> curlBufferSize; // 0 keeps the normal value.
    void ChangeNetworkConfig(SocketInitConfig& config);
    Reply SetNetwork(const std::string& arguments);
    Reply TestDownload(const std::string& arguments);
    Reply TestReceive(std::size_t size, const Server::Read& read);
    Reply TestParallel(const std::string& arguments);
    Reply TestUdp(const std::string& arguments);
    Reply TestWrite(const std::string& arguments);
    // Whether all content of an installed game is really there. Only reads.
    Reply CheckContent(const std::string& arguments);
}
#endif
