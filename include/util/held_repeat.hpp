#pragma once
#include <cstdint>

namespace inst::util {
    // Presses a held button again and again, for moving through long lists.
    class HeldRepeat {
    public:
        // Returns the buttons to treat as pressed once more, besides those in down.
        std::uint64_t Update(std::uint64_t down, std::uint64_t held, std::int64_t milliseconds) {
            if (down != 0) {
                button = down;
                next = milliseconds + 350;
                return 0;
            }
            if ((button & held) == 0) button = 0;
            if (button == 0 || milliseconds < next) return 0;
            next = milliseconds + 90;
            return button;
        }
    private:
        std::uint64_t button = 0;
        std::int64_t next = 0;
    };
}
