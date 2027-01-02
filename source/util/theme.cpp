#include "util/theme.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#include <SDL2/SDL_image.h>
#include "util/error.hpp"
#include "util/json.hpp"

namespace inst::theme {
    namespace {
        constexpr const char* kImagePrefix = "romfs:/images/";
        constexpr const char* kBlankImage = "romfs:/images/blank.png";
        constexpr int kScreenWidth = 1280;
        constexpr int kScreenHeight = 720;
        std::unordered_map<std::string, pu::ui::Color> g_colors;
        std::unordered_map<std::string, std::string> g_images;
        std::unordered_set<std::string> g_hiddenImages;
        std::vector<u8> g_backgroundPixels; // RGBA, kScreenWidth x kScreenHeight; empty when the file is used as-is
        float g_backgroundDim = 0.0f;
        std::string g_name = "Default";
        bool g_noBackgroundImage = false;

        bool ValidManifestPath(const std::string& file) {
            if (file.empty() || file.find(':') != std::string::npos || file.find('\\') != std::string::npos) return false;
            const std::filesystem::path path(file);
            if (path.is_absolute() || path.extension() != ".json") return false;
            for (const auto& part : path) if (part == "..") return false;
            return true;
        }

        bool ReadManifest(const std::filesystem::path& manifest, nlohmann::json& root) {
            std::error_code error;
            const auto size = std::filesystem::file_size(manifest, error);
            if (error || size == 0 || size > 256 * 1024) return false;
            try {
                std::ifstream input(manifest);
                root = nlohmann::json::parse(input);
                return root.is_object() && (!root.contains("version") || root["version"] == 1) &&
                    (!root.contains("enabled") || (root["enabled"].is_boolean() && root["enabled"].get<bool>()));
            } catch (...) { return false; }
        }

        std::string ManifestName(const nlohmann::json& root, const std::string& fallback) {
            if (root.contains("name") && root["name"].is_string()) {
                const auto name = root["name"].get<std::string>();
                if (!name.empty() && name.size() <= 80) return name;
            }
            return fallback;
        }

        bool SameColor(pu::ui::Color left, pu::ui::Color right) {
            return left.R == right.R && left.G == right.G && left.B == right.B && left.A == right.A;
        }

        // Accepts #RGB, #RGBA, #RRGGBB and #RRGGBBAA, with or without the '#',
        // so colours copied from CSS or from a Tinfoil theme (bare RRGGBBAA) work.
        bool ParseColor(const nlohmann::json& value, pu::ui::Color& result) {
            if (!value.is_string()) return false;
            auto text = value.get<std::string>();
            if (!text.empty() && text.front() == '#') text.erase(0, 1);
            if (text.size() != 3 && text.size() != 4 && text.size() != 6 && text.size() != 8) return false;
            if (!std::all_of(text.begin(), text.end(), [](unsigned char ch) { return std::isxdigit(ch); })) return false;
            if (text.size() <= 4) {
                std::string expanded;
                for (const char ch : text) expanded += std::string(2, ch);
                text = expanded;
            }
            if (text.size() == 6) text += "FF";
            result = pu::ui::Color::FromHex("#" + text);
            return true;
        }

        std::string ValidImage(const std::filesystem::path& directory, const std::string& relative) {
            const std::filesystem::path path(relative);
            if (relative.empty() || relative.find(':') != std::string::npos || relative.find('\\') != std::string::npos || path.is_absolute()) return {};
            for (const auto& part : path) if (part == "..") return {};
            const auto full = directory / path;
            std::error_code error;
            const auto size = std::filesystem::file_size(full, error);
            if (error || size == 0 || size > 16ULL * 1024 * 1024) return {};
            // Decode before accepting the override so corrupt assets fall back safely.
            SDL_Surface* image = IMG_Load(full.string().c_str());
            if (!image) return {};
            const bool valid = image->w > 0 && image->h > 0 && image->w <= 4096 && image->h <= 4096;
            SDL_FreeSurface(image);
            return valid ? full.string() : std::string();
        }

