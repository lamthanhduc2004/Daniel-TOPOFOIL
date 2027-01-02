#include "ui/coverGrid.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include "util/theme.hpp"
#ifdef DEV_REMOTE
#include "util/dev_remote.hpp"
#endif

namespace inst::ui {
    using namespace pu::ui::render;

    CoverGrid::CoverGrid(s32 x, s32 y, Source source) : x(x), y(y), source(std::move(source)) {
        this->font = LoadDefaultFont(17);
        this->symbols = LoadSharedFont(SharedFont::NintendoExtended, 17);
    }

    CoverGrid::~CoverGrid() {
        this->Clear();
    }

    void CoverGrid::Clear() {
        for (auto& picture : this->pictures) if (picture.second.texture) DeleteTexture(picture.second.texture);
        for (auto& label : this->labels) if (label.second) DeleteTexture(label.second);
        this->pictures.clear();
        this->labels.clear();
    }

    int CoverGrid::TileAt(s32 touchX, s32 touchY) const {
        const s32 column = touchX - this->x, row = touchY - this->y;
        if (column < 0 || row < 0 || column >= kColumns * kPitchX || row >= kRows * kPitchY) return -1;
        // The gaps belong to the tile before them, so that no touch is lost.
        const int index = this->position.FirstVisible() + (row + static_cast<s32>(this->offset)) / kPitchY * kColumns + column / kPitchX;
        return index < this->position.Count() ? index : -1;
    }

    void CoverGrid::scrollBy(double pixels) {
        const double end = this->position.MaxTopRow() * kPitchY;
        const double wanted = this->position.TopRow() * kPitchY + this->offset + pixels;
        const double reached = std::clamp(wanted, 0.0, end);
        this->position.ScrollTo(static_cast<int>(reached / kPitchY));
        this->offset = reached - this->position.TopRow() * kPitchY;
        if (wanted != reached && !this->drag.Dragging()) this->drag.Stop();
    }

    void CoverGrid::OnInput(u64 down, u64, u64, pu::ui::Touch pos) {
        if (down != 0) {
            this->StopScroll();
            return;
        }
        const bool inside = pos.X >= this->x && pos.X < this->x + kColumns * kPitchX && pos.Y >= this->y && pos.Y < this->y + kRows * kPitchY;
        const double pixels = this->drag.Update(!pos.IsEmpty(), pos.Y, inside);
        if (pixels != 0) this->scrollBy(pixels);
        // Come to rest on whole rows.
        if (!pos.IsEmpty() || this->drag.Moving() || this->offset == 0) return;
        const double rest = this->offset * 2 < kPitchY ? -this->offset : kPitchY - this->offset;
        this->scrollBy(std::abs(rest) < 3 ? rest : rest * 0.25);
    }

    NativeTexture CoverGrid::text(const std::string& value) {
        return RenderText(this->font, this->symbols, value, inst::theme::Palette("#FFFFFFFF"));
    }

    const CoverGrid::Picture& CoverGrid::load(int index, const std::string& key) {
#ifdef DEV_REMOTE
        const auto started = std::chrono::steady_clock::now();
#endif
        Picture picture;
        std::vector<std::uint8_t> data;
        if (this->source.cover(index, data) && !data.empty()) picture.texture = LoadJpegImage(data.data(), static_cast<s32>(data.size()));
        picture.isCover = picture.texture != nullptr;
        // Covers are larger than the tiles.
        if (picture.isCover) SDL_SetTextureScaleMode(picture.texture, SDL_ScaleModeLinear);
        else picture.texture = this->text(this->source.name(index));
#ifdef DEV_REMOTE
        static int count = 0, total = 0, longest = 0;
        const int taken = static_cast<int>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
        total += taken;
        longest = std::max(longest, taken);
        if (++count % 50 == 0) {
            inst::dev::Log("50 covers took %d ms, the slowest %d ms", total / 1000, longest / 1000);
            total = longest = 0;
        }
#endif
        return this->pictures[key] = picture;
    }

    // Drops what has not been on screen for longest.
    void CoverGrid::trim() {
        while (this->pictures.size() > kMaxPictures) {
            const auto oldest = std::min_element(this->pictures.begin(), this->pictures.end(),
                [](const auto& a, const auto& b) { return a.second.usedAt < b.second.usedAt; });
            if (oldest->second.texture) DeleteTexture(oldest->second.texture);
            this->pictures.erase(oldest);
        }
    }

