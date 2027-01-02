#include "ui/localizationPage.hpp"

#include <algorithm>
#include <sstream>
#include "localizationInstall.hpp"
#include "ui/MainApplication.hpp"
#include "util/config.hpp"
#include "util/error.hpp"
#include "util/ftp_titles.hpp"
#include "util/lang.hpp"
#include "util/offline_title_db.hpp"
#include "util/title_update.hpp"
#include "util/util.hpp"

#define COLOR(hex) inst::theme::Palette(hex)

namespace inst::ui {
    extern MainApplication *mainApp;

    namespace {
        enum MenuRow { RowTexts, RowNsp, RowExisting, RowRemove, RowInstall };
        constexpr int kMenuX = 780;
        constexpr int kMenuY = 96;
        constexpr int kMenuRowHeight = 72;
        constexpr std::size_t kNoteLines = 11;

        std::int64_t FreeSpace()
        {
            std::int64_t space = -1;
            if (R_FAILED(ncmInitialize())) return space;
            NcmContentStorage storage{};
            s64 found = 0;
            if (R_SUCCEEDED(ncmOpenContentStorage(&storage, NcmStorageId_SdCard))) {
                if (R_SUCCEEDED(ncmContentStorageGetFreeSpaceSize(&storage, &found))) space = found;
                ncmContentStorageClose(&storage);
            }
            ncmExit();
            return space;
        }

        std::string Files(std::size_t count) { return count == 1 ? Tr("1 file") : Tr("{0} files", {std::to_string(count)}); }
    }

