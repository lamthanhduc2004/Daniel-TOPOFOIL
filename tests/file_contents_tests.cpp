#include "install/file_contents.hpp"

#include <iostream>

using namespace tin::install;

namespace {
    int failures = 0;
    void Check(const std::vector<ContentKind>& contents, const ExtraChoice& choice, const std::vector<bool>& expected, const char* what)
    {
        if (ChooseContents(contents, choice) == expected) return;
        std::cerr << "FAILED: " << what << "\n";
        failures++;
    }
}

int main()
{
    using Kind = ContentKind;
    const std::vector<Kind> all = {Kind::Update, Kind::Game, Kind::Dlc, Kind::Dlc, Kind::Other};
    Check(all, {true, true}, {true, true, true, true, true}, "everything");
    Check(all, {false, true}, {false, true, true, true, true}, "without update");
    Check(all, {true, false}, {true, true, false, false, true}, "without DLC");
    Check(all, {false, false}, {false, true, false, false, true}, "game only");
    Check({Kind::Update, Kind::Dlc}, {false, false}, {true, true}, "a file without a game is installed completely");
    Check({}, {false, false}, {}, "an empty file");
    if (!failures) std::cout << "File contents tests passed\n";
    return failures ? 1 : 0;
}
