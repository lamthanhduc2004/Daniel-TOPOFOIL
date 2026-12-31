#include "util/ftp_transfer.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace inst::ftp;

namespace {
    int failures = 0;
    void Check(bool condition, int line)
    {
        if (condition) return;
        std::cerr << "line " << line << ": check failed\n";
        failures++;
    }

    const std::string kFile = "0123456789abcdefghijklmnopqrstuvwxyz";

    Status Dropped()
    {
        Status status{false, false, "Dropped."};
        status.transient = true;
        return status;
    }

    // Sends at most limit bytes per request, in chunks of three.
    RangeFetcher Server(std::uint64_t limit, int& requests, Status ending)
    {
        return [=, &requests](std::uint64_t offset, std::uint64_t size, const Sink& sink) -> Status {
            requests++;
            const std::string part = kFile.substr(offset, std::min(size, limit));
            for (std::size_t i = 0; i < part.size(); i += 3) {
                const std::string chunk = part.substr(i, 3);
                if (!sink(reinterpret_cast<const std::uint8_t*>(chunk.data()), chunk.size())) return {false, false, "Write error."};
            }
            return part.size() == size ? Status{true, false, ""} : ending;
        };
    }

    Sink Append(std::string& output)
    {
        return [&output](const std::uint8_t* data, std::size_t size) {
            output.append(reinterpret_cast<const char*>(data), size);
            return true;
        };
    }
}
#define CHECK(condition) Check((condition), __LINE__)

int main()
{
    StreamControl control;
    control.waitsMs = {1, 1};
    {   // One request is enough.
        int requests = 0;
        std::string output;
        CHECK(StreamResumable(10, 20, Server(100, requests, Dropped()), Append(output), control).ok);
        CHECK(output == kFile.substr(10, 20) && requests == 1);
    }
    {   // More drops than waits: progress starts the count again.
        int requests = 0;
        std::string output;
        CHECK(StreamResumable(1, 35, Server(4, requests, Dropped()), Append(output), control).ok);
        CHECK(output == kFile.substr(1) && requests == 9);
    }
    {   // A server that closes early without an error is resumed as well.
        int requests = 0;
        std::string output;
        CHECK(StreamResumable(0, 36, Server(20, requests, {true, false, ""}), Append(output), control).ok);
        CHECK(output == kFile && requests == 2);
    }
    {   // No data at all: two retries, then the user is asked once.
        int requests = 0, retries = 0, questions = 0;
        std::string output;
        StreamControl asking = control;
        asking.onRetry = [&](int) { retries++; };
        asking.confirmRetry = [&](const Status&) { return questions++ == 0; };
        const Status status = StreamResumable(0, 5, Server(0, requests, Dropped()), Append(output), asking);
        CHECK(!status.ok && !status.canceled && status.error == "Dropped.");
        CHECK(requests == 6 && retries == 4 && questions == 2 && output.empty());
    }
    {   // Permanent errors are not retried.
        int requests = 0;
        std::string output;
        CHECK(StreamResumable(0, 5, Server(0, requests, {false, false, "Missing."}), Append(output), control).error == "Missing.");
        CHECK(requests == 1);
    }
    {   // Cancel during the wait.
        int requests = 0;
        bool stop = false;
        std::string output;
        StreamControl canceling;
        canceling.waitsMs = {60000};
        canceling.onRetry = [&](int) { stop = true; };
        canceling.canceled = [&] { return stop; };
        CHECK(StreamResumable(0, 36, Server(3, requests, Dropped()), Append(output), canceling).canceled);
        CHECK(requests == 1);
    }
    {   // A sink that refuses or throws ends the transfer.
        int requests = 0;
        CHECK(!StreamResumable(0, 36, Server(100, requests, Dropped()), [](const std::uint8_t*, std::size_t) { return false; }, control).ok);
        CHECK(!StreamResumable(0, 36, Server(100, requests, Dropped()), [](const std::uint8_t*, std::size_t) -> bool { throw std::runtime_error("full"); }, control).ok);
        CHECK(requests == 2);
    }
    {   // Excess data is never passed on.
        std::string output;
        const Status status = StreamResumable(0, 4, [](std::uint64_t, std::uint64_t, const Sink& sink) -> Status {
            const std::uint8_t data[6] = {};
            sink(data, 4);
            sink(data, 2);
            return {false, false, "Write error."};
        }, Append(output), control);
        CHECK(!status.ok && output.size() == 4);
    }
    if (failures == 0) std::cout << "ftp transfer tests passed\n";
    return failures == 0 ? 0 : 1;
}