        // Plutonium draws a layout's background texture at its own size from the
        // top-left, so a 1920x1080 wallpaper shows only its top-left corner. Scale
        // to cover the screen (centred, aspect kept) and apply backgroundDim in
        // the same pass; a 1280x720 image with no dim is left to Plutonium as-is.
        bool PrepareBackground(const std::string& path, float dim) {
            g_backgroundPixels.clear();
            SDL_Surface* loaded = IMG_Load(path.c_str());
            if (!loaded) return false;
            const bool exact = loaded->w == kScreenWidth && loaded->h == kScreenHeight;
            if (exact && dim <= 0.0f) {
                SDL_FreeSurface(loaded);
                return true;
            }
            SDL_Surface* source = SDL_ConvertSurfaceFormat(loaded, SDL_PIXELFORMAT_RGBA32, 0);
            SDL_FreeSurface(loaded);
            if (!source) return false;
            SDL_Surface* screen = SDL_CreateRGBSurfaceWithFormat(0, kScreenWidth, kScreenHeight, 32, SDL_PIXELFORMAT_RGBA32);
            if (!screen) {
                SDL_FreeSurface(source);
                return false;
            }
            const double scale = std::max(static_cast<double>(kScreenWidth) / source->w, static_cast<double>(kScreenHeight) / source->h);
            SDL_Rect crop;
            crop.w = std::min(source->w, static_cast<int>(kScreenWidth / scale + 0.5));
            crop.h = std::min(source->h, static_cast<int>(kScreenHeight / scale + 0.5));
            crop.x = (source->w - crop.w) / 2;
            crop.y = (source->h - crop.h) / 2;
            SDL_SetSurfaceBlendMode(source, SDL_BLENDMODE_NONE);
            const bool ok = SDL_BlitScaled(source, &crop, screen, nullptr) == 0;
            SDL_FreeSurface(source);
            if (ok) {
                g_backgroundPixels.resize(static_cast<size_t>(kScreenWidth) * kScreenHeight * 4);
                const float keep = 1.0f - std::clamp(dim, 0.0f, 1.0f);
                for (int y = 0; y < kScreenHeight; y++) {
                    const u8* row = static_cast<const u8*>(screen->pixels) + static_cast<size_t>(y) * screen->pitch;
                    u8* out = g_backgroundPixels.data() + static_cast<size_t>(y) * kScreenWidth * 4;
                    for (int x = 0; x < kScreenWidth * 4; x += 4) {
                        out[x] = static_cast<u8>(row[x] * keep + 0.5f);
                        out[x + 1] = static_cast<u8>(row[x + 1] * keep + 0.5f);
                        out[x + 2] = static_cast<u8>(row[x + 2] * keep + 0.5f);
                        out[x + 3] = row[x + 3];
                    }
                }
            }
            SDL_FreeSurface(screen);
            return ok;
        }

        // The built-in look. The pages still name the colors of the original red one,
        // which the README documents as roles for themes.
        const std::unordered_map<std::string, std::string> kBuiltIn = {
            {"#170909", "#2F3670"}, {"#17171C", "#2E356E"}, {"#222228", "#3E478C"}, {"#1A1A1A", "#2A2F60"},
            {"#222222", "#1A1E42"}, {"#A8A8B8", "#B4BAE4"}, {"#FF4D4D", "#45DEC4"}, {"#FF7777", "#FFC95C"},
            {"#FF9999", "#FFA3BE"}, {"#8FB0FF", "#7CEBD6"},
        };
        constexpr const char* kHighlight = "#7A68F099";
        constexpr const char* kScrollbar = "#9AA2E8CC";
        constexpr const char* kFocus = "#4BE8CEFF";
        constexpr const char* kBar = "#191D40";

        // What a translucent color looks like on a panel.
        pu::ui::Color Solid(pu::ui::Color color) {
            const auto under = pu::ui::Color::FromHex("#2E356EFF");
            const auto mix = [&](int top, int below) { return static_cast<u8>((top * color.A + below * (255 - color.A)) / 255); };
            return pu::ui::Color(mix(color.R, under.R), mix(color.G, under.G), mix(color.B, under.B), 255);
        }

        pu::ui::Color Tint(const std::string& role, pu::ui::Color fallback) {
            const auto found = g_colors.find(role);
            if (found == g_colors.end()) return fallback;
            auto result = found->second;
            result.A = static_cast<u8>(static_cast<unsigned>(result.A) * fallback.A / 255);
            return result;
        }
    }