    localizationPage::localizationPage(const inst::ftp::LocalizationPackage& chosen, const inst::ftp::LocalizationPlan& contents, const inst::ftp::InstalledVersions& installed, const std::vector<std::string>& instructionTexts)
        : Layout::Layout(), package(chosen), plan(contents), texts(instructionTexts)
    {
        inst::theme::ApplyBackground(*this, inst::config::oledMode, inst::config::appDir);
        const auto topColor = inst::theme::Color("header", inst::config::oledMode ? COLOR("#000000FF") : COLOR("#170909FF"));
        const auto botColor = inst::theme::Color("footer", inst::config::oledMode ? COLOR("#000000FF") : COLOR("#17090980"));
        const auto text = [this](int x, int y, int size) {
            auto block = pu::ui::elm::TextBlock::New(x, y, "", size);
            block->SetColor(COLOR("#FFFFFFFF"));
            this->Add(block);
            return block;
        };
        this->Add(pu::ui::elm::Rectangle::New(0, 0, 1280, 72, topColor));
        this->Add(pu::ui::elm::Rectangle::New(0, 660, 1280, 60, botColor));
        this->Add(pu::ui::elm::Rectangle::New(8, 84, kMenuX - 24, 208, COLOR("#17171CD0"), 16));
        this->Add(pu::ui::elm::Rectangle::New(8, 302, kMenuX - 24, 350, COLOR("#17171CD0"), 16));
        this->Add(pu::ui::elm::Rectangle::New(kMenuX - 8, 84, 1280 - kMenuX, 568, COLOR("#17171CD0"), 16));
        this->heading = text(20, 20, 30);
        this->heading->SetText(Tr("Translation from FTP"));
        this->title = text(200, 100, 28);
        this->title->SetText(inst::ftp::WrapColumns(inst::ftp::Displayable(this->package.name), 36, 2));
        this->summary = text(200, 180, 20);
        this->language = text(28, 318, 22);
        this->language->SetColor(COLOR("#FFD166FF"));
        this->warning = text(28, 318, 20);
        this->warning->SetColor(COLOR("#FF8A9AFF"));
        this->notes = text(28, 318, 20);
        this->hints = text(10, 678, 20);
        this->hints->SetText(Tr("\uE0E0 Select    \uE0E1 Back"));
        this->cover = pu::ui::elm::Image::New(24, 108, inst::theme::Asset("romfs:/images/icons/title-placeholder.png"));
        this->Add(this->cover);
        this->installButton = pu::ui::elm::Rectangle::New(kMenuX + 2, kMenuY, 1280 - kMenuX - 20, kMenuRowHeight, inst::theme::Color("highlight", COLOR("#2FD0BD33")), 12);
        this->Add(this->installButton);
        this->menu = inst::theme::Menu::New(kMenuX, kMenuY, 1280 - kMenuX - 16, COLOR("#FFFFFF00"), kMenuRowHeight, RowInstall + 1, 24);
        this->menu->SetOnFocusColor(inst::theme::Color("highlight", inst::config::oledMode ? COLOR("#FFFFFF33") : COLOR("#00000033")));
        this->Add(this->menu);
        for (int i = 0; i <= RowInstall; i++) this->values.push_back(text(0, kMenuY + i * kMenuRowHeight + 23, 24));

        this->freeSpace = FreeSpace();
        auto& store = localInst::Store();
        this->earlier = store.Find(this->package.path);
        std::vector<inst::mods::File> files;
        for (const auto& file : this->plan.files) files.push_back({file.target, file.size});
        try {
            this->existing = store.ExistingFiles(files).size();
            // Its own files are replaced in any case.
            if (this->earlier != nullptr) this->existing -= std::min(this->existing, this->earlier->files.size());
        } catch (const std::exception& e) { LOG_DEBUG("Could not look for other mods: %s\n", e.what()); }
        for (const auto& file : this->plan.packages) {
            const auto check = inst::ftp::CheckPackage(file, this->plan, installed);
            if (check.need != inst::ftp::PackageNeed::Installed) this->needed.push_back({file, check});
        }
        this->gameInstalled = std::any_of(this->plan.games.begin(), this->plan.games.end(), [&](std::uint64_t game) { return installed.count(game) != 0; });
        std::vector<std::uint8_t> data;
        for (const auto game : this->plan.games) {
            if (!inst::offline::TryGetIconData(game, data) || data.empty()) continue;
            this->cover->SetJpegImage(data.data(), static_cast<s32>(data.size()));
            if (!this->cover->IsImageValid()) this->cover->SetImage(inst::theme::Asset("romfs:/images/icons/title-placeholder.png"));
            break;
        }
        this->cover->SetWidth(160);
        this->cover->SetHeight(160);

        std::vector<std::string> problems;
        const bool bringsGame = std::any_of(this->needed.begin(), this->needed.end(), [](const Nsp& nsp) { return !nsp.check.update; });
        if (!this->gameInstalled && !this->plan.games.empty() && !bringsGame) problems.push_back(Tr("The game is not installed."));
        if (this->plan.files.empty() && this->needed.empty())
            problems.push_back(this->plan.packages.empty() ? Tr("There is nothing to install in this folder.") :
                Tr("This package is the whole game, which is already installed. To use it, delete the game first."));
        for (const auto& nsp : this->needed)
            if (nsp.check.need == inst::ftp::PackageNeed::Downgrade)
                problems.push_back(Tr("It needs update v{0}, but the newer v{1} is installed.", {std::to_string(nsp.check.version), std::to_string(nsp.check.installed)}));
        // The same when the update itself is not in the package.
        if (this->plan.packages.empty() && !this->plan.version.empty() && this->plan.games.size() == 1 && this->gameInstalled) {
            const auto update = installed.find(this->plan.games[0] | 0x800);
            const std::string version = update == installed.end() ? "" : std::to_string(update->second);
            if (version != this->plan.version) problems.push_back(version.empty() ? Tr("It is made for update v{0}, but no update is installed.", {this->plan.version}) :
                Tr("It is made for update v{0}, but v{1} is installed.", {this->plan.version, version}));
        }
        if (!this->plan.system.empty()) problems.push_back(Tr("It also changes the font of the whole console."));
        if (!this->plan.unknown.empty()) problems.push_back(Tr("{0} will be left out, because it is unknown where they belong: {1}", {Files(this->plan.unknown.size()), this->plan.unknown.front()}));
        std::string warnings;
        for (const auto& problem : problems) warnings += (warnings.empty() ? "" : "\n") + inst::ftp::WrapColumns(inst::ftp::Displayable(problem), 70, 2);
        this->warning->SetText(warnings);
        const auto lines = static_cast<std::size_t>(std::count(warnings.begin(), warnings.end(), '\n')) + (warnings.empty() ? 0 : 1);
        std::string instructions;
        this->language->SetText(localInst::LanguageHint(this->plan.notes));
        const bool hasLanguage = !this->language->GetText().empty();
        int y = 318 + (hasLanguage ? 42 : 0);
        this->warning->SetY(y);
        if (lines != 0) y += this->warning->GetTextHeight() + 16;
        std::size_t used = lines + 1 + (hasLanguage ? 2 : 0);
        for (const auto& note : this->plan.notes) {
            const std::string wrapped = inst::ftp::WrapColumns("- " + inst::ftp::Displayable(note), 70, 3);
            used += static_cast<std::size_t>(std::count(wrapped.begin(), wrapped.end(), '\n')) + 1;
            if (used > kNoteLines) break;
            instructions += "\n" + wrapped;
        }
        this->notes->SetY(y);
        this->notes->SetText(instructions.empty() ? Tr("No instructions in the package.") : Tr("Instructions in the package:") + instructions);

        this->SetOnInput([this](u64 down, u64, u64, pu::ui::Touch) { this->onInput(down); });
        this->draw(RowInstall);
    }

