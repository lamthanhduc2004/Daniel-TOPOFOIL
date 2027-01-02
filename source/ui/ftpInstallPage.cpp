#include "ui/ftpInstallPage.hpp"

#include <algorithm>
#include <set>
#include "ftpInstall.hpp"
#include "ui/MainApplication.hpp"
#include "util/config.hpp"
#include "util/lang.hpp"
#include "util/offline_title_db.hpp"
#include "util/theme.hpp"
#include "util/util.hpp"

#define COLOR(hex) inst::theme::Palette(hex)

namespace inst::ui {
    extern MainApplication *mainApp;

    namespace {
        enum MenuRow { RowLocation, RowUpdate, RowDlc, RowExtras, RowReinstall, RowInstall };
        constexpr std::size_t kRows = 8;
        constexpr int kMenuX = 780;
        constexpr int kMenuY = 96;
        constexpr int kMenuRowHeight = 72;

        std::int64_t FreeSpace(NcmStorageId id)
        {
            NcmContentStorage storage{};
            s64 space = -1;
            if (R_FAILED(ncmOpenContentStorage(&storage, id))) return -1;
            if (R_FAILED(ncmContentStorageGetFreeSpaceSize(&storage, &space))) space = -1;
            ncmContentStorageClose(&storage);
            return space;
        }

        inst::ftp::InstalledVersions ReadPackages(const std::set<std::uint64_t>* wanted, bool gameCard)
        {
            inst::ftp::InstalledVersions versions;
            if (R_FAILED(nsInitialize())) return versions;
            std::vector<NsApplicationRecord> records(64);
            for (s32 offset = 0, count = 0; R_SUCCEEDED(nsListApplicationRecord(records.data(), records.size(), offset, &count)) && count > 0; offset += count) {
                for (s32 i = 0; i < count; i++) {
                    const u64 base = records[i].application_id;
                    s32 total = 0, found = 0;
                    if ((wanted && !wanted->count(base)) || R_FAILED(nsCountApplicationContentMeta(base, &total)) || total <= 0) continue;
                    std::vector<NsApplicationContentMetaStatus> list(total);
                    if (R_FAILED(nsListApplicationContentMetaStatus(base, 0, list.data(), total, &found))) continue;
                    for (s32 k = 0; k < found; k++) {
                        // Archived titles are listed without a storage.
                        if (list[k].storageID != NcmStorageId_SdCard && list[k].storageID != NcmStorageId_BuiltInUser &&
                            !(gameCard && list[k].storageID == NcmStorageId_GameCard)) continue;
                        const u8 type = list[k].meta_type;
                        if (type != NcmContentMetaType_Application && type != NcmContentMetaType_Patch && type != NcmContentMetaType_AddOnContent) continue;
                        auto& version = versions[list[k].application_id];
                        version = std::max(version, list[k].version);
                    }
                }
            }
            nsExit();
            return versions;
        }

        std::string KindName(const inst::ftp::BundleItem& item)
        {
            switch (item.id.kind) {
                case inst::ftp::PackageKind::Game: return Tr("Base");
                case inst::ftp::PackageKind::Update: return Tr("Update");
                case inst::ftp::PackageKind::Dlc: return Tr("DLC");
                default: return Tr("File");
            }
        }
    }

    inst::ftp::InstalledVersions InstalledPackages(const std::vector<inst::ftp::LibraryFile>& selected)
    {
        std::set<std::uint64_t> wanted;
        for (const auto& file : selected) wanted.insert(inst::ftp::IdentifyPackage(file.path).baseTitleId);
        wanted.erase(0);
        if (wanted.empty()) return {};
        return ReadPackages(&wanted, false);
    }

    inst::ftp::InstalledVersions PlayablePackages() { return ReadPackages(nullptr, true); }

