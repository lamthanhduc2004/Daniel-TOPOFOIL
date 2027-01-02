#include "ui/dialog.hpp"

#include <algorithm>
#include <sstream>
#include "ui/MainApplication.hpp"
#include "util/theme.hpp"

namespace inst::ui {
    using namespace pu::ui::render;

    namespace {
        constexpr int kScreenWidth = 1280;
        constexpr int kScreenHeight = 720;
        constexpr int kMargin = 40;
        constexpr int kGap = 16;
        constexpr int kLineHeight = 30;
        constexpr int kOptionHeight = 56;
        constexpr int kMinWidth = 560;
        constexpr int kMaxWidth = 1180;
        constexpr int kFadeStep = 40;

        pu::ui::Color Faded(pu::ui::Color color, int alpha)
        {
            color.A = static_cast<u8>(static_cast<int>(color.A) * alpha / 255);
            return color;
        }

        struct Textures
        {
            std::vector<NativeTexture> list;
            ~Textures() { for (auto texture : list) DeleteTexture(texture); }

            NativeTexture text(const std::string& value, int size, pu::ui::Color color)
            {
                if (value.empty()) return nullptr;
                list.push_back(RenderText(LoadDefaultFont(size), LoadSharedFont(SharedFont::NintendoExtended, size), value, color));
                return list.back();
            }
        };

        int Width(NativeTexture texture) { return texture ? GetTextureWidth(texture) : 0; }
        int Height(NativeTexture texture) { return texture ? GetTextureHeight(texture) : 0; }
    }

