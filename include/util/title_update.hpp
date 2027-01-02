#pragma once

#include <cstdint>

namespace inst::title {
    // Removes the updates of a game that are newer than this one, which has to be
    // installed. The game and its saves stay. Needs initInstallServices; throws
    // std::runtime_error.
    void RemoveNewerUpdates(std::uint64_t game, std::uint32_t version);
    // Another program is open in the background and may be using its files.
    bool IsGameRunning();
}