    void CoverGrid::OnRender(Renderer::Ref& drawer, s32 x, s32 y) {
        this->frame++;
        const auto focus = inst::theme::Color("focus", inst::theme::HasColor("accent") ? inst::theme::Color("accent", {}) : pu::ui::Color::FromHex("#2FD0BDFF"));
        const auto panel = inst::theme::Palette("#FFFFFF1A");
        const int first = this->position.FirstVisible();
        bool mayLoad = true;
        // Rows that are partly above or below must not cover the rest of the page.
        const SDL_Rect area = {x - 4, y - 4, kColumns * kPitchX, kRows * kPitchY - (kPitchY - kSize) + 8};
        SDL_RenderSetClipRect(GetMainRenderer(), &area);
        const s32 scrolled = static_cast<s32>(this->offset);
        const int last = std::min(this->position.Count(), this->position.LastVisible() + (scrolled > 0 ? kColumns : 0));
        for (int index = first; index < last; index++) {
            const Tile tile = this->source.tile(index);
            const s32 left = x + (index - first) % kColumns * kPitchX;
            const s32 above = y + (index - first) / kColumns * kPitchY - scrolled;
            auto found = this->pictures.find(tile.key);
            if (found == this->pictures.end() && mayLoad) {
                mayLoad = false;
                this->load(index, tile.key);
                found = this->pictures.find(tile.key);
            }
            if (found == this->pictures.end() || !found->second.isCover) drawer->RenderRectangleFill(panel, left, above, kSize, kSize);
            if (found != this->pictures.end() && found->second.texture) {
                found->second.usedAt = this->frame;
                const auto texture = found->second.texture;
                if (found->second.isCover) {
                    NativeTextureRenderOptions options = NativeTextureRenderOptions::Default;
                    options.Width = options.Height = kSize;
                    drawer->RenderTexture(texture, left, above, options);
                } else {
                    // The width of a letter varies, so a line may turn out too long.
                    NativeTextureRenderOptions options = NativeTextureRenderOptions::Default;
                    options.Width = std::min<s32>(GetTextureWidth(texture), kSize - 16);
                    options.Height = std::min<s32>(GetTextureHeight(texture), kSize - 16);
                    drawer->RenderTexture(texture, left + 8, above + (kSize - options.Height) / 2, options);
                }
            }
            if (!tile.label.empty()) {
                auto& label = this->labels[tile.label];
                if (!label) label = this->text(tile.label);
                const s32 height = GetTextureHeight(label) + 4;
                drawer->RenderRectangleFill(pu::ui::Color(0, 0, 0, 200), left, above + kSize - height, kSize, height);
                drawer->RenderTexture(label, left + 8, above + kSize - height + 2);
            }
            if (tile.marked) {
                drawer->RenderRectangleFill(pu::ui::Color(0, 0, 0, 110), left, above, kSize, kSize);
                drawer->RenderRectangleFill(pu::ui::Color(0, 0, 0, 255), left + kSize - 38, above + 8, 30, 30);
                drawer->RenderRectangleFill(focus, left + kSize - 35, above + 11, 24, 24);
            }
            if (this->active && index == this->position.Index()) {
                constexpr s32 line = 4;
                drawer->RenderRectangleFill(focus, left - line, above - line, kSize + 2 * line, line);
                drawer->RenderRectangleFill(focus, left - line, above + kSize, kSize + 2 * line, line);
                drawer->RenderRectangleFill(focus, left - line, above, line, kSize);
                drawer->RenderRectangleFill(focus, left + kSize, above, line, kSize);
            }
        }
        SDL_RenderSetClipRect(GetMainRenderer(), nullptr);
        this->trim();
        if (this->position.RowCount() > kRows) {
            const s32 height = kRows * kPitchY - (kPitchY - kSize);
            const s32 bar = std::max<s32>(24, height * kRows / this->position.RowCount());
            const s32 offset = (height - bar) * this->position.TopRow() / (this->position.RowCount() - kRows);
            drawer->RenderRectangleFill(panel, 1266, y, 8, height);
            drawer->RenderRectangleFill(inst::theme::Color("scrollbar", inst::theme::Palette("#FFFFFFAA")), 1266, y + offset, 8, bar);
        }
    }
}
