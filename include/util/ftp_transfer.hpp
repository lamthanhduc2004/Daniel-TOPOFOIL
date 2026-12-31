#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>
#include "util/ftp_client.hpp"

// Resume logic for long downloads. Free of curl and libnx so that it can be
// tested on a host compiler (tests/ftp_transfer_tests.cpp).
namespace inst::ftp {
    // Requests size bytes from offset once and passes them to the sink in order.
    using RangeFetcher = std::function<Status(std::uint64_t offset, std::uint64_t size, const Sink& sink)>;

    // Fetches until the sink has accepted exactly size bytes. A dropped
    // connection continues after the last accepted byte, so no byte is passed
    // twice. The waits are used up only by attempts that bring no new data.
    Status StreamResumable(std::uint64_t offset, std::uint64_t size, const RangeFetcher& fetch,
        const Sink& sink, const StreamControl& control);
}