    ftpInstallPage::ftpInstallPage(std::vector<inst::ftp::BundleItem> bundle) : Layout::Layout(), items(std::move(bundle))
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
        this->heading->SetText(Tr("Install from FTP"));
        this->title = text(200, 100, 28);
        this->summary = text(200, 180, 20);
        this->warning = text(200, 238, 20);
        this->warning->SetColor(COLOR("#FF8A9AFF"));
        this->pages = text(28, 622, 18);
        this->hints = text(10, 678, 20);
        this->cover = pu::ui::elm::Image::New(24, 108, inst::theme::Asset("romfs:/images/icons/title-placeholder.png"));
        this->Add(this->cover);
        for (std::size_t i = 0; i < kRows; i++) {
            const int y = 318 + static_cast<int>(i) * 38;
            this->rows.push_back({text(28, y, 20), text(510, y, 20), text(600, y, 20)});
        }
        this->installButton = pu::ui::elm::Rectangle::New(kMenuX + 2, kMenuY, 1280 - kMenuX - 20, kMenuRowHeight, inst::theme::Color("highlight", COLOR("#2FD0BD33")), 12);
        this->Add(this->installButton);
        this->menu = inst::theme::Menu::New(kMenuX, kMenuY, 1280 - kMenuX - 16, COLOR("#FFFFFF00"), kMenuRowHeight, RowInstall + 1, 24);
        this->menu->SetOnFocusColor(inst::theme::Color("highlight", inst::config::oledMode ? COLOR("#FFFFFF33") : COLOR("#00000033")));
        this->menu->SetScrollbarColor(inst::theme::Color("scrollbar", COLOR("#FFFFFF66")));
        this->Add(this->menu);
        for (int i = 0; i <= RowInstall; i++) this->values.push_back(text(0, kMenuY + i * kMenuRowHeight + 23, 24));

