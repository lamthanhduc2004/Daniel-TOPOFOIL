#pragma once
#include <cmath>
#include <cstdlib>

namespace inst::util {
    // Turns a finger on the screen into scrolling that runs on after letting go.
    class DragScroll {
    public:
        static constexpr int kTapDistance = 20; // A finger that stays within this taps.
        // Call once per frame. Returns how far the content moves up, in pixels.
        double Update(bool touching, int y, bool inside) {
            if (!touching) {
                active = dragging = false;
                velocity *= 0.96;
                if (std::abs(velocity) < 1) velocity = 0;
                return velocity;
            }
            if (!active) {
                active = true;
                ignored = !inside;
                startY = y;
                velocity = 0;
                return 0;
            }
            if (ignored) return 0;
            if (!dragging) {
                if (std::abs(y - startY) <= kTapDistance) return 0;
                dragging = true;
                lastY = y;
                return 0;
            }
            const double distance = lastY - y;
            lastY = y;
            velocity = velocity * 0.6 + distance * 0.4;
            return distance;
        }
        bool Moving() const { return dragging || velocity != 0; }
        bool Dragging() const { return dragging; }
        // A touch now is meant to stop it, not to tap something.
        bool Fast() const { return std::abs(velocity) >= 6; }
        void Stop() {
            velocity = 0;
            dragging = false;
            ignored = true; // Until the next touch.
        }
    private:
        bool active = false;
        bool ignored = false;
        bool dragging = false;
        int startY = 0;
        int lastY = 0;
        double velocity = 0;
    };
}