    bool localizationPage::canInstall() const { return !this->plan.files.empty() || (this->installNsp && !this->needed.empty()); }

    std::uint64_t localizationPage::spaceNeeded() const
    {
        std::uint64_t size = this->plan.bytes;
        if (this->installNsp && !inst::config::ftpInstallToNand) for (const auto& nsp : this->needed) size += nsp.file.size;
        return size;
    }

    void localizationPage::draw(int selectedRow)
    {
        struct Line { int row; std::string name, value; bool on; };
        std::vector<Line> lines;
        if (!this->texts.empty()) lines.push_back({RowTexts, Tr("Read the instructions"), "", true});
        if (!this->needed.empty()) {
            const auto& first = this->needed.front().check;
            lines.push_back({RowNsp, this->needed.size() > 1 ? Tr("Install {0} NSP files", {std::to_string(this->needed.size())}) : first.update ? Tr("Install the update") : Tr("Install the NSP"),
                this->installNsp ? "common.yes"_lang : "common.no"_lang, this->installNsp});
        }
        if (this->existing > 0) lines.push_back({RowExisting, Tr("Earlier mod"), this->answer.replace ? Tr("Put aside") : Tr("Mix with it"), this->answer.replace});
        if (this->earlier != nullptr) lines.push_back({RowRemove, Tr("Remove"), "", true});
        lines.push_back({RowInstall, !this->canInstall() ? Tr("Nothing to install") : this->earlier != nullptr ? Tr("Install again") : Tr("Install"), "", true});
        this->menu->ClearItems();
        this->shown.clear();
        int selected = static_cast<int>(lines.size()) - 1;
        for (auto& value : this->values) value->SetVisible(false);
        for (std::size_t i = 0; i < lines.size(); i++) {
            const int id = lines[i].row;
            if (id == selectedRow) selected = static_cast<int>(i);
            this->shown.push_back(id);
            auto row = pu::ui::elm::MenuItem::New(lines[i].name);
            row->SetColor(COLOR("#FFFFFFFF"));
            row->AddOnClick([this, id] { this->pressed = id; });
            this->menu->AddItem(row);
            auto& value = this->values[i];
            value->SetColor(lines[i].on ? COLOR("#8FB0FFFF") : COLOR("#A8A8B8FF"));
            value->SetText(lines[i].value);
            value->SetX(1280 - 40 - value->GetTextWidth());
            value->SetVisible(!lines[i].value.empty());
        }
        this->installButton->SetY(kMenuY + (static_cast<int>(lines.size()) - 1) * kMenuRowHeight);
        this->menu->SetSelectedIndex(selected);
        const auto size = this->spaceNeeded();
        this->summary->SetText((this->earlier != nullptr ? Tr("Installed") + ". " : "") + Tr("To download: {0}", {inst::ftp::FormatSize(size)}) + ", " + Files(this->plan.files.size()) +
            "\n" + Tr("Free space: {0}", {this->freeSpace < 0 ? Tr("unknown") : inst::ftp::FormatSize(static_cast<std::uint64_t>(this->freeSpace))}) +
            (this->existing > 0 ? "\n" + Tr("The game already has another mod: {0}", {Files(this->existing)}) : ""));
    }

    // Questions that should not be missed.
    bool localizationPage::confirm()
    {
        const auto size = this->spaceNeeded();
        if (this->freeSpace >= 0 && size > static_cast<std::uint64_t>(this->freeSpace)) {
            mainApp->CreateShowDialog(Tr("Not enough free space"), Tr("The files need {0},\nbut only {1} is free.", {inst::ftp::FormatSize(size),
                inst::ftp::FormatSize(static_cast<std::uint64_t>(this->freeSpace))}), {"common.ok"_lang}, true);
            return false;
        }
        if (!this->plan.system.empty() && mainApp->CreateShowDialog(Tr("Font of the console"), Tr("This package also changes the font of the whole console,\nnot only of this game. The console has to be restarted\nafterwards. Removing the package undoes it."),
            {"common.cancel"_lang, Tr("Install")}, false) != 1) return false;
        if (!this->installNsp) return true;
        for (const auto& nsp : this->needed) {
            if (nsp.check.need != inst::ftp::PackageNeed::Downgrade) continue;
            const int chosen = mainApp->CreateShowDialog(Tr("Go back to an older update?"), Tr("Installed: v{0}\nNeeded by the translation: v{1}\n\nThe newer update is removed and the older one installed.\nThe game and its saves stay, but a save from the newer\nversion may not open in the older one.",
                {std::to_string(nsp.check.installed), std::to_string(nsp.check.version)}),
                {"common.cancel"_lang, Tr("Go back to v{0}", {std::to_string(nsp.check.version)}), Tr("Keep the newer update")}, false);
            if (chosen == 1) {
                this->answer.downgradeGame = nsp.check.game;
                this->answer.downgradeVersion = nsp.check.version;
                this->answer.packages.push_back(nsp.file);
            } else if (chosen != 2) {
                this->answer.packages.clear();
                this->answer.downgradeGame = 0;
                return false;
            }
        }
        for (const auto& nsp : this->needed) if (nsp.check.need == inst::ftp::PackageNeed::Install) this->answer.packages.push_back(nsp.file);
        return true;
    }

