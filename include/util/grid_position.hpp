#pragma once
#include <algorithm>

// The focused tile and the visible part of a grid. Free of libnx so that it can
// be tested on a host compiler (tests/grid_position_tests.cpp).
namespace inst::util {
    class GridPosition {
    public:
        GridPosition(int columns, int rows) : columns(columns), rows(rows) {}
        void Reset(int newCount, int newIndex = 0) {
            count = std::max(0, newCount);
            index = top = 0;
            Select(newIndex);
        }
        void Select(int value) {
            if (count == 0) return;
            index = std::clamp(value, 0, count - 1);
            show();
        }
        // False at the edge, where the caller may move on to what lies beside the grid.
        bool MoveColumn(int direction) {
            const int column = index % columns + direction;
            if (count == 0 || column < 0 || column >= columns || index + direction >= count) return false;
            Select(index + direction);
            return true;
        }
        // Continues at the other end, as lists do, unless told to stop there.
        bool MoveRow(int direction, bool wrap = true) {
            if (count == 0) return false;
            int row = index / columns + direction;
            if (!wrap && (row < 0 || row >= rowCount())) return false;
            row = (row + rowCount()) % rowCount();
            Select(row * columns + index % columns); // The last row may be shorter.
            return true;
        }
        void MovePage(int direction) {
            if (count == 0) return;
            const int row = std::clamp(index / columns + direction * rows, 0, rowCount() - 1);
            top = std::clamp(top + direction * rows, 0, std::max(0, rowCount() - rows));
            Select(row * columns + index % columns);
        }
        // Scrolls without moving the focus, as long as it stays on screen.
        void ScrollTo(int row) {
            if (count == 0) return;
            top = std::clamp(row, 0, MaxTopRow());
            index = std::min(std::clamp(index / columns, top, top + rows - 1) * columns + index % columns, count - 1);
        }
        int MaxTopRow() const { return std::max(0, rowCount() - rows); }
        int Count() const { return count; }
        int Index() const { return index; }
        int FirstVisible() const { return top * columns; }
        int LastVisible() const { return std::min(count, (top + rows) * columns); } // Exclusive.
        int TopRow() const { return top; }
        int RowCount() const { return rowCount(); }
    private:
        int rowCount() const { return (count + columns - 1) / columns; }
        void show() {
            const int row = index / columns;
            if (row < top) top = row;
            else if (row >= top + rows) top = row - rows + 1;
        }
        int columns;
        int rows;
        int count = 0;
        int index = 0;
        int top = 0;
    };
}
