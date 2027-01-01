#pragma once

#include <cstddef>
#include <vector>

// One file can hold a game together with its update and DLC.
// Free of libnx so that it can be tested on a host compiler.
namespace tin::install
{
    enum class ContentKind { Game, Update, Dlc, Other };

    struct ExtraChoice
    {
        bool update = true;
        bool dlc = true;
    };

    // Which titles of a file to install. Without a game the file was chosen for
    // what is in it, so nothing is left out.
    inline std::vector<bool> ChooseContents(const std::vector<ContentKind>& contents, const ExtraChoice& choice)
    {
        bool hasGame = false;
        for (const auto kind : contents) hasGame = hasGame || kind == ContentKind::Game;
        std::vector<bool> chosen;
        for (const auto kind : contents)
            chosen.push_back(!hasGame || (kind == ContentKind::Update ? choice.update : kind == ContentKind::Dlc ? choice.dlc : true));
        return chosen;
    }
}
