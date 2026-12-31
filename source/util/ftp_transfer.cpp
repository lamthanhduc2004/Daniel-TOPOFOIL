#include "util/ftp_transfer.hpp"

#include <algorithm>
#include <chrono>
#include <thread>

namespace inst::ftp {
    Status StreamResumable(std::uint64_t offset, std::uint64_t size, const RangeFetcher& fetch,
        const Sink& sink, const StreamControl& control)
    {
        const Status canceled{false, true, "Canceled."};
        const auto isCanceled = [&] { return control.canceled && control.canceled(); };
        std::uint64_t received = 0;
        std::size_t failures = 0;
        while (received < size) {
            if (isCanceled()) return canceled;
            const std::uint64_t before = received;
            bool refused = false;
            bool excess = false;
            Status status = fetch(offset + received, size - received, [&](const std::uint8_t* data, std::size_t length) {
                if (length > size - received) {
                    excess = true;
                    return false;
                }
                try {
                    refused = !sink(data, length);
                } catch (...) {
                    refused = true;
                }
                if (refused) return false;
                received += length;
                return true;
            });
            // Every byte arrived; how the server closed the transfer is irrelevant.
            if (received == size && !excess) break;
            if (isCanceled() || status.canceled) return canceled;
            if (refused) return {false, false, "The received data could not be stored."};
            if (excess) return {false, false, "The server sent more data than requested."};
            if (status.ok) {
                status = {false, false, "The server ended the transfer early."};
                status.transient = true;
            }
            if (!status.transient) return status;

            if (received > before) failures = 0;
            if (failures >= control.waitsMs.size()) {
                if (!control.confirmRetry || !control.confirmRetry(status)) return isCanceled() ? canceled : status;
                failures = 0;
                continue;
            }
            const int wait = control.waitsMs[failures++];
            if (control.onRetry) control.onRetry(static_cast<int>(failures));
            for (int waited = 0; waited < wait; waited += 100) {
                if (isCanceled()) return canceled;
                std::this_thread::sleep_for(std::chrono::milliseconds(std::min(100, wait - waited)));
            }
        }
        return {true, false, ""};
    }
}