        if (R_SUCCEEDED(ncmInitialize())) {
            this->freeSpace[0] = FreeSpace(NcmStorageId_SdCard);
            this->freeSpace[1] = FreeSpace(NcmStorageId_BuiltInUser);
            ncmExit();
        }
        const auto selected = static_cast<std::size_t>(std::count_if(this->items.begin(), this->items.end(), [](const auto& item) { return item.selected; }));
        const auto& first = this->items.front();
        this->title->SetText(selected == 1 ? inst::ftp::WrapColumns(ftpInstStuff::packageTitle(first.file.path), 36, 2)
            : Tr("{0} selected files", {std::to_string(selected)}));
        std::vector<std::uint8_t> data;
        if (first.id.baseTitleId != 0 && inst::offline::TryGetIconData(first.id.baseTitleId, data) && !data.empty()) {
            this->cover->SetJpegImage(data.data(), static_cast<s32>(data.size()));
            if (!this->cover->IsImageValid()) this->cover->SetImage(inst::theme::Asset("romfs:/images/icons/title-placeholder.png"));
        }
        this->cover->SetWidth(160);
        this->cover->SetHeight(160);
        this->SetOnInput([this](u64 down, u64, u64, pu::ui::Touch pos) { this->onInput(down, pos); });
        this->draw(RowInstall);
    }

    inst::ftp::BundleOptions ftpInstallPage::options() const
    {
        return {inst::config::ftpIncludeUpdate, inst::config::ftpIncludeDlc, this->reinstall};
    }

    bool ftpInstallPage::hasCartridge() const
    {
        return std::any_of(this->items.begin(), this->items.end(), [&](const auto& item) { return inst::ftp::IsCartridge(item.file.path) && inst::ftp::IsIncluded(item, this->options()); });
    }

    std::uint64_t ftpInstallPage::includedSize(std::size_t& count) const
    {
        std::uint64_t size = 0;
        count = 0;
        for (const auto& item : this->items) {
            if (!inst::ftp::IsIncluded(item, this->options())) continue;
            count++;
            size += item.file.size;
        }
        return size;
    }

    std::size_t ftpInstallPage::optional(inst::ftp::PackageKind kind, bool onlyMissing) const
    {
        return std::count_if(this->items.begin(), this->items.end(), [&](const auto& item) {
            return !item.selected && item.id.kind == kind && !(onlyMissing && item.installed && !this->reinstall);
        });
    }

    void ftpInstallPage::draw(int selectedRow)
    {
        struct Line { int row; std::string name, value; bool on; };
        std::vector<Line> lines;
        const auto choice = [&](int row, const std::string& name, inst::ftp::PackageKind kind, bool on) {
            const auto total = this->optional(kind, false), missing = this->optional(kind, true);
            const std::string several = missing > 1 ? " (" + std::to_string(missing) + ")" : "";
            lines.push_back({row, name, total == 0 ? Tr("None found") : missing == 0 ? Tr("Installed") : (on ? "common.yes"_lang : "common.no"_lang) + several, missing != 0 && on});
        };
        std::size_t count = 0;
        const auto size = this->includedSize(count);
        const auto space = this->freeSpace[inst::config::ftpInstallToNand ? 1 : 0];
        const bool update = inst::config::ftpXciUpdate, dlc = inst::config::ftpXciDlc;
        const bool cartridge = this->hasCartridge();
        lines.push_back({RowLocation, Tr("Location"), inst::config::ftpInstallToNand ? Tr("System memory") : Tr("microSD card"), true});
        choice(RowUpdate, Tr("Latest update"), inst::ftp::PackageKind::Update, inst::config::ftpIncludeUpdate);
        choice(RowDlc, Tr("All DLC"), inst::ftp::PackageKind::Dlc, inst::config::ftpIncludeDlc);
        // Rows without any effect would only distract.
        if (cartridge) lines.push_back({RowExtras, Tr("Inside XCI"), update && dlc ? Tr("Update and DLC") : update ? Tr("Update only") : dlc ? Tr("DLC only") : Tr("Game only"), update || dlc});
        if (std::any_of(this->items.begin(), this->items.end(), [](const auto& item) { return item.installed; }))
            lines.push_back({RowReinstall, Tr("Reinstall"), this->reinstall ? "common.yes"_lang : "common.no"_lang, this->reinstall});
        lines.push_back({RowInstall, count == 0 ? Tr("Nothing to install") : count == 1 ? Tr("Install") : Tr("Install {0} files", {std::to_string(count)}), "", true});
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

        this->summary->SetText((cartridge && !(update && dlc) ? Tr("To download: up to {0}", {inst::ftp::FormatSize(size)}) : Tr("To download: {0}", {inst::ftp::FormatSize(size)})) + "\n" +
            Tr("Free space: {0}", {space < 0 ? Tr("unknown") : inst::ftp::FormatSize(static_cast<std::uint64_t>(space))}));
        this->warning->SetText(space >= 0 && size > static_cast<std::uint64_t>(space) ? Tr("Not enough free space") : "");
        this->drawRows();
    }

    void ftpInstallPage::drawRows()
    {
        const auto options = this->options();
        for (std::size_t i = 0; i < kRows; i++) {
            const std::size_t index = this->firstRow + i;
            const bool used = index < this->items.size();
            auto& row = this->rows[i];
            for (auto& block : {row.name, row.kind, row.state}) block->SetVisible(used);
            if (!used) continue;
            const auto& item = this->items[index];
            const bool included = inst::ftp::IsIncluded(item, options);
            const auto color = COLOR(included ? "#FFFFFFFF" : "#FFFFFF77");
            for (auto& block : {row.name, row.kind, row.state}) block->SetColor(color);
            // The rows of one game would otherwise differ only in the part that is cut off.
            std::string name = ftpInstStuff::packageTitle(item.file.path);
            for (const auto& other : this->items) {
                if (item.id.kind == inst::ftp::PackageKind::Game || other.id.kind != inst::ftp::PackageKind::Game || other.id.baseTitleId != item.id.baseTitleId) continue;
                const std::string game = ftpInstStuff::packageTitle(other.file.path);
                const auto start = name.compare(0, game.size(), game) == 0 ? name.find_first_not_of(" :-", game.size()) : std::string::npos;
                if (start != std::string::npos) name = "   " + name.substr(start);
                break;
            }
            row.name->SetText(inst::ftp::FitColumns(name, 40));
            row.kind->SetText(KindName(item));
            row.state->SetText(item.installed && !included ? Tr("Installed") : !included ? Tr("Skipped") : item.file.hasSize ? inst::ftp::FormatSize(item.file.size) : Tr("Unknown size"));
        }
        const bool more = this->items.size() > kRows;
        this->pages->SetVisible(more);
        if (more) this->pages->SetText(Tr("{0} of {1}", {std::to_string(this->firstRow + 1) + "-" + std::to_string(std::min(this->firstRow + kRows, this->items.size())),
            std::to_string(this->items.size())}));
        this->hints->SetText("\uE0E0 " + Tr("Select") + "    " + (more ? "\uE0E4/\uE0E5 " + Tr("Page") + "    " : "") + "\uE0E1 " + Tr("Back"));
    }

    void ftpInstallPage::activate(int index)
    {
        if (index == RowLocation) inst::config::ftpInstallToNand = !inst::config::ftpInstallToNand;
        else if (index == RowUpdate && this->optional(inst::ftp::PackageKind::Update, true)) inst::config::ftpIncludeUpdate = !inst::config::ftpIncludeUpdate;
        else if (index == RowDlc && this->optional(inst::ftp::PackageKind::Dlc, true)) inst::config::ftpIncludeDlc = !inst::config::ftpIncludeDlc;
        else if (index == RowExtras && this->hasCartridge()) {
            // Both, update only, DLC only, neither.
            if (!inst::config::ftpXciDlc) inst::config::ftpXciUpdate = !inst::config::ftpXciUpdate;
            inst::config::ftpXciDlc = !inst::config::ftpXciDlc;
        }
        else if (index == RowReinstall && std::any_of(this->items.begin(), this->items.end(), [](const auto& item) { return item.installed; })) this->reinstall = !this->reinstall;
        else if (index == RowInstall) {
            std::size_t count = 0;
            const auto size = this->includedSize(count);
            if (count == 0) return;
            const auto space = this->freeSpace[inst::config::ftpInstallToNand ? 1 : 0];
            this->confirmed = space < 0 || size <= static_cast<std::uint64_t>(space) ||
                mainApp->CreateShowDialog(Tr("Not enough free space"), Tr("The files need {0} or more,\nbut only {1} is free.", {inst::ftp::FormatSize(size),
                    inst::ftp::FormatSize(static_cast<std::uint64_t>(space))}), {"common.cancel"_lang, Tr("Install anyway")}, false) == 1;
            return;
        } else return;
        this->draw(index);
    }

    void ftpInstallPage::onInput(u64 Down, pu::ui::Touch)
    {
        inst::util::playNavigationClickIfNeeded(Down);
        if (Down & HidNpadButton_B) this->canceled = true;
        else if (Down & (HidNpadButton_Left | HidNpadButton_Right)) {
            const int row = this->shown[this->menu->GetSelectedIndex()];
            if (row != RowInstall) this->pressed = row;
        }
        else if ((Down & HidNpadButton_L) && this->firstRow > 0) {
            this->firstRow -= kRows;
            this->drawRows();
        } else if ((Down & HidNpadButton_R) && this->firstRow + kRows < this->items.size()) {
            this->firstRow += kRows;
            this->drawRows();
        }
    }

    bool ftpInstallPage::loop()
    {
        while (!this->canceled && !this->confirmed && mainApp->IsShown()) {
            mainApp->CallForRender();
            if (this->pressed < 0 || this->canceled) continue;
            const int index = this->pressed;
            this->pressed = -1;
            this->activate(index);
        }
        return this->confirmed;
    }

    std::vector<inst::ftp::LibraryFile> ftpInstallPage::Ask(std::vector<inst::ftp::BundleItem> items, bool& reinstall)
    {
        std::vector<inst::ftp::LibraryFile> files;
        if (items.empty()) return files;
        const auto before = mainApp->GetCurrentLayout();
        const auto page = ftpInstallPage::New(std::move(items));
        mainApp->LoadLayout(page);
        const bool confirmed = page->loop();
        mainApp->LoadLayout(before);
        mainApp->RestartFrame();
        inst::config::setConfig();
        if (!confirmed) return files;
        reinstall = page->reinstall;
        for (const auto& item : page->items)
            if (inst::ftp::IsIncluded(item, page->options())) files.push_back(item.file);
        return files;
    }
}