    std::vector<Choice> Discover(const std::string& appDir) {
        std::vector<Choice> choices;
        const auto directory = std::filesystem::path(appDir) / "theme";
        const auto add = [&](const std::filesystem::path& manifest, const std::string& file) {
            nlohmann::json root;
            if (ValidManifestPath(file) && ReadManifest(manifest, root)) {
                choices.push_back({file, ManifestName(root, std::filesystem::path(file).stem().string())});
            }
        };
        std::error_code error;
        std::filesystem::directory_iterator it(directory, error), end;
        while (!error && it != end) {
            const auto entry = *it;
            const auto filename = entry.path().filename().string();
            std::error_code typeError;
            if (entry.is_regular_file(typeError) && entry.path().extension() == ".json") {
                add(entry.path(), filename);
            } else if (!typeError && entry.is_directory(typeError)) {
                add(entry.path() / "theme.json", filename + "/theme.json");
            }
            it.increment(error);
        }
        std::sort(choices.begin(), choices.end(), [](const Choice& left, const Choice& right) {
            return left.name == right.name ? left.file < right.file : left.name < right.name;
        });
        return choices;
    }

    void Load(const std::string& appDir, const std::string& selectedFile) {
        g_colors.clear();
        g_images.clear();
        g_hiddenImages.clear();
        g_backgroundPixels.clear();
        g_backgroundDim = 0.0f;
        g_name = "Default";
        g_noBackgroundImage = false;
        if (!ValidManifestPath(selectedFile)) return;
        const auto manifest = std::filesystem::path(appDir) / "theme" / selectedFile;
        const auto directory = manifest.parent_path();
        try {
            nlohmann::json root;
            if (!ReadManifest(manifest, root)) return;
            if (root.contains("colors") && root["colors"].is_object()) {
                for (const auto& entry : root["colors"].items()) {
                    pu::ui::Color color;
                    if (ParseColor(entry.value(), color)) g_colors[entry.key()] = color;
                    else LOG_DEBUG("Theme: ignored invalid color %s\n", entry.key().c_str());
                }
            }
            if (root.contains("images") && root["images"].is_object()) {
                for (const auto& entry : root["images"].items()) {
                    if (!entry.value().is_string()) continue;
                    const auto relative = entry.value().get<std::string>();
                    auto key = entry.key();
                    if (key == "background") key = "background.jpg";
                    if (key == "logo") key = "logo.png";
                    if (key == "background.jpg" && relative.empty()) {
                        g_noBackgroundImage = true;
                        continue;
                    }
                    // An empty path hides any other built-in image, as it already
                    // does for the background - a theme cannot otherwise remove one.
                    if (relative.empty()) {
                        g_hiddenImages.insert(key);
                        continue;
                    }
                    const auto image = ValidImage(directory, relative);
                    if (!image.empty()) g_images[key] = image;
                    else LOG_DEBUG("Theme: ignored invalid image %s\n", relative.c_str());
                }
            }
            if (root.contains("backgroundDim") && root["backgroundDim"].is_number()) {
                g_backgroundDim = std::clamp(root["backgroundDim"].get<float>(), 0.0f, 1.0f);
            }
            const auto background = g_images.find("background.jpg");
            if (background != g_images.end() && !g_noBackgroundImage && !PrepareBackground(background->second, g_backgroundDim)) {
                LOG_DEBUG("Theme: could not prepare background, using it unscaled\n");
            }
            g_name = ManifestName(root, manifest.stem().string());
        } catch (...) {
            g_colors.clear();
            g_images.clear();
            g_hiddenImages.clear();
            g_backgroundPixels.clear();
            g_backgroundDim = 0.0f;
            g_noBackgroundImage = false;
            g_name = "Default";
            LOG_DEBUG("Theme: could not load theme.json, using defaults\n");
        }
    }

    std::string Name() { return g_name; }
    bool HasColor(const std::string& role) { return g_colors.find(role) != g_colors.end(); }

