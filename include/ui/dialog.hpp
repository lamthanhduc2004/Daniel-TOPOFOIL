#pragma once

#include <functional>
#include <string>
#include <vector>

namespace inst::ui {
    class MainApplication;

    // Asks in the colors of the theme. Plutonium's own dialog is always white and
    // also takes the touch that opened it for an answer.
    // Returns the chosen option, -1 for B, or -2 for the last option if it cancels.
    // Once expired() is true, the question no longer matters: it closes with -1.
    int AskDialog(MainApplication& app, const std::string& title, const std::string& content,
        const std::vector<std::string>& options, bool lastOptionCancels, const std::string& icon,
        const std::function<bool()>& expired);
}