    void localizationPage::showTexts()
    {
        constexpr std::size_t kPageLines = 13;
        std::vector<std::string> pages;
        for (const auto& text : this->texts) {
            std::size_t used = kPageLines;
            std::istringstream lines(inst::ftp::Displayable(text));
            for (std::string line; std::getline(lines, line);) {
                std::istringstream wrapped(line.empty() ? " " : inst::ftp::WrapColumns(line, 84, 40));
                for (std::string part; std::getline(wrapped, part); used++) {
                    if (used == kPageLines) {
                        pages.emplace_back();
                        used = 0;
                    }
                    pages.back() += (used == 0 ? "" : "\n") + part;
                }
            }
        }
        for (std::size_t i = 0; i < pages.size(); i++) {
            const bool last = i + 1 == pages.size();
            const std::string title = Tr("Instructions") + (pages.size() == 1 ? "" : " (" + Tr("{0} of {1}", {std::to_string(i + 1), std::to_string(pages.size())}) + ")");
            const int chosen = mainApp->CreateShowDialog(title, pages[i], last ? std::vector<std::string>{"common.ok"_lang} : std::vector<std::string>{Tr("Next page"), "common.close"_lang}, false);
            if (chosen != 0) return;
        }
    }

    void localizationPage::activate(int index)
    {
        if (index == RowTexts) {
            this->showTexts();
            return;
        }
        if (index == RowNsp) this->installNsp = !this->installNsp;
        else if (index == RowExisting) this->answer.replace = !this->answer.replace;
        else {
            if (index == RowInstall && !this->canInstall()) return;
            if (inst::title::IsGameRunning()) {
                mainApp->CreateShowDialog(Tr("A game is open"), Tr("Close the game in the home menu first. Its files cannot\nbe changed while it is running."), {"common.ok"_lang}, true);
                return;
            }
            if (index == RowRemove) {
                if (mainApp->CreateShowDialog(Tr("Remove the translation?"), (this->earlier->saved.empty() ? Tr("Its {0} will be deleted.", {Files(this->earlier->files.size())}) :
                    Tr("Its {0} will be deleted\nand the files that were there before put back.", {Files(this->earlier->files.size())})) + "\n" + Tr("The game and its update stay."), {"common.cancel"_lang, Tr("Remove")}, false) == 1)
                    this->answer.action = Answer::Action::Remove;
            } else if (this->confirm()) this->answer.action = Answer::Action::Install;
            return;
        }
        this->draw(index);
    }

    void localizationPage::onInput(u64 Down)
    {
        inst::util::playNavigationClickIfNeeded(Down);
        if (Down & HidNpadButton_B) this->canceled = true;
        else if (Down & (HidNpadButton_Left | HidNpadButton_Right)) {
            const int row = this->shown[this->menu->GetSelectedIndex()];
            if (row == RowNsp || row == RowExisting) this->pressed = row;
        }
    }

    void localizationPage::loop()
    {
        while (!this->canceled && this->answer.action == Answer::Action::None && mainApp->IsShown()) {
            mainApp->CallForRender();
            if (this->pressed < 0 || this->canceled) continue;
            const int index = this->pressed;
            this->pressed = -1;
            this->activate(index);
        }
    }

    localizationPage::Answer localizationPage::Ask(const inst::ftp::LocalizationPackage& package, const inst::ftp::LocalizationPlan& plan, const inst::ftp::InstalledVersions& installed, const std::vector<std::string>& texts)
    {
        const auto before = mainApp->GetCurrentLayout();
        const auto page = localizationPage::New(package, plan, installed, texts);
        mainApp->LoadLayout(page);
        page->loop();
        mainApp->LoadLayout(before);
        mainApp->RestartFrame();
        return page->answer;
    }
}