    pu::ui::Color Color(const std::string& role, pu::ui::Color fallback) {
        const auto found = g_colors.find(role);
        if (found != g_colors.end()) return found->second;
        if (role == "highlight" || role == "scrollbar")
            return HasColor("accent") ? Tint("accent", fallback) : pu::ui::Color::FromHex(role == "highlight" ? kHighlight : kScrollbar);
        // Black stays black: that is OLED mode.
        if ((role == "header" || role == "footer") && (fallback.R | fallback.G | fallback.B) != 0) return pu::ui::Color::FromHex(std::string(kBar) + "F0");
        return fallback;
    }

    pu::ui::Color Focus() {
        return Color("focus", HasColor("accent") ? Color("accent", {}) : pu::ui::Color::FromHex(kFocus));
    }

    pu::ui::Color Palette(const std::string& fallbackHex) {
        const auto rgb = fallbackHex.substr(0, 7);
        const auto builtIn = kBuiltIn.find(rgb);
        const auto fallback = pu::ui::Color::FromHex(builtIn == kBuiltIn.end() ? fallbackHex : builtIn->second + fallbackHex.substr(7));
        if (rgb == "#FFFFFF" && fallback.A == 255) return Color("text", fallback);
        if (rgb == "#A8A8B8") return Tint("muted_text", fallback);
        if (rgb == "#FF4D4D" || rgb == "#FF7777" || rgb == "#FF9999") return Tint("accent", fallback);
        if (rgb == "#170909" || rgb == "#17171C" || rgb == "#222228" || rgb == "#1A1A1A" ||
            (rgb == "#000000" && (fallback.A == 204 || fallback.A == 238))) return Tint("panel", fallback);
        if (rgb == "#222222") return Color("progress_track", fallback);
        return fallback;
    }

    std::string Asset(const std::string& defaultPath) {
        if (defaultPath.rfind(kImagePrefix, 0) != 0) return defaultPath;
        const auto key = defaultPath.substr(std::char_traits<char>::length(kImagePrefix));
        if (g_hiddenImages.count(key)) return kBlankImage;
        const auto found = g_images.find(key);
        return found == g_images.end() ? defaultPath : found->second;
    }

    bool HasImage(const std::string& defaultPath) {
        if (defaultPath.rfind(kImagePrefix, 0) != 0) return false;
        const auto key = defaultPath.substr(std::char_traits<char>::length(kImagePrefix));
        return g_hiddenImages.count(key) || g_images.count(key);
    }

    void ApplyBackground(pu::ui::Layout& layout, bool oledMode, const std::string& appDir) {
        layout.SetBackgroundColor(Color("background", pu::ui::Color::FromHex(oledMode ? "#000000FF" : "#1E2248FF")));
        const auto background = g_images.find("background.jpg");
        if (background != g_images.end() && !g_noBackgroundImage) {
            if (!g_backgroundPixels.empty()) layout.SetBackgroundRgbImage(g_backgroundPixels.data(), kScreenWidth, kScreenHeight, 4);
            else layout.SetBackgroundImage(background->second);
        } else if (!HasColor("background") && !g_noBackgroundImage && !oledMode) {
            std::error_code error;
            const auto legacy = appDir + "/background.png";
            layout.SetBackgroundImage(std::filesystem::is_regular_file(legacy, error) ? legacy : "romfs:/images/background.jpg");
        }
    }

    Menu::Menu(s32 x, s32 y, s32 width, pu::ui::Color optionColor, s32 itemSize, s32 itemsToShow, s32 fontSize)
        : pu::ui::elm::Menu(x, y, width, optionColor, itemSize, itemsToShow, fontSize), rowHeight(itemSize) {
        SetOnFocusColor(inst::theme::Color("highlight", GetOnFocusColor()));
        SetScrollbarColor(inst::theme::Color("scrollbar", GetScrollbarColor()));
    }

    void Menu::SetSelectedIndex(s32 index) {
        const auto count = static_cast<s32>(GetItems().size());
        if (index < 0 || index >= count) return;
        pu::ui::elm::Menu::SetSelectedIndex(index);
        const auto rows = GetNumberOfItemsToShow();
        // Match Plutonium's explicit-selection viewport, including short lists.
        visibleTopIndex = index >= count - rows ? std::max<s32>(0, count - rows)
            : (index < rows ? 0 : index);
    }