    int AskDialog(MainApplication& app, const std::string& title, const std::string& content,
        const std::vector<std::string>& options, bool lastOptionCancels, const std::string& icon,
        const std::function<bool()>& expired)
    {
        const int count = static_cast<int>(options.size());
        if (count == 0) return 0;
        const auto panel = inst::theme::Palette("#17171CFF");
        const auto button = inst::theme::Palette("#222228FF");
        const auto focus = inst::theme::Focus();
        const auto textColor = inst::theme::Palette("#FFFFFFFF");
        const bool lightFocus = focus.R * 3 + focus.G * 6 + focus.B > 1300;

        Textures textures;
        const auto heading = textures.text(title, 28, textColor);
        // One texture per line: the line spacing of the font is too tight.
        std::vector<NativeTexture> body;
        int bodyWidth = 0;
        std::string shown = content;
        while (!shown.empty() && shown.back() == '\n') shown.pop_back();
        std::stringstream lines(shown);
        for (std::string line; std::getline(lines, line);) {
            body.push_back(textures.text(line, 21, textColor));
            bodyWidth = std::max(bodyWidth, Width(body.back()));
        }
        int bodyHeight = 0;
        for (const auto line : body) bodyHeight += line ? std::max(kLineHeight, Height(line) + 4) : kLineHeight / 2;
        std::vector<NativeTexture> plain, chosen;
        int widest = 0;
        for (const auto& option : options) {
            plain.push_back(textures.text(option, 21, textColor));
            chosen.push_back(textures.text(option, 21, lightFocus ? pu::ui::Color(20, 23, 48, 255) : pu::ui::Color(255, 255, 255, 255)));
            widest = std::max(widest, Width(plain.back()));
        }
        NativeTexture picture = nullptr;
        if (!icon.empty()) {
            picture = LoadImage(icon);
            textures.list.push_back(picture);
        }

        const int pictureSpace = picture ? Width(picture) + 30 : 0;
        const int optionWidth = widest + 48;
        const int rowWidth = count * optionWidth + (count - 1) * kGap;
        const bool stacked = rowWidth > kMaxWidth - 2 * kMargin;
        const int width = std::clamp(std::max({kMinWidth, Width(heading) + pictureSpace + 2 * kMargin, bodyWidth + pictureSpace + 2 * kMargin,
            (stacked ? optionWidth : rowWidth) + 2 * kMargin}), kMinWidth, kMaxWidth);
        const int optionsHeight = stacked ? count * kOptionHeight + (count - 1) * kGap : kOptionHeight;
        const int textHeight = std::max(Height(heading) + (body.empty() ? 0 : 20 + bodyHeight), picture ? Height(picture) : 0);
        const int height = std::min(kScreenHeight - 20, 34 + textHeight + 34 + optionsHeight + 30);
        const int left = (kScreenWidth - width) / 2;
        const int top = (kScreenHeight - height) / 2;
        const int each = stacked ? width - 2 * kMargin : (width - 2 * kMargin - (count - 1) * kGap) / count;
        const auto optionX = [&](int index) { return left + kMargin + (stacked ? 0 : index * (each + kGap)); };
        const auto optionY = [&](int index) { return top + height - 30 - optionsHeight + (stacked ? index * (kOptionHeight + kGap) : 0); };
        const auto optionAt = [&](int x, int y) {
            for (int i = 0; i < count; i++)
                if (x >= optionX(i) && x < optionX(i) + each && y >= optionY(i) && y < optionY(i) + kOptionHeight) return i;
            return -1;
        };

        int selected = 0, answer = 0, alpha = 0;
        int touched = -1;
        bool closing = false;
        bool touching = true; // A finger that is already down did not press anything here.
        const auto close = [&](int value) { answer = value; closing = true; };
        while (app.CallForRenderWithRenderOver([&](Renderer::Ref& drawer) -> bool {
            if (!closing) {
                const auto down = app.GetButtonsDown();
                const auto touch = app.GetTouchState();
                if (down & (stacked ? HidNpadButton_AnyUp : HidNpadButton_AnyLeft)) selected = std::max(0, selected - 1);
                else if (down & (stacked ? HidNpadButton_AnyDown : HidNpadButton_AnyRight)) selected = std::min(count - 1, selected + 1);
                if (touch.count > 0) {
                    const int over = optionAt(static_cast<int>(touch.touches[0].x), static_cast<int>(touch.touches[0].y));
                    if (!touching) touched = over;
                    else if (over != touched) touched = -1;
                    if (touched >= 0) selected = touched;
                    touching = true;
                } else {
                    if (touching && touched >= 0) close(touched);
                    touching = false;
                    touched = -1;
                }
                if (down & HidNpadButton_A) close(selected);
                else if (down & HidNpadButton_B) close(-1);
                else if (!closing && expired && expired()) close(-1);
            }
            alpha = std::clamp(alpha + (closing ? -kFadeStep : kFadeStep), 0, 255);
            if (closing && alpha == 0) return false;

            drawer->RenderRectangleFill(pu::ui::Color(8, 9, 24, static_cast<u8>(alpha * 170 / 255)), 0, 0, kScreenWidth, kScreenHeight);
            drawer->RenderRoundedRectangleFill(Faded(focus, alpha), left - 2, top - 2, width + 4, height + 4, 22);
            drawer->RenderRoundedRectangleFill(Faded(panel, alpha), left, top, width, height, 20);
            const auto draw = [&](NativeTexture texture, int x, int y) {
                if (!texture) return;
                SetAlphaValue(texture, static_cast<u8>(alpha));
                drawer->RenderTexture(texture, x, y);
            };
            draw(heading, left + kMargin, top + 34);
            int lineY = top + 34 + Height(heading) + 20;
            for (const auto line : body) {
                draw(line, left + kMargin, lineY);
                lineY += line ? std::max(kLineHeight, Height(line) + 4) : kLineHeight / 2;
            }
            if (picture) draw(picture, left + width - kMargin - Width(picture), top + 34);
            for (int i = 0; i < count; i++) {
                const bool on = i == selected;
                drawer->RenderRoundedRectangleFill(Faded(on ? focus : button, alpha), optionX(i), optionY(i), each, kOptionHeight, 14);
                const auto label = on ? chosen[i] : plain[i];
                draw(label, optionX(i) + (each - Width(label)) / 2, optionY(i) + (kOptionHeight - Height(label)) / 2);
            }
            return true;
        })) {}
        return answer >= 0 && lastOptionCancels && answer == count - 1 ? -2 : answer;
    }
}
