#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>
#include <pu/Plutonium>
#include "util/drag_scroll.hpp"
#include "util/grid_position.hpp"

namespace inst::ui {
    // Shows files as covers. Only visible covers are loaded, one per frame, and
    // the last few pages are kept. The page that owns it handles
    // the buttons and taps.
    class CoverGrid : public pu::ui::elm::Element {
    public:
        struct Tile {
            std::string key; // Identifies the picture.
            std::string label; // In the corner, for example "Update".
            bool marked = false;
        };
        struct Source {
            std::function<Tile(int)> tile;
            std::function<bool(int, std::vector<std::uint8_t>&)> cover;
            std::function<std::string(int)> name; // Shown when there is no cover.
        };
        static constexpr int kColumns = 6;
        static constexpr int kRows = 3;
        CoverGrid(s32 x, s32 y, Source source);
        PU_SMART_CTOR(CoverGrid)
        ~CoverGrid();
        inst::util::GridPosition position{kColumns, kRows};
        void SetActive(bool value) { active = value; } // Shows the focus frame.
        void Clear(); // Forgets all pictures.
        bool IsScrollingFast() const { return drag.Fast(); }
        void StopScroll() { drag.Stop(); offset = 0; }
        int TileAt(s32 touchX, s32 touchY) const; // -1 between tiles.

        s32 GetX() override { return x; }
        s32 GetY() override { return y; }
        s32 GetWidth() override { return kColumns * kPitchX; }
        s32 GetHeight() override { return kRows * kPitchY; }
        void OnRender(pu::ui::render::Renderer::Ref& drawer, s32 x, s32 y) override;
        void OnInput(u64 down, u64, u64, pu::ui::Touch pos) override; // Only dragging.
    private:
        static constexpr int kSize = 148;
        static constexpr int kPitchX = 164;
        static constexpr int kPitchY = 157;
        static constexpr std::size_t kMaxPictures = kColumns * kRows * 4;
        struct Picture {
            pu::ui::render::NativeTexture texture = nullptr;
            bool isCover = false;
            std::uint64_t usedAt = 0;
        };
        void scrollBy(double pixels);
        const Picture& load(int index, const std::string& key);
        void trim();
        pu::ui::render::NativeTexture text(const std::string& value);

        s32 x;
        s32 y;
        Source source;
        bool active = true;
        inst::util::DragScroll drag;
        double offset = 0; // Part of the first row that is above the grid, in pixels.
        std::uint64_t frame = 0;
        std::unordered_map<std::string, Picture> pictures;
        std::unordered_map<std::string, pu::ui::render::NativeTexture> labels;
        pu::ui::render::NativeFont font;
        pu::ui::render::NativeFont symbols;
    };
}