    s32 Menu::GetVisibleTopIndex() {
        return std::clamp<s32>(visibleTopIndex, 0, std::max<s32>(0, static_cast<s32>(GetItems().size()) - 1));
    }

    void Menu::MovePage(s32 direction) {
        const auto count = static_cast<s32>(GetItems().size());
        if (count == 0) return;
        SetSelectedIndex(std::clamp<s32>(GetSelectedIndex() + direction * GetNumberOfItemsToShow(), 0, count - 1));
    }

    void Menu::SetOnRowsRendered(std::function<void()> callback) {
        onRowsRendered = std::move(callback);
    }

    void Menu::OnInput(u64 down, u64 up, u64 held, pu::ui::Touch pos) {
        // Plutonium delays right-stick movement even on its first press.
        // Route directions through the left-stick path for identical behavior.
        const auto normalizeStick = [](u64 buttons) {
            if (buttons & HidNpadButton_StickRUp) buttons |= HidNpadButton_StickLUp;
            if (buttons & HidNpadButton_StickRDown) buttons |= HidNpadButton_StickLDown;
            if (buttons & HidNpadButton_StickRLeft) buttons |= HidNpadButton_StickLLeft;
            if (buttons & HidNpadButton_StickRRight) buttons |= HidNpadButton_StickLRight;
            return buttons & ~(HidNpadButton_StickRUp | HidNpadButton_StickRDown |
                HidNpadButton_StickRLeft | HidNpadButton_StickRRight);
        };
        if (!active) down = up = held = 0;
        if (scrolls) {
            const auto again = heldRepeat.Update(down, held, std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count());
            if ((again & HidNpadButton_AnyUp) && GetSelectedIndex() > 0) down |= HidNpadButton_Up;
            else if ((again & HidNpadButton_AnyDown) && GetSelectedIndex() + 1 < static_cast<s32>(GetItems().size())) down |= HidNpadButton_Down;
        }
        if (scrolls) {
            const bool inside = pos.X > GetProcessedX() && pos.X < GetProcessedX() + GetWidth() &&
                pos.Y > GetProcessedY() && pos.Y < GetProcessedY() + GetNumberOfItemsToShow() * rowHeight;
            dragPending += drag.Update(!pos.IsEmpty(), pos.Y, inside);
            if (down != 0) drag.Stop();
            if (drag.Moving()) {
                const s32 direction = dragPending > 0 ? 1 : -1;
                for (int i = 0; i < 3 && std::abs(dragPending) >= rowHeight; i++) {
                    const auto last = std::max<s32>(0, static_cast<s32>(GetItems().size()) - GetNumberOfItemsToShow());
                    if (direction > 0 ? GetVisibleTopIndex() >= last : GetVisibleTopIndex() == 0) {
                        dragPending = 0;
                        if (!drag.Dragging()) drag.Stop();
                    } else if (scrollRow(direction)) {
                        dragPending -= direction * rowHeight;
                    } else {
                        break;
                    }
                }
                return;
            }
            dragPending = 0;
        }
        pu::ui::elm::Menu::OnInput(normalizeStick(down), normalizeStick(up), normalizeStick(held), pos);
        if (!GetItems().empty()) {
            // Ordinary movement/touch preserves the viewport unless selection
            // crosses an edge. Wrapping naturally moves it to the first/last page.
            const auto index = GetSelectedIndex();
            const auto rows = GetNumberOfItemsToShow();
            if (index < visibleTopIndex) visibleTopIndex = index;
            else if (index >= visibleTopIndex + rows) visibleTopIndex = index - rows + 1;
        }
    }

    // Plutonium keeps the first visible row to itself, but moves it when the button
    // is pressed on the first or last row. So focus that row, as a touch does.
    bool Menu::scrollRow(s32 direction) {
        const s32 row = direction > 0 ? GetNumberOfItemsToShow() - 1 : 0;
        pu::ui::Touch edge = {GetProcessedX() + 5, GetProcessedY() + row * rowHeight + rowHeight / 2};
        if (GetSelectedIndex() != GetVisibleTopIndex() + row) pu::ui::elm::Menu::OnInput(0, 0, 0, edge);
        pu::ui::elm::Menu::OnInput(0, 0, 0, pu::ui::Touch::Empty);
        const auto before = GetSelectedIndex();
        pu::ui::elm::Menu::OnInput(direction > 0 ? HidNpadButton_Down : HidNpadButton_Up, 0, 0, pu::ui::Touch::Empty);
        // It may still be fading the previous focus; then the next frame tries again.
        if (GetSelectedIndex() == before) return false;
        visibleTopIndex += direction;
        return true;
    }

