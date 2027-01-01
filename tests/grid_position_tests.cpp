#include "util/grid_position.hpp"
#include "util/held_repeat.hpp"

#include <iostream>

namespace {
    int failures = 0;
    void Check(bool ok, const char* what)
    {
        if (ok) return;
        std::cerr << "FAILED: " << what << "\n";
        failures++;
    }
}

int main()
{
    inst::util::GridPosition grid(6, 3);
    grid.Reset(0);
    grid.MoveRow(1);
    grid.MovePage(1);
    Check(!grid.MoveColumn(1) && grid.Index() == 0 && grid.LastVisible() == 0, "an empty grid stays empty");

    grid.Reset(40); // Six full rows and four tiles.
    Check(!grid.MoveColumn(-1), "the first column has nothing on its left");
    for (int i = 0; i < 5; i++) Check(grid.MoveColumn(1), "moves within the row");
    Check(!grid.MoveColumn(1) && grid.Index() == 5, "stops at the last column");
    grid.MoveRow(1);
    grid.MoveRow(1);
    Check(grid.Index() == 17 && grid.TopRow() == 0, "the first three rows need no scrolling");
    grid.MoveRow(1);
    Check(grid.Index() == 23 && grid.FirstVisible() == 6 && grid.LastVisible() == 24, "scrolls by one row");
    grid.Select(35);
    grid.MoveRow(1);
    Check(grid.Index() == 39 && grid.FirstVisible() == 24 && grid.LastVisible() == 40, "goes to the last tile of a shorter row");
    Check(!grid.MoveColumn(1), "nothing after the last tile");
    grid.MoveRow(1);
    Check(grid.Index() == 3 && grid.TopRow() == 0, "continues at the top");
    grid.MoveRow(-1);
    Check(grid.Index() == 39 && grid.TopRow() == 4, "and at the bottom");

    grid.Reset(40, 8);
    grid.MovePage(1);
    Check(grid.Index() == 26 && grid.TopRow() == 3, "a page keeps the place on screen");
    grid.MovePage(1);
    Check(grid.Index() == 38 && grid.TopRow() == 4, "the last page");
    grid.MovePage(-1);
    grid.MovePage(-1);
    Check(grid.Index() == 2 && grid.TopRow() == 0, "the first page");
    grid.Reset(40, 99);
    Check(grid.Index() == 39 && grid.TopRow() == 4, "a position that no longer exists");
    grid.Reset(4);
    grid.MoveRow(1);
    Check(grid.Index() == 0 && grid.RowCount() == 1, "a single row");

    grid.Reset(40, 38);
    Check(!grid.MoveRow(1, false) && grid.Index() == 38, "a held button stops at the end");
    Check(grid.MoveRow(-1, false) && grid.Index() == 32, "and moves elsewhere");
    grid.Reset(40, 35);
    Check(grid.MoveRow(1, false) && grid.Index() == 39, "into the shorter last row");

    inst::util::HeldRepeat repeat;
    Check(repeat.Update(2, 2, 0) == 0 && repeat.Update(0, 2, 300) == 0, "a short press counts once");
    Check(repeat.Update(0, 2, 350) == 2 && repeat.Update(0, 2, 400) == 0 && repeat.Update(0, 2, 440) == 2, "repeats while held");
    Check(repeat.Update(0, 0, 600) == 0 && repeat.Update(0, 2, 700) == 0, "stops after letting go");
    if (!failures) std::cout << "grid position tests passed\n";
    return failures ? 1 : 0;
}
