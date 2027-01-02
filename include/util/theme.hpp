#pragma once

#include <string>
#include <functional>
#include <vector>
#include <pu/ui/ui_Layout.hpp>
#include <pu/ui/elm/elm_Menu.hpp>
#include "util/drag_scroll.hpp"
#include "util/held_repeat.hpp"

namespace inst::theme {
    // Load on the UI thread before creating or recreating themed layouts.
    struct Choice {
        std::string file; // Relative to appDir/theme; empty selects the built-in appearance.
        std::string name;
    };
    std::vector<Choice> Discover(const std::string& appDir);
    void Load(const std::string& appDir, const std::string& selectedFile = "theme.json");
    std::string Name();
    bool HasColor(const std::string& role);
    pu::ui::Color Color(const std::string& role, pu::ui::Color fallback);
    pu::ui::Color Palette(const std::string& fallbackHex);
    pu::ui::Color Focus(); // What the buttons act on.
    std::string Asset(const std::string& defaultPath);
    // True when the theme replaces or hides this romfs image.
    bool HasImage(const std::string& defaultPath);
    void ApplyBackground(pu::ui::Layout& layout, bool oledMode, const std::string& appDir);

    // Apply focus text colors without modifying the bundled Plutonium library.
    class Menu : public pu::ui::elm::Menu {
    public:
        Menu(s32 x, s32 y, s32 width, pu::ui::Color optionColor, s32 itemSize, s32 itemsToShow, s32 fontSize = 25);
        PU_SMART_CTOR(Menu)
        void SetSelectedIndex(s32 index);
        s32 GetVisibleTopIndex();
        void SetOnRowsRendered(std::function<void()> callback);
        // Fills the checkbox of the rows for which this returns true. Unlike another
        // icon, this needs no reload and leaves the list where it is.
        void SetMarked(std::function<bool(s32)> callback) { marked = std::move(callback); }
        void MovePage(s32 direction);
        // Only one list on a page has the focus. The others show no frame and
        // ignore buttons, but can still be touched.
        void SetActive(bool value) { active = value; }
        // For long lists: holding up or down keeps moving, as far as the end, and
        // the list follows a finger.
        void SetScrolling(bool value) { scrolls = value; }
        bool IsScrollingFast() const { return drag.Fast(); }
        void OnRender(pu::ui::render::Renderer::Ref& drawer, s32 x, s32 y) override;
        void OnInput(u64 down, u64 up, u64 held, pu::ui::Touch pos) override;
    private:
        std::weak_ptr<pu::ui::elm::MenuItem> focusedItem;
        pu::ui::Color originalColor;
        pu::ui::Color focusFill{0, 0, 0, 0};
        pu::ui::Color barFill{0, 0, 0, 0};
        s32 visibleTopIndex = 0;
        std::function<void()> onRowsRendered;
        std::function<bool(s32)> marked;
        s32 rowHeight;
        bool active = true;
        bool scrollRow(s32 direction);
        bool scrolls = false;
        inst::util::DragScroll drag;
        double dragPending = 0; // Pixels that do not make a row yet.
        inst::util::HeldRepeat heldRepeat;
    };
}