    void Menu::OnRender(pu::ui::render::Renderer::Ref& drawer, s32 x, s32 y) {
        if (HasColor("selected_text")) {
            const auto index = GetSelectedIndex();
            if (index >= 0 && index < static_cast<s32>(GetItems().size())) {
                const auto item = GetItems()[index];
                const auto previous = focusedItem.lock();
                const auto selectedColor = Color("selected_text", item->GetColor());
                if (previous != item || !SameColor(item->GetColor(), selectedColor)) {
                    if (previous && previous != item) previous->SetColor(originalColor);
                    originalColor = item->GetColor();
                    focusedItem = item;
                    item->SetColor(selectedColor);
                    // Rebuild text textures once per focus change, not on every frame.
                    this->SetSelectedIndex(index);
                }
            }
        }
        // Plutonium draws square blocks. Keep its colors, but draw them here.
        const auto takeColor = [](pu::ui::Color current, pu::ui::Color& kept) {
            if (current.A != 0) kept = current;
            return pu::ui::Color(0, 0, 0, 0);
        };
        SetOnFocusColor(takeColor(GetOnFocusColor(), focusFill));
        SetScrollbarColor(takeColor(GetScrollbarColor(), barFill));
        const auto count = static_cast<s32>(GetItems().size());
        const auto top = GetVisibleTopIndex();
        const auto index = GetSelectedIndex();
        const auto focus = Focus();
        const bool scrollable = count > GetNumberOfItemsToShow();
        const auto width = GetWidth() - (scrollable ? 22 : 0);
        if (index >= top && index < count && index < top + GetNumberOfItemsToShow()) {
            constexpr s32 line = 3, radius = 12;
            const auto rowY = y + (index - top) * rowHeight;
            if (active) {
                drawer->RenderRoundedRectangleFill(focus, x + 2, rowY + 1, width - 4, rowHeight - 2, radius);
                // Opaque, or the frame would shine through.
                drawer->RenderRoundedRectangleFill(Solid(focusFill), x + 2 + line, rowY + 1 + line, width - 4 - 2 * line, rowHeight - 2 - 2 * line, radius - line);
            } else {
                drawer->RenderRoundedRectangleFill(focusFill, x + 6, rowY + 3, width - 12, rowHeight - 6, radius);
                drawer->RenderRoundedRectangleFill(focus, x + 6, rowY + rowHeight / 4, 5, rowHeight / 2, 2);
            }
        }
        pu::ui::elm::Menu::OnRender(drawer, x, y);
        if (scrollable) {
            const s32 height = GetNumberOfItemsToShow() * rowHeight - 12;
            const s32 bar = std::max<s32>(28, height * GetNumberOfItemsToShow() / count);
            auto track = barFill;
            track.A /= 5;
            drawer->RenderRoundedRectangleFill(track, x + GetWidth() - 14, y + 6, 8, height, 3);
            drawer->RenderRoundedRectangleFill(barFill, x + GetWidth() - 14, y + 6 + static_cast<s32>(static_cast<s64>(height - bar) * top / (count - GetNumberOfItemsToShow())), 8, bar, 3);
        }
        for (s32 i = top; marked && i < std::min(count, top + GetNumberOfItemsToShow()); i++) {
            // Exactly over the box of the icon, whose center is half a row from x + 25.
            const auto size = rowHeight * 22 / 50;
            if (marked(i)) drawer->RenderRectangleFill(focus, x + 25 + (rowHeight - size) / 2, y + (i - top) * rowHeight + (rowHeight - size) / 2, size, size);
        }
        // Row overlays follow the viewport used for this frame, before the
        // layout forwards this frame's input to the menu.
        if (onRowsRendered) onRowsRendered();
    }
}
