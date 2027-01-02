#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <unordered_set>
#include "ftpInstall.hpp"
#include "localizationInstall.hpp"
#include "ui/localizationPage.hpp"
#include "ui/MainApplication.hpp"
#include "ui/ftpInstallPage.hpp"
#include "ui/ftpPage.hpp"
#include "util/config.hpp"
#ifdef DEV_REMOTE
#include "util/dev_remote.hpp"
#endif
#include "util/ftp_bundle.hpp"
#include "util/ftp_titles.hpp"
#include "util/lang.hpp"
#include "util/offline_title_db.hpp"
#include "util/theme.hpp"
#include "util/util.hpp"

#define COLOR(hex) inst::theme::Palette(hex)

namespace inst::ui {
    extern MainApplication *mainApp;
    void mainMenuThread(); // Questions asked after starting the app; see mainPage.cpp.

    namespace {
        enum FormRow { RowHost, RowPort, RowUser, RowPassword, RowPath, RowSecurity, RowTest, RowConnect };

        std::string FormHints() { return Tr("\uE0E0 Edit/Select    \uE0E3 Clear field    \uE0E1 Back"); }
        std::string BusyHints() { return Tr("\uE0E1 Cancel"); }

        constexpr std::size_t kMaxSearchResults = 500;
        constexpr int kSideWidth = 250;
        constexpr int kSideRowHeight = 54;
        constexpr int kSideY = 152;
        constexpr int kListY = 144; // 10 rows of 50.
        constexpr int kCardY = 140;
        constexpr int kCardHeight = 510;
        constexpr int kListWidth = 690; // The rest of the screen describes the focused file.
        constexpr int kRowColumns = 47;
        constexpr int kGridY = 185;

        bool SameProfile(const inst::ftp::Profile& a, const inst::ftp::Profile& b)
        {
            return a.host == b.host && a.port == b.port && a.username == b.username && a.password == b.password && a.path == b.path && a.useTls == b.useTls;
        }

        // Dialogs do not wrap text on their own.
        std::string WrapText(const std::string& text, std::size_t width = 68)
        {
            std::string wrapped;
            std::size_t column = 0;
            std::size_t start = 0;
            while (start < text.size()) {
                std::size_t end = text.find(' ', start);
                if (end == std::string::npos) end = text.size();
                const std::size_t length = end - start;
                const auto columns = static_cast<std::size_t>(std::count_if(text.begin() + start, text.begin() + end, [](char c) { return (c & 0xC0) != 0x80; }));
                if (column > 0 && column + 1 + columns > width) {
                    wrapped += "\n";
                    column = 0;
                } else if (column > 0) {
                    wrapped += " ";
                    column++;
                }
                wrapped += text.substr(start, length);
                column += columns;
                start = end + 1;
            }
            return wrapped;
        }

        std::string FormatDate(std::int64_t unixTime)
        {
            const std::time_t value = static_cast<std::time_t>(unixTime);
            std::tm local{};
            char text[32];
            if (value <= 0 || localtime_r(&value, &local) == nullptr || std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &local) == 0)
                return Tr("unknown date");
            return text;
        }

        void ShowMessage(const std::string& title, const std::string& text)
        {
            mainApp->CreateShowDialog(title, text, {"common.ok"_lang}, true);
        }
    }

    ftpPage::ftpPage() : Layout::Layout() {
        inst::theme::ApplyBackground(*this, inst::config::oledMode, inst::config::appDir);
        const auto topColor = inst::theme::Color("header", inst::config::oledMode ? COLOR("#000000FF") : COLOR("#170909FF"));
        const auto infoColor = inst::theme::Color("panel", inst::config::oledMode ? COLOR("#000000FF") : COLOR("#17090980"));
        const auto botColor = inst::theme::Color("footer", inst::config::oledMode ? COLOR("#000000FF") : COLOR("#17090980"));
        this->topRect = Rectangle::New(0, 0, 1280, 72, topColor);
        this->infoRect = Rectangle::New(0, 75, 1280, 60, infoColor);
        this->botRect = Rectangle::New(0, 660, 1280, 60, botColor);
        const std::string version = "v" + inst::config::appVersion + (inst::config::appGitMeta.empty() ? "" : ("\n" + inst::config::appGitMeta));
        this->titleImage = Image::New(0, -8, inst::theme::Asset("romfs:/images/logo.png"));
        this->appVersionText = TextBlock::New(486, 29, version, 22);
        this->titleImage->SetWidth(480);
        this->titleImage->SetHeight(93);
        this->appVersionText->SetColor(COLOR("#FFFFFFFF"));
        this->timeText = TextBlock::New(0, 18, "--:--", 22);
        this->timeText->SetColor(COLOR("#FFFFFFFF"));
        this->ipText = TextBlock::New(0, 26, "IP: --", 16);
        this->ipText->SetColor(COLOR("#FFFFFFFF"));
        this->sysLabelText = TextBlock::New(0, 6, Tr("System Memory"), 16);
        this->sysLabelText->SetColor(COLOR("#FFFFFFFF"));
        this->sysFreeText = TextBlock::New(0, 42, Tr("Free --"), 16);
        this->sysFreeText->SetColor(COLOR("#FFFFFFFF"));
        this->sdLabelText = TextBlock::New(0, 6, Tr("microSD Card"), 16);
        this->sdLabelText->SetColor(COLOR("#FFFFFFFF"));
        this->sdFreeText = TextBlock::New(0, 42, Tr("Free --"), 16);
        this->sdFreeText->SetColor(COLOR("#FFFFFFFF"));
        this->sysBarBack = Rectangle::New(0, 30, 180, 6, COLOR("#FFFFFF33"));
        this->sysBarFill = Rectangle::New(0, 30, 0, 6, COLOR("#FF4D4DFF"));
        this->sdBarBack = Rectangle::New(0, 30, 180, 6, COLOR("#FFFFFF33"));
        this->sdBarFill = Rectangle::New(0, 30, 0, 6, COLOR("#FF4D4DFF"));
        this->netIndicator = Rectangle::New(0, 0, 6, 6, COLOR("#FF3B30FF"), 3);
        this->wifiBar1 = Rectangle::New(0, 0, 4, 4, COLOR("#FFFFFF55"));
        this->wifiBar2 = Rectangle::New(0, 0, 4, 7, COLOR("#FFFFFF55"));
        this->wifiBar3 = Rectangle::New(0, 0, 4, 10, COLOR("#FFFFFF55"));
        this->batteryOutline = Rectangle::New(0, 0, 24, 12, COLOR("#FFFFFF66"));
        this->batteryFill = Rectangle::New(0, 0, 0, 10, COLOR("#4CD964FF"));
        this->batteryCap = Rectangle::New(0, 0, 3, 6, COLOR("#FFFFFF66"));
        this->pageInfoText = TextBlock::New(10, 89, "FTP", 30);
        this->pageInfoText->SetColor(COLOR("#FFFFFFFF"));
        this->butText = TextBlock::New(10, 678, FormHints(), 20);
        this->butText->SetColor(COLOR("#FFFFFFFF"));
        this->menu = inst::theme::Menu::New(0, kListY, 1280, COLOR("#FFFFFF00"), 50, 10, 22);
        this->side = inst::theme::Menu::New(8, kSideY, kSideWidth - 16, COLOR("#FFFFFF00"), kSideRowHeight, SideCount, 22);
        this->side->SetOnFocusColor(inst::theme::Color("highlight", COLOR("#FFFFFF44")));
        for (const char* name : {"Games", "New games", "Updates", "DLC", "Translations", "Queue", "File browser", "Other sources", "Options"}) {
            auto row = pu::ui::elm::MenuItem::New(Tr(name));
            row->SetColor(COLOR("#FFFFFFFF"));
            this->side->AddItem(row);
            auto count = TextBlock::New(0, kSideY + static_cast<int>(this->sideCounts.size()) * kSideRowHeight + 18, "", 18);
            // What is waiting for the user stands out.
            const auto place = this->sideCounts.size();
            count->SetColor(COLOR(place == SideUpdates ? "#FF7777FF" : place == SideDlc ? "#FF9999FF" : place == SideQueue ? "#8FB0FFFF" : "#A8A8B8FF"));
            this->sideCounts.push_back(count);
        }
        this->side->SetActive(false);
        if (inst::config::oledMode) {
            this->menu->SetOnFocusColor(inst::theme::Color("highlight", COLOR("#FFFFFF33")));
            this->menu->SetScrollbarColor(inst::theme::Color("scrollbar", COLOR("#FFFFFF66")));
        } else {
            this->menu->SetOnFocusColor(inst::theme::Color("highlight", COLOR("#00000033")));
            this->menu->SetScrollbarColor(inst::theme::Color("scrollbar", COLOR("#17090980")));
        }
        this->menu->SetScrolling(true);
        this->menu->SetMarked([this](s32 index) {
            if (this->view != View::Browser || this->selectedFiles.empty()) return false;
            const auto* entry = this->entryAt(index);
            return entry != nullptr && !entry->isDirectory && this->isSelected(inst::ftp::JoinPath(this->currentPath, entry->name));
        });
        this->Add(this->topRect);
        this->Add(this->infoRect);
        this->Add(this->botRect);
        this->Add(this->titleImage);
        this->Add(this->appVersionText);
        this->Add(this->sysBarBack);
        this->Add(this->sysBarFill);
        this->Add(this->sdBarBack);
        this->Add(this->sdBarFill);
        this->Add(this->sysLabelText);
        this->Add(this->sysFreeText);
        this->Add(this->sdLabelText);
        this->Add(this->sdFreeText);
        this->Add(this->netIndicator);
        this->Add(this->wifiBar1);
        this->Add(this->wifiBar2);
        this->Add(this->wifiBar3);
        this->Add(this->batteryOutline);
        this->Add(this->batteryFill);
        this->Add(this->batteryCap);
        this->Add(this->timeText);
        this->Add(this->ipText);
        this->Add(this->butText);
        this->Add(this->pageInfoText);
        this->sideCard = Rectangle::New(8, kCardY, kSideWidth - 16, kCardHeight, COLOR("#17171CD0"), 16);
        this->listCard = Rectangle::New(kSideWidth, kCardY, 0, kCardHeight, COLOR("#17171CD0"), 16);
        this->detailCard = Rectangle::New(kSideWidth + kListWidth + 8, kCardY, 1272 - kSideWidth - kListWidth - 8, kCardHeight, COLOR("#17171CD0"), 16);
        this->Add(this->sideCard);
        this->Add(this->listCard);
        this->Add(this->detailCard);
        this->Add(this->menu);
        this->Add(this->side);
        for (auto& count : this->sideCounts) this->Add(count);
        this->coverImage = Image::New(982, 158, inst::theme::Asset("romfs:/images/icons/title-placeholder.png"));
        this->detailText = TextBlock::New(964, 430, "", 20);
        this->detailText->SetColor(COLOR("#FFFFFFFF"));
        this->emptyText = TextBlock::New(kSideWidth + 40, 160, "", 22);
        this->emptyText->SetColor(COLOR("#FFFFFFAA"));
        this->Add(this->emptyText);
        this->Add(this->coverImage);
        this->Add(this->detailText);
        this->grid = CoverGrid::New(kSideWidth + 26, kGridY, this->gridSource());
        this->gridTitle = TextBlock::New(kSideWidth + 22, 146, "", 22);
        this->gridTitle->SetColor(COLOR("#FFFFFFFF"));
        this->Add(this->grid);
        this->Add(this->gridTitle);
        this->setPanelVisible(false);
        this->setSideVisible(false);
        this->AddThread([this] {
            if (this->openPending > 0) {
                if (--this->openPending == 0) this->start();
                return;
            }
            this->pollOperation();
            if (!this->operation && !this->queueAddMode && !this->handlingInput && !mainApp->IsDialogOpen()) mainMenuThread();
        });
    }

    ftpPage::~ftpPage() {
        this->stopBackgroundWork();
    }

    void ftpPage::stopBackgroundWork() {
        this->stopScan();
        if (!this->operation) return;
        this->operation->cancel = true;
        if (this->operation->worker.joinable()) this->operation->worker.join();
        this->operation.reset();
    }

    void ftpPage::setHeading(const std::string& text) {
        if (text == this->shownHeading) return;
        this->shownHeading = text;
        this->pageInfoText->SetText(inst::ftp::Ellipsize(text, 78));
    }

    void ftpPage::setHints(const std::string& text) {
        this->butText->SetText(text);
        this->bottomHintSegments = BuildBottomHintSegments(text, 10, 20);
    }

    void ftpPage::addRow(const std::string& text, const std::string& icon) {
        // Setting an icon opens its file, which takes far too long for thousands
        // of rows. Copies share the result.
        auto& pattern = this->rowTemplates[icon];
        if (!pattern) {
            pattern = pu::ui::elm::MenuItem::New("");
            pattern->SetColor(COLOR("#FFFFFFFF"));
            pattern->SetIcon(inst::theme::Asset("romfs:/images/icons/" + icon));
        }
        auto row = std::make_shared<pu::ui::elm::MenuItem>(*pattern);
        row->SetName(text);
        this->menu->AddItem(row);
    }

    bool ftpPage::HasServer() {
        return !inst::ftp::LoadProfile().host.empty();
    }

    void ftpPage::show() {
        mainApp->LoadLayout(mainApp->ftppage);
        if (this->browserLoaded || this->operation) {
            // Something may have been installed in the meantime.
            this->markCountsStale();
            this->titles.clear(); // The language or the title database may have changed.
            this->grid->Clear();
            this->detailPath.clear();
            return;
        }
        this->setHeading(Tr("Opening the game list..."));
        this->setHints("");
        this->openPending = 2;
    }

    // Looking up thousands of titles takes about a second.
    const std::string& ftpPage::titleOf(const std::string& path) {
        const auto found = this->titles.find(path);
        return found != this->titles.end() ? found->second : this->titles.emplace(path, inst::ftp::Displayable(ftpInstStuff::packageTitle(path))).first->second;
    }

    void ftpPage::setSideVisible(bool visible) {
        this->side->SetVisible(visible);
        this->sideCard->SetVisible(visible);
        this->detailCard->SetVisible(visible && !this->showsGrid());
        this->listCard->SetX(visible ? kSideWidth : 8);
        this->listCard->SetWidth(!visible ? 1264 : this->showsGrid() ? 1272 - kSideWidth : kListWidth);
        for (auto& count : this->sideCounts) count->SetVisible(visible);
        this->emptyText->SetVisible(false);
        const bool covers = visible && this->showsGrid();
        this->grid->SetVisible(covers);
        this->gridTitle->SetVisible(covers);
        this->menu->SetVisible(!covers);
        this->menu->SetX(visible ? kSideWidth + 4 : 12);
        this->menu->SetWidth(visible ? kListWidth - 8 : 1256);
    }

    void ftpPage::focusSide(bool active) {
        this->sideActive = active;
        this->side->SetActive(active);
        this->menu->SetActive(!active);
        this->grid->SetActive(!active);
        this->syncSide();
        this->setHints(active ? Tr("\uE0E0 Open    \uE0E1 Back to the list") : this->browserHints());
    }

    int ftpPage::currentSide() const {
        switch (this->searchQuery.empty() ? this->newList : this->searchReturnList) {
            case NewList::All: return SideGames;
            case NewList::Games: return SideNewGames;
            case NewList::Updates: return SideUpdates;
            case NewList::Dlc: return SideDlc;
            case NewList::Local: return SideLocal;
            default: return SideFiles;
        }
    }

    // While the user is moving through the left menu, it keeps their place.
    void ftpPage::syncSide() {
        if (!this->sideActive) this->side->SetSelectedIndex(this->currentSide());
    }

    void ftpPage::openSide(int index) {
        this->focusSide(false);
        if (index == SideQueue) {
            if (this->queueAddMode) instPage::showQueue();
            else if (this->savedQueue().empty()) ShowMessage(Tr("Queue"), Tr("No files are waiting to be installed.\n\nPress \uE0E0 on a game to install it, or select\nseveral with \uE0E3 first."));
            else this->offerQueue();
            return;
        }
        if (index == SideOther || index == SideOptions) {
            if (this->queueAddMode) {
                ShowMessage(Tr("Installing"), Tr("This is available again after the installation."));
                return;
            }
            if (index == SideOptions) {
                mainApp->optionspage->show(true);
                return;
            }
            // Leave the network to the other source; see pollScan.
            if (this->scan && !this->scan->done) {
                this->stopScan();
                this->scanStarted = false;
            }
            mainApp->LoadLayout(mainApp->mainPage);
            return;
        }
        if (index == SideLocal && this->queueAddMode) {
            ShowMessage(Tr("Installing"), Tr("This is available again after the installation."));
            return;
        }
        if (index == this->currentSide() && this->searchQuery.empty()) return;
        this->keepPartial();
        if (index == SideFiles) {
            this->rememberFocus();
            this->openFiles();
            return;
        }
        this->enterSearch();
        const NewList list = index == SideGames ? NewList::All : index == SideNewGames ? NewList::Games :
            index == SideUpdates ? NewList::Updates : index == SideDlc ? NewList::Dlc : NewList::Local;
        this->showNewList(list, this->lastFocus[list]);
    }

    // The folder that was open last.
    void ftpPage::openFiles() {
        if (this->usingLibrary) {
            this->openFolder(this->nearestFolder(this->searchReturnPath), this->lastFocus[NewList::None]);
            return;
        }
        this->clearSearch();
        this->currentPath = this->searchReturnPath;
        this->entries = this->searchReturnEntries; // Kept: a queue may return to the search.
        this->drawBrowser(this->lastFocus[NewList::None]);
    }

    void ftpPage::refreshCounts() {
        this->countsStale = false;
#ifdef DEV_REMOTE
        const auto started = std::chrono::steady_clock::now();
#endif
        const auto known = this->knownFiles();
        this->missing = this->findMissing();
        const auto& missing = this->missing;
        this->findPackages();
        const std::size_t counts[] = {inst::ftp::FindGames(known).size(), missing.games.size(), missing.updates.size(), missing.dlc.size(), static_cast<std::size_t>(std::count_if(this->packages.begin(), this->packages.end(), [this](const auto& item) { return this->isForConsole(item.second); })),
            this->queueAddMode ? 0 : this->savedQueue().size()};
        for (std::size_t i = 0; i < std::size(counts); i++) {
            this->sideCounts[i]->SetText(i == SideQueue && counts[i] == 0 ? "" : std::to_string(counts[i]));
            this->sideCounts[i]->SetX(kSideWidth - 26 - this->sideCounts[i]->GetTextWidth());
        }
#ifdef DEV_REMOTE
        inst::dev::Log("Counting the lists took %d ms", static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()));
#endif
    }

    // From the results of a search to where it was started, from a folder to its
    // parent, then to all games, and from there out of the app.
    void ftpPage::goBack() {
        if (!this->searchQuery.empty()) this->leaveSearch();
        else if (this->queueAddMode) instPage::showQueue();
        else if (this->newList == NewList::None && this->currentPath != this->topPath() && this->currentPath != inst::ftp::NormalizePath(this->profile.path)) this->openParent();
        else if (this->newList != NewList::All && !this->knownFiles().empty()) this->openSide(SideGames);
        else mainApp->AskExit();
    }

    bool ftpPage::showsGrid() const {
        return inst::config::ftpGrid && this->view == View::Browser && this->inSearch();
    }

    int ftpPage::focusedIndex() const {
        if (this->showsGrid()) return this->grid->position.Count() > 0 ? this->grid->position.Index() : -1;
        return this->menu->GetItems().empty() ? -1 : this->menu->GetSelectedIndex();
    }

    void ftpPage::toggleGrid() {
        const inst::ftp::Entry* found = this->entryAt(this->focusedIndex());
        const std::string focused = found != nullptr ? found->name : "";
        inst::config::ftpGrid = !inst::config::ftpGrid;
        inst::config::setConfig();
        this->drawBrowser(focused);
    }

    // False when the button means something else, such as Left in the first column.
    bool ftpPage::moveInGrid(u64 down, bool held) {
        auto& position = this->grid->position;
        if (down & HidNpadButton_AnyLeft) return position.MoveColumn(-1);
        if (down & HidNpadButton_AnyRight) position.MoveColumn(1);
        else if (down & HidNpadButton_AnyUp) position.MoveRow(-1, !held);
        else if (down & HidNpadButton_AnyDown) position.MoveRow(1, !held);
        else return false;
        return true;
    }

    CoverGrid::Source ftpPage::gridSource() {
        const auto pathOf = [this](int index) { return inst::ftp::JoinPath(this->currentPath, this->entries[index].name); };
        CoverGrid::Source source;
        source.tile = [this, pathOf](int index) {
            const std::string path = pathOf(index);
            const auto id = inst::ftp::IdentifyPackage(path);
            const auto* package = this->packageAt(path);
            CoverGrid::Tile tile;
            tile.key = path;
            tile.marked = !this->selectedFiles.empty() && this->isSelected(path);
            if (package != nullptr) tile.label = localInst::Store().Find(path) != nullptr ? Tr("Installed") : this->isForConsole(*package) ? Tr("Have game") : "";
            else if (this->entries[index].isDirectory) tile.label = Tr("Folder");
            else if (this->queueAddMode && !instPage::canEnqueueTitle(path)) tile.label = Tr("In queue");
            else if (id.kind == inst::ftp::PackageKind::Update) tile.label = Tr("Update");
            else if (id.kind == inst::ftp::PackageKind::Dlc) tile.label = Tr("DLC");
            return tile;
        };
        source.cover = [this, pathOf](int index, std::vector<std::uint8_t>& data) {
            if (const auto* package = this->packageAt(pathOf(index)))
                return std::any_of(package->games.begin(), package->games.end(), [&](std::uint64_t game) { return inst::offline::TryGetIconData(game, data) && !data.empty(); });
            const auto id = inst::ftp::IdentifyPackage(pathOf(index));
            return id.baseTitleId != 0 && inst::offline::TryGetIconData(id.baseTitleId, data);
        };
        source.name = [this, pathOf](int index) {
            const std::string path = pathOf(index);
            std::string name = this->showTitles && !this->entries[index].isDirectory ? this->titleOf(path) : inst::ftp::BaseName(path);
            if (this->showsPackages()) name = inst::ftp::Displayable(name);
            // The tags do not fit, and the line above the grid shows them.
            if (const auto tags = name.find(" ["); tags != std::string::npos && tags > 0) name.erase(tags);
            return inst::ftp::WrapColumns(name, 13, 6);
        };
        return source;
    }

    void ftpPage::start() {
        const inst::ftp::Profile previous = this->profile;
        this->profile = inst::ftp::LoadProfile();
        if (!SameProfile(previous, this->profile)) this->forgetScan();
        this->browserLoaded = false;
        this->entries.clear();
        this->selectedFiles.clear();
        this->clearSearch();
        this->menu->ClearItems();
        if (this->profile.host.empty()) {
            this->showForm();
            return;
        }
        this->openProfile();
    }

    // The saved list needs no network, so it opens at once and with the NAS off.
    void ftpPage::openProfile() {
        this->allGames.clear(); // May be of another server.
        this->lastFocus.clear();
        this->usingLibrary = inst::ftp::LibraryMatches(this->library, this->profile);
        if (!this->usingLibrary) {
            inst::ftp::Library saved;
            if (inst::ftp::LoadLibrary(saved) && inst::ftp::LibraryMatches(saved, this->profile)) {
                this->library = std::move(saved);
                this->usingLibrary = true;
            }
        }
        if (this->usingLibrary) {
            this->searchReturnPath = this->library.root;
            this->browserLoaded = true;
            this->showNewList(NewList::All);
            this->markCountsStale();
            if (!this->scanStarted) this->startScan(false);
            return;
        }
        if (!this->scanStarted && this->unfinished.folders.empty()) {
            inst::ftp::Library saved;
            if (inst::ftp::LoadLibrary(saved, inst::ftp::UnfinishedLibraryPath()) && inst::ftp::LibraryMatches(saved, this->profile)) {
                this->partial.root = saved.root;
                this->partial.files = saved.files;
                this->unfinished = std::move(saved);
            }
        }
        // Coming back to this page must not need the network again.
        std::vector<inst::ftp::Entry> listed;
        if (this->cache->Get(inst::ftp::NormalizePath(this->profile.path), listed)) {
            this->showLiveFolder(inst::ftp::NormalizePath(this->profile.path), std::move(listed), "");
            return;
        }
        // What an earlier scan has found is shown at once; the new scan completes it.
        listed = inst::ftp::ListLibraryFolder(this->partial, inst::ftp::NormalizePath(this->profile.path));
        if (!listed.empty()) {
            this->showLiveFolder(inst::ftp::NormalizePath(this->profile.path), std::move(listed), "");
            return;
        }
        // Scanning starts once the login has worked; see showLiveFolder.
        this->startOperation(Task::Browse, this->profile, this->profile.path, Tr("Connecting to {0}...", {this->profile.host}));
    }

    std::string ftpPage::topPath() const {
        if (this->inSearch()) return this->currentPath;
        return this->usingLibrary ? this->library.root : "/";
    }

    void ftpPage::openFolder(const std::string& path, const std::string& selectName) {
        if (!this->usingLibrary) {
            // Files outside this folder are not in the queue's catalog.
            if (this->queueAddMode) return;
            std::vector<inst::ftp::Entry> listed;
            if (this->cache->Get(inst::ftp::NormalizePath(path), listed)) {
                this->showLiveFolder(path, std::move(listed), selectName);
                return;
            }
            this->startOperation(Task::Browse, this->profile, path, Tr("Loading {0}...", {path}), 0, selectName);
            return;
        }
        this->clearSearch();
        this->currentPath = path;
        this->entries = inst::ftp::ListLibraryFolder(this->library, path);
        this->browserLoaded = true;
        this->drawBrowser(selectName);
    }

    void ftpPage::showForm() {
        this->draft = this->profile;
        this->drawForm(this->draft.host.empty() ? RowHost : RowConnect);
    }

    void ftpPage::drawForm(int selectedIndex) {
        this->view = View::Form;
        this->setHeading(Tr("FTP connection"));
        this->setHints(FormHints());
        this->setPanelVisible(false);
        this->setSideVisible(false);
        this->rowTemplates.clear(); // The theme may have changed.
        this->menu->ClearItems();
        const auto& d = this->draft;
        this->addRow(Tr("Server: {0}", {d.host.empty() ? Tr("Not set") : inst::ftp::Ellipsize(d.host, 60)}), "settings.png");
        this->addRow(Tr("Port: {0}", {std::to_string(d.port)}), "settings.png");
        this->addRow(Tr("Username: {0}", {d.username.empty() ? Tr("Anonymous") : inst::ftp::Ellipsize(d.username, 60)}), "settings.png");
        this->addRow(Tr("Password: {0}", {d.password.empty() ? Tr("Not set") : Tr("Set")}), "settings.png");
        this->addRow(Tr("Start folder: {0}", {inst::ftp::Ellipsize(d.path, 60)}), "folder.png");
        this->addRow(Tr("Security: {0}", {d.useTls ? Tr("FTPS (encrypted, certificate not verified)") : Tr("FTP (not encrypted, home network only)")}), "settings.png");
        this->addRow(Tr("Test connection"), "lan-connection-waiting.png");
        this->addRow(Tr("Save and connect"), "cloud-download.png");
        this->menu->SetSelectedIndex(selectedIndex);
    }

    std::string ftpPage::browserHeading() const {
        std::string state;
        if (this->usingLibrary)
            state = (this->newList == NewList::All ? "" : Tr("{0} files, ", {std::to_string(this->library.files.size())})) + (this->scan ? Tr("updating") :
                this->scanFailed ? Tr("not updated since {0}", {FormatDate(this->library.syncedAt)}) : Tr("updated {0}", {FormatDate(this->library.syncedAt)}));
        else if (this->scan)
            state = Tr("scanning, {0} files so far", {std::to_string(std::max<std::size_t>(this->scan->progress.files, this->partial.files.size()))});
        else
            state = this->scanFailed ? Tr("scan failed") : Tr("not scanned");
        const std::string selection = this->selectedFiles.empty() ? "" : ", " + Tr("{0} selected", {std::to_string(this->selectedFiles.size())});
        if (this->newList == NewList::Local) return Tr("Translations") + "  (" + std::to_string(this->searchTotal) + ")";
        if (this->newList == NewList::All) return Tr("Games") + "  (" + std::to_string(this->searchTotal) + ", " + state + selection + ")";
        if (!this->inSearch())
            return inst::ftp::Ellipsize(this->currentPath, 40) + "  (" + state + (this->entries.empty() ? ", " + Tr("empty") : "") + selection + ")";
        const std::string name = this->newList == NewList::Games ? Tr("New games") : this->newList == NewList::Updates ? Tr("New updates") :
            this->newList == NewList::Dlc ? Tr("New DLC") : Tr("Search: {0}", {inst::ftp::Ellipsize(this->searchQuery, 24)});
        return name + "  (" + Tr("{0} found", {std::to_string(this->searchTotal)}) +
            (this->searchTotal > this->entries.size() ? ", " + Tr("first {0} shown", {std::to_string(this->entries.size())}) : "") + selection +
            (this->usingLibrary ? "" : "; " + state) + ")";
    }

    void ftpPage::drawBrowser(const std::string& selectName) {
        this->view = View::Browser;
        this->setHeading(this->browserHeading());
        this->setHints(this->browserHints());
        this->setSideVisible(true);
        this->syncSide();
        this->detailPath.clear();
        this->setPanelVisible(false);
        this->rowTemplates.clear();
        this->menu->ClearItems();
        const bool hasParent = this->currentPath != this->topPath();
        if (hasParent) this->addRow("..", "folder-upload.png");
        int selected = 0;
        const bool covers = this->showsGrid();
        for (std::size_t i = 0; i < this->entries.size(); i++) {
            const auto& entry = this->entries[i];
            if (covers) {
                // Needs no rows, which take most of the time of a long list.
            } else if (entry.isDirectory) {

                this->addRow(inst::ftp::FitColumns(inst::ftp::Displayable(!this->inSearch() ? entry.name : inst::ftp::BaseName(entry.name)), kRowColumns), "folder.png");
            } else {
                const std::string path = inst::ftp::JoinPath(this->currentPath, entry.name);
                const bool taken = this->queueAddMode && !instPage::canEnqueueTitle(path);
                const auto* package = this->packageAt(path);
                const std::string note = package != nullptr ? (localInst::Store().Find(path) != nullptr ? "  [" + Tr("Installed") + "]" : this->isForConsole(*package) ? "  [" + Tr("Have game") + "]" : "") : taken ? "  [" + Tr("In queue") + "]" : entry.hasSize ? "  [" + inst::ftp::FormatSize(entry.size) + "]" : "";
                this->addRow(inst::ftp::FitRow(this->showTitles ? this->titleOf(path) : inst::ftp::BaseName(path), note, kRowColumns),
                    package != nullptr ? "folder.png" : taken ? "title-placeholder.png" : "checkbox-blank-outline.png");
            }
            if (!selectName.empty() && (entry.name == selectName || inst::ftp::BaseName(entry.name) == selectName))
                selected = static_cast<int>(i) + (hasParent ? 1 : 0);
        }
        this->grid->StopScroll();
        this->grid->position.Reset(covers ? static_cast<int>(this->entries.size()) : 0, selected);
        this->gridTitle->SetText("");
        if (!this->menu->GetItems().empty()) this->menu->SetSelectedIndex(selected);
        if (covers ? !this->entries.empty() : !this->menu->GetItems().empty()) return;
        this->emptyText->SetText(!this->searchQuery.empty() ? Tr("Nothing was found.") :
            this->newList == NewList::Games ? Tr("Every game on the server is installed.") :
            this->newList == NewList::Updates ? Tr("The server has no newer updates\nfor the installed games.") :
            this->newList == NewList::Dlc ? Tr("No DLC on the server is missing\nfor the installed games.") :
            this->newList == NewList::Local ? (this->usingLibrary ? Tr("The server has no folder named \"Viet Hoa\".") : Tr("This list is ready once the server has been scanned.")) :
            this->newList == NewList::All ? Tr("No games have been found yet.") : Tr("This folder has no games."));
        this->emptyText->SetVisible(true);
    }

    void ftpPage::editField(int index) {
        auto& d = this->draft;
        switch (index) {
            case RowHost: {
                const std::string value = inst::util::softwareKeyboard(Tr("NAS IP address or name, e.g. 192.168.1.10"), d.host, 200);
                if (value.empty()) break;
                const std::string host = inst::ftp::NormalizeHost(value);
                if (host.empty()) ShowMessage(Tr("Invalid server"), Tr("Enter only the IP address or name.\nThe port has its own field."));
                else d.host = host;
                break;
            }
            case RowPort: {
                const std::string value = inst::util::numericKeyboard(Tr("FTP port (default 21)"), std::to_string(d.port), 5);
                if (value.empty()) break;
                const int port = std::atoi(value.c_str());
                if (port < 1 || port > 65535) ShowMessage(Tr("Invalid port"), Tr("Enter a number from 1 to 65535."));
                else d.port = port;
                break;
            }
            case RowUser: {
                const std::string value = inst::util::softwareKeyboard(Tr("FTP username"), d.username, 100);
                if (!value.empty()) d.username = value;
                break;
            }
            case RowPassword: {
                // Never put the saved password back on screen.
                const std::string value = inst::util::softwareKeyboard(Tr("FTP password"), "", 100);
                if (!value.empty()) d.password = value;
                break;
            }
            case RowPath: {
                const std::string value = inst::util::softwareKeyboard(Tr("Start folder, e.g. /games"), d.path, 400);
                if (!value.empty()) d.path = inst::ftp::NormalizePath(value);
                break;
            }
            case RowSecurity:
                d.useTls = !d.useTls;
                break;
            default:
                return;
        }
        this->drawForm(index);
    }

    void ftpPage::clearField(int index) {
        const inst::ftp::Profile defaults;
        auto& d = this->draft;
        switch (index) {
            case RowHost: d.host.clear(); break;
            case RowPort: d.port = defaults.port; break;
            case RowUser: d.username.clear(); break;
            case RowPassword: d.password.clear(); break;
            case RowPath: d.path = defaults.path; break;
            case RowSecurity: d.useTls = defaults.useTls; break;
            default: return;
        }
        this->drawForm(index);
    }

    bool ftpPage::validateDraft() {
        if (!this->draft.host.empty()) return true;
        ShowMessage(Tr("FTP connection"), Tr("Enter the server address first."));
        return false;
    }

    void ftpPage::openParent() {
        this->openFolder(inst::ftp::ParentPath(this->currentPath), inst::ftp::BaseName(this->currentPath));
    }

    void ftpPage::activate(int index) {
        if (index < 0 || (!this->showsGrid() && index >= static_cast<int>(this->menu->GetItems().size()))) return;
        if (this->view == View::Form) {
            if (index == RowTest) {
                if (this->validateDraft())
                    this->startOperation(Task::TestConnection, this->draft, this->draft.path, Tr("Testing {0}...", {this->draft.host}));
            } else if (index == RowConnect) {
                if (!this->validateDraft()) return;
                if (!SameProfile(this->profile, this->draft)) this->forgetScan();
                this->profile = this->draft;
                this->browserLoaded = false;
                this->selectedFiles.clear();
                if (!inst::ftp::SaveProfile(this->profile))
                    ShowMessage(Tr("FTP connection"), Tr("The settings could not be saved to the SD card.\nThey will be used until the app closes."));
                this->openProfile();
            } else {
                this->editField(index);
            }
            return;
        }

        if (this->view == View::Actions) {
            if (index < static_cast<int>(this->actions.size())) this->runAction(this->actions[index]);
            return;
        }

        const inst::ftp::Entry* found = this->entryAt(index);
        if (found == nullptr) {
            if (index == 0 && this->currentPath != this->topPath()) this->openParent();
            return;
        }
        // Copied: opening a folder replaces the listing.
        const inst::ftp::Entry entry = *found;
        if (this->showsPackages()) {
            this->openPackage(inst::ftp::JoinPath(this->currentPath, entry.name));
            return;
        }
        if (entry.isDirectory) {
            this->openFolder(inst::ftp::JoinPath(this->currentPath, entry.name));
            return;
        }
        this->startInstall();
    }

    // Null for the ".." row and when nothing is listed.
    const inst::ftp::Entry* ftpPage::entryAt(int index) const {
        if (this->currentPath != this->topPath()) index--;
        return index >= 0 && index < static_cast<int>(this->entries.size()) ? &this->entries[index] : nullptr;
    }

    bool ftpPage::isSelected(const std::string& path) const {
        return std::any_of(this->selectedFiles.begin(), this->selectedFiles.end(), [&](const auto& file) { return file.path == path; });
    }

    void ftpPage::toggleSelection(const inst::ftp::Entry& entry) {
        const std::string path = inst::ftp::JoinPath(this->currentPath, entry.name);
        if (this->isSelected(path))
            this->selectedFiles.erase(std::remove_if(this->selectedFiles.begin(), this->selectedFiles.end(),
                [&](const auto& file) { return file.path == path; }), this->selectedFiles.end());
        else
            this->selectedFiles.push_back({path, entry.hasSize, entry.size, entry.modified});
    }

    void ftpPage::toggleFocused() {
        const inst::ftp::Entry* entry = this->entryAt(this->focusedIndex());
        if (entry == nullptr || entry->isDirectory || this->showsPackages()) return;
        if (this->queueAddMode && !instPage::canEnqueueTitle(inst::ftp::JoinPath(this->currentPath, entry->name))) return;
        this->toggleSelection(*entry);
        this->showSelection();
    }

    // Updates what depends on the selection. The rows themselves stay as they are.
    void ftpPage::showSelection() {
        this->setHeading(this->browserHeading());
        this->setHints(this->browserHints());
    }

    std::string ftpPage::browserHints() const {
        const auto count = this->selectedFiles.size();
        const std::string files = count < 2 ? "" : " " + Tr("{0} files", {std::to_string(count)});
        const bool folders = count == 0 && !this->inSearch();
        const std::string common = "    \uE0EF " + Tr("Search") + "    \uE0E2 " + Tr("More") + "    \uE0E6/\uE0E7 " + Tr("Page") + "    ";
        if (this->showsPackages())
            return "\uE0E0 " + Tr("Open") + common + "\uE0F0 " + (this->showsGrid() ? Tr("List") : Tr("Covers")) + "    \uE0ED " + Tr("Left menu") + "    \uE0E1 " + Tr("Back");
        return std::string("\uE0E0 ") + (folders ? Tr("Open") : (this->queueAddMode ? Tr("Add") : Tr("Install")) + files) + "    \uE0E3 " + Tr("Select") + common +
            (this->inSearch() ? "\uE0F0 " + (this->showsGrid() ? Tr("List") : Tr("Covers")) + "    " : "") + "\uE0ED " + Tr("Left menu") + "    \uE0E1 " +
            (!this->searchQuery.empty() ? Tr("Back") : this->queueAddMode ? Tr("Queue") : this->newList == NewList::All ? Tr("Exit") : Tr("Back"));
    }

    void ftpPage::showActions() {
        const inst::ftp::Entry* found = this->entryAt(this->focusedIndex());
        const bool isFile = found != nullptr && !found->isDirectory && !this->showsPackages();
        const bool canTest = isFile && found->hasSize && !this->queueAddMode;
        this->actionsReturnName = found != nullptr ? found->name : "";
        this->view = View::Actions;
        this->setHeading(Tr("More"));
        this->setHints(Tr("\uE0E0 Select    \uE0E1 Back"));
        this->setPanelVisible(false);
        this->setSideVisible(false);
        this->menu->ClearItems();
        this->actions.clear();
        const auto add = [this](Action action, const std::string& text, const std::string& icon) {
            this->actions.push_back(action);
            this->addRow(text, icon);
        };
        if (!this->showsPackages() && std::any_of(this->entries.begin(), this->entries.end(), [](const auto& entry) { return !entry.isDirectory; }))
            add(Action::SelectAll, Tr("Select all files shown"), "check-box-outline.png");
        if (!this->selectedFiles.empty()) add(Action::Clear, Tr("Clear selection ({0})", {std::to_string(this->selectedFiles.size())}), "checkbox-blank-outline.png");
        add(Action::Names, this->showTitles ? Tr("Show file names") : Tr("Show game titles"), "folder.png");
        // The connection and the list must not change during an installation.
        if (!this->queueAddMode) {
            add(Action::Rescan, this->scan ? Tr("Scan progress") : Tr("Scan the server again"), "save-data-cloud.png");
            add(Action::Connection, Tr("FTP connection"), "settings.png");
        }
        if (canTest) add(Action::TestRead, Tr("Test reading: {0}", {inst::ftp::FitColumns(inst::ftp::BaseName(this->actionsReturnName), 50)}), "wrench.png");
        this->menu->SetSelectedIndex(0);
    }

    void ftpPage::runAction(Action action) {
        const std::string name = this->actionsReturnName;
        if (action == Action::Clear) this->selectedFiles.clear();
        if (action == Action::Names) {
            this->showTitles = !this->showTitles;
            this->allGames.clear(); // Sorted by what is shown.
        }
        if (action == Action::SelectAll) {
            for (const auto& entry : this->entries) {
                const std::string path = inst::ftp::JoinPath(this->currentPath, entry.name);
                if (!entry.isDirectory && !this->isSelected(path) && (!this->queueAddMode || instPage::canEnqueueTitle(path))) this->toggleSelection(entry);
            }
        }
        this->drawBrowser(name);
        if (action == Action::Rescan) this->askScan();
        else if (action == Action::Connection) this->showForm();
        else if (action == Action::TestRead) {
            const inst::ftp::Entry* entry = this->entryAt(this->focusedIndex());
            if (entry != nullptr && !entry->isDirectory)
                this->startOperation(Task::TestFile, this->profile, inst::ftp::JoinPath(this->currentPath, entry->name), Tr("Testing {0}...", {entry->name}), entry->size);
        }
    }

    // All files that can be installed: the saved list or, without one, what has
    // been on screen and what the scan has found.
    std::vector<inst::ftp::LibraryFile> ftpPage::knownFiles() const {
        if (this->usingLibrary) return this->library.files;
        std::vector<inst::ftp::LibraryFile> known = this->partial.files;
        if (this->scan) {
            auto found = this->scan->progress.Found();
            if (found.size() > known.size()) known = std::move(found);
        }
        std::unordered_set<std::string> paths;
        for (const auto& file : known) paths.insert(file.path);
        const auto addFolder = [&](const std::string& path, const std::vector<inst::ftp::Entry>& listed) {
            for (const auto& entry : listed) {
                const std::string full = inst::ftp::JoinPath(path, entry.name);
                if (!entry.isDirectory && paths.insert(full).second) known.push_back({full, entry.hasSize, entry.size, entry.modified});
            }
        };
        addFolder(this->currentPath, this->entries);
        if (this->inSearch()) addFolder(this->searchReturnPath, this->searchReturnEntries);
        return known;
    }

    std::vector<inst::ftp::QueuedFile> ftpPage::savedQueue() const {
        inst::ftp::SavedQueue saved;
        if (!inst::ftp::LoadQueue(saved) || !inst::ftp::QueueMatches(saved, this->profile)) return {};
        return saved.files;
    }

    void ftpPage::offerQueue() {
        const auto files = this->savedQueue();
        if (files.empty()) return;
        std::string text;
        for (std::size_t i = 0; i < files.size() && i < 5; i++)
            text += WrapText(ftpInstStuff::packageTitle(files[i].file.path)) + "\n";
        if (files.size() > 5) text += Tr("and {0} more", {std::to_string(files.size() - 5)}) + "\n";
        const int answer = mainApp->CreateShowDialog(files.size() == 1 ? Tr("1 file is waiting to be installed") : Tr("{0} files are waiting to be installed", {std::to_string(files.size())}),
            text, {Tr("Install"), Tr("Later"), Tr("Clear queue")}, false);
        if (answer == 0) this->runInstall(files);
        else if (answer == 2) inst::ftp::SaveQueue({});
        this->markCountsStale();
    }

    // Installs the selected files, or the focused one when none is selected.
    void ftpPage::startInstall() {
        const inst::ftp::Entry* found = this->entryAt(this->focusedIndex());
        std::vector<inst::ftp::LibraryFile> files = this->selectedFiles;
        if (files.empty() && found != nullptr && !found->isDirectory)
            files.push_back({inst::ftp::JoinPath(this->currentPath, found->name), found->hasSize, found->size, found->modified});
        if (files.empty()) return;
        if (this->queueAddMode) {
            std::vector<std::string> paths;
            const inst::ftp::BundleOptions options = {inst::config::ftpIncludeUpdate, inst::config::ftpIncludeDlc};
            for (const auto& item : inst::ftp::FindBundle(files, this->knownFiles(), InstalledPackages(files)))
                if (inst::ftp::IsIncluded(item, options) && instPage::canEnqueueTitle(item.file.path)) paths.push_back(item.file.path);
            if (paths.empty()) {
                ShowMessage(Tr("Add to queue"), Tr("These files are already installed or in the queue."));
                return;
            }
            instPage::enqueueTitles(paths);
            instPage::showQueue();
            return;
        }
        const auto available = this->knownFiles();
        bool reinstall = false;
        files = ftpInstallPage::Ask(inst::ftp::FindBundle(files, available, InstalledPackages(files)), reinstall);
        std::vector<inst::ftp::QueuedFile> queued;
        for (auto& file : files) queued.push_back({std::move(file), inst::config::ftpInstallToNand, reinstall, inst::config::ftpXciUpdate, inst::config::ftpXciDlc});
        this->runInstall(queued);
    }

    void ftpPage::runInstall(const std::vector<inst::ftp::QueuedFile>& files) {
        if (files.empty()) return;
        if (inst::util::getIPAddress() == "1.0.0.127") {
            ShowMessage("main.net.title"_lang, "main.net.desc"_lang);
            return;
        }
        const inst::ftp::Entry* found = this->entryAt(this->focusedIndex());
        const std::string focused = found != nullptr ? found->name : "";
        const auto available = this->knownFiles();

        // Leave the network to the installation.
        const bool resumeScan = this->scan && !this->scan->done;
        const bool resumeManual = this->scanManual;
        if (resumeScan) this->stopScan();

        // The queue keeps what was not installed. If it stayed selected here as well,
        // A on another game would install it too.
        ftpInstStuff::installFromFtp(this->profile, files, available);
        this->selectedFiles.clear();
        this->markCountsStale();
        if (this->newList != NewList::None) this->refreshSearch(focused);
        else this->drawBrowser(focused);
        if (resumeScan) this->startScan(resumeManual);
    }

    void ftpPage::beginQueueAddMode() {
        this->queueSavedPlace = {this->currentPath, this->searchQuery, this->newList, this->searchReturnList, this->searchReturnPath, this->selectedFiles, this->entries};
        this->selectedFiles.clear();
        this->queueAddMode = true;
        this->touchTapActive = false;
        this->bottomHintTouch = {};
        this->drawBrowser("");
        mainApp->LoadLayout(mainApp->ftppage);
    }

    void ftpPage::endQueueAddMode() {
        if (!this->queueAddMode) return;
        this->queueAddMode = false;
        this->touchTapActive = false;
        this->bottomHintTouch = {};
        const Place place = std::move(this->queueSavedPlace);
        this->selectedFiles = place.selection;
        this->markCountsStale();
        // Folders can only be changed in the saved list; see openFolder.
        if (!place.query.empty() || place.list != NewList::None) {
            this->searchReturnPath = place.returnPath;
            this->searchReturnList = place.returnList;
            this->searchQuery = place.query;
            this->newList = place.list;
            this->refreshSearch();
        } else if (this->usingLibrary) {
            this->openFolder(place.path);
        } else {
            this->clearSearch();
            this->currentPath = place.path;
            this->entries = place.entries;
            this->drawBrowser("");
        }
    }

    void ftpPage::startSearch() {
        this->keepPartial();
        const std::string query = inst::util::softwareKeyboard(Tr("Search by title or file name"), this->searchQuery, 60);
        if (query.find_first_not_of(' ') == std::string::npos) return;
        this->enterSearch();
        this->showSearch(query);
    }

    void ftpPage::rememberFocus() {
        if (!this->searchQuery.empty()) return;
        const inst::ftp::Entry* found = this->entryAt(this->focusedIndex());
        this->lastFocus[this->newList] = found != nullptr ? found->name : "";
    }

    // Remembers the list or folder to return to.
    void ftpPage::enterSearch() {
        this->rememberFocus();
        if (!this->searchQuery.empty()) return;
        this->searchReturnList = this->newList;
        if (this->inSearch()) return;
        this->searchReturnPath = this->currentPath;
        this->searchReturnEntries = this->usingLibrary ? std::vector<inst::ftp::Entry>{} : this->entries;
    }

    // Reads the contents again, for example after an installation.
    void ftpPage::refreshSearch(const std::string& selectName) {
        if (this->newList != NewList::None) this->showNewList(this->newList, selectName);
        else this->showSearch(this->searchQuery, selectName);
    }

    inst::ftp::MissingFiles ftpPage::findMissing() {
        auto installed = PlayablePackages();
        this->installed = installed;
#ifdef DEV_REMOTE
        if (inst::dev::pretendInstalled != 0) installed[inst::dev::pretendInstalled] = 0;
#endif
        return inst::ftp::FindMissing(this->knownFiles(), installed, static_cast<std::int64_t>(std::time(nullptr)));
    }

    void ftpPage::showNewList(NewList list, const std::string& selectName) {
#ifdef DEV_REMOTE
        const auto started = std::chrono::steady_clock::now();
#endif
        if (list == NewList::Local) {
            this->searchQuery.clear();
            this->newList = list;
            this->listPackages("", selectName);
            return;
        }
        std::vector<inst::ftp::LibraryFile> files;
        const bool ready = list == NewList::All && this->usingLibrary && !this->allGames.empty();
        if (ready) {
            // Sorting thousands of titles takes up to a second while a scan is running.
        } else if (list == NewList::All) {
            files = inst::ftp::FindGames(this->knownFiles());
            if (this->showTitles) inst::ftp::SortByTitle(files, [this](const std::string& path) { return this->titleOf(path); });
            else inst::ftp::SortByTitle(files, inst::ftp::BaseName);
        } else {
            if (this->countsStale) this->refreshCounts();
            files = (list == NewList::Games ? missing.games : list == NewList::Updates ? missing.updates : missing.dlc);
        }
        if (list == NewList::Updates || list == NewList::Dlc) {
            // By game, because the title of a DLC may not contain it.
            std::vector<std::pair<std::string, inst::ftp::LibraryFile>> sorted;
            for (auto& file : files) {
                const auto id = inst::ftp::IdentifyPackage(file.path);
                inst::offline::TitleMetadata game;
                inst::offline::TryGetMetadata(id.baseTitleId, game);
                sorted.emplace_back(game.name + "\n" + ftpInstStuff::packageTitle(file.path), std::move(file));
            }
            std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            files.clear();
            for (auto& item : sorted) files.push_back(std::move(item.second));
        }
        this->searchQuery.clear();
        this->newList = list;
        this->searchTotal = ready ? this->allGames.size() : files.size();
        this->currentPath = this->usingLibrary ? this->library.root : "/";
        const std::size_t nameStart = this->currentPath == "/" ? 1 : this->currentPath.size() + 1;
        this->entries.clear();
        for (const auto& file : files) {
            if (list != NewList::All && this->entries.size() == kMaxSearchResults) break;
            inst::ftp::Entry entry;
            entry.name = file.path.substr(std::min(nameStart, file.path.size()));
            entry.hasSize = file.hasSize;
            entry.size = file.size;
            entry.modified = file.modified;
            this->entries.push_back(std::move(entry));
        }
        if (ready) this->entries = this->allGames;
        else if (list == NewList::All && this->usingLibrary) this->allGames = this->entries;
        this->drawBrowser(selectName);
#ifdef DEV_REMOTE
        inst::dev::Log("Showing a list of %d took %d ms", static_cast<int>(this->entries.size()), static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()));
#endif
    }

    // A game first, followed by its update and DLC. File names mix them.
    void ftpPage::groupByGame(std::vector<inst::ftp::Entry>& found) {
        struct Keyed { std::string game; int kind; inst::ftp::Entry entry; };
        std::vector<Keyed> keyed;
        keyed.reserve(found.size());
        for (auto& entry : found) {
            const auto id = inst::ftp::IdentifyPackage(entry.name);
            inst::offline::TitleMetadata game;
            if (id.baseTitleId == 0 || !inst::offline::TryGetMetadata(id.baseTitleId, game) || game.name.empty()) game.name = ftpInstStuff::packageTitle(entry.name);
            for (char& c : game.name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            const int kind = id.kind == inst::ftp::PackageKind::Update ? 1 : id.kind == inst::ftp::PackageKind::Dlc ? 2 : 0;
            keyed.push_back({std::move(game.name), kind, std::move(entry)});
        }
        std::stable_sort(keyed.begin(), keyed.end(), [](const Keyed& a, const Keyed& b) { return a.game != b.game ? a.game < b.game : a.kind < b.kind; });
        for (std::size_t i = 0; i < found.size(); i++) found[i] = std::move(keyed[i].entry);
    }

    void ftpPage::showSearch(const std::string& query, const std::string& selectName) {
        this->newList = NewList::None;
        this->searchQuery = query;
        if (this->showsPackages()) {
            this->listPackages(query, selectName);
            return;
        }
        // Names of search results are relative to the root.
        if (this->usingLibrary) {
            this->currentPath = this->library.root;
            this->entries = inst::ftp::SearchLibrary(this->library, query, ftpInstStuff::packageTitle, kMaxSearchResults, this->searchTotal);
            groupByGame(this->entries);
            this->drawBrowser(selectName);
            return;
        }
        // Without a complete list: what was on screen, and what has been scanned.
        inst::ftp::Library folders;
        inst::ftp::Library files;
        files.files = this->partial.files;
        std::unordered_set<std::string> known;
        for (const auto& file : files.files) known.insert(file.path);
        for (const auto& entry : this->searchReturnEntries) {
            const std::string path = inst::ftp::JoinPath(this->searchReturnPath, entry.name);
            if (!entry.isDirectory && known.count(path) == 0) files.files.push_back({path, entry.hasSize, entry.size, entry.modified});
            // Other folders cannot be opened during an installation.
            else if (entry.isDirectory && !this->queueAddMode) folders.files.push_back({path, false, 0, ""});
        }
        std::size_t fileTotal = 0;
        this->currentPath = "/";
        this->entries = inst::ftp::SearchLibrary(folders, query, ftpInstStuff::packageTitle, kMaxSearchResults, this->searchTotal);
        for (auto& entry : this->entries) entry.isDirectory = true;
        auto found = inst::ftp::SearchLibrary(files, query, ftpInstStuff::packageTitle, kMaxSearchResults, fileTotal);
        groupByGame(found);
        this->entries.insert(this->entries.end(), found.begin(), found.end());
        this->searchTotal += fileTotal;
        this->drawBrowser(selectName);
    }

    void ftpPage::findPackages() {
        if (!this->usingLibrary || this->packagesOf == this->library.syncedAt) return;
        this->packagesOf = this->library.syncedAt;
        this->packages.clear();
        for (auto& package : inst::ftp::FindLocalizations(this->library)) {
            const std::string path = package.path;
            this->packages.emplace(path, std::move(package));
        }
    }

    const inst::ftp::LocalizationPackage* ftpPage::packageAt(const std::string& path) const {
        if (!this->showsPackages()) return nullptr;
        const auto found = this->packages.find(path);
        return found != this->packages.end() ? &found->second : nullptr;
    }

    bool ftpPage::isForConsole(const inst::ftp::LocalizationPackage& package) const {
        return std::any_of(package.games.begin(), package.games.end(), [this](std::uint64_t game) { return this->installed.count(game) != 0; });
    }

    // Translations of the games on the console come first.
    void ftpPage::listPackages(const std::string& query, const std::string& selectName) {
        if (this->countsStale) this->refreshCounts();
        inst::ftp::Library names;
        for (const auto& [path, package] : this->packages) names.files.push_back({path, false, 0, ""});
        // By folder name or by the title of the game.
        const auto titleOfPackage = [this](const std::string& path) {
            const auto found = this->packages.find(path);
            inst::offline::TitleMetadata game;
            if (found == this->packages.end() || found->second.games.empty() || !inst::offline::TryGetMetadata(found->second.games.front(), game)) return inst::ftp::BaseName(path);
            return game.name;
        };
        this->currentPath = this->usingLibrary ? this->library.root : "/";
        names.root = this->currentPath;
        if (query.empty()) {
            const std::size_t start = this->currentPath == "/" ? 1 : this->currentPath.size() + 1;
            this->entries.clear();
            for (const auto& file : names.files) {
                inst::ftp::Entry entry;
                entry.name = file.path.substr(std::min(start, file.path.size()));
                this->entries.push_back(std::move(entry));
            }
            this->searchTotal = this->entries.size();
        } else this->entries = inst::ftp::SearchLibrary(names, query, titleOfPackage, kMaxSearchResults, this->searchTotal);
        struct Keyed { int group; std::string name; inst::ftp::Entry entry; };
        std::vector<Keyed> sorted;
        for (auto& entry : this->entries) {
            const auto found = this->packages.find(inst::ftp::JoinPath(this->currentPath, entry.name));
            std::string name = inst::ftp::BaseName(entry.name);
            for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            sorted.push_back({found != this->packages.end() && this->isForConsole(found->second) ? 0 : 1, std::move(name), std::move(entry)});
        }
        std::sort(sorted.begin(), sorted.end(), [](const Keyed& a, const Keyed& b) { return a.group != b.group ? a.group < b.group : a.name < b.name; });
        for (std::size_t i = 0; i < sorted.size(); i++) this->entries[i] = std::move(sorted[i].entry);
        this->drawBrowser(selectName);
    }

    void ftpPage::openPackage(const std::string& path) {
        if (this->packages.count(path) == 0) return;
        this->startOperation(Task::Package, this->profile, path, Tr("Reading {0}...", {inst::ftp::Displayable(inst::ftp::BaseName(path))}));
    }

    void ftpPage::finishPackage(Operation& finished) {
        const auto found = this->packages.find(finished.path);
        if (found == this->packages.end()) return;
        // Copied: a scan may replace the list while the page is open.
        localInst::Job job;
        job.package = found->second;
        job.plan = inst::ftp::PlanLocalization(finished.path, finished.files);
        const auto answer = localizationPage::Ask(job.package, job.plan, PlayablePackages(), finished.texts);
        if (answer.action == localizationPage::Answer::Action::None) return;
        const bool resumeScan = this->scan && !this->scan->done;
        const bool resumeManual = this->scanManual;
        if (resumeScan) this->stopScan();
        if (answer.action == localizationPage::Answer::Action::Remove) {
            if (const auto* installedPackage = localInst::Store().Find(finished.path)) localInst::Remove(*installedPackage);
        } else {
            job.replace = answer.replace;
            job.downgradeGame = answer.downgradeGame;
            job.downgradeVersion = answer.downgradeVersion;
            std::vector<inst::ftp::QueuedFile> queued;
            for (const auto& file : answer.packages) queued.push_back({file, inst::config::ftpInstallToNand, false, true, true});
            const bool ready = queued.empty() || ftpInstStuff::installFromFtp(this->profile, queued, {}, !job.plan.files.empty()).size() == queued.size();
            if (!ready) ShowMessage(Tr("The translation was not installed"), Tr("The NSP file it needs has to be installed first."));
            else if (!job.plan.files.empty()) localInst::Install(this->profile, job);
        }
        this->markCountsStale();
        this->refreshSearch(inst::ftp::BaseName(finished.path));
        if (resumeScan) this->startScan(resumeManual);
    }

    void ftpPage::leaveSearch() {
        if (this->searchReturnList != NewList::None) this->showNewList(this->searchReturnList, this->lastFocus[this->searchReturnList]);
        else this->openFiles();
    }

    void ftpPage::setPanelVisible(bool visible) {
        this->detailShown = visible;
        this->coverImage->SetVisible(visible);
        this->detailText->SetVisible(visible);
    }

    // Runs once per frame. Waits until the focus rests, so that scrolling does
    // not read a cover from the SD card for every row.
    void ftpPage::updatePanel() {
        const inst::ftp::Entry* entry = this->view == View::Browser && !this->operation
            ? this->entryAt(this->focusedIndex()) : nullptr;
        const std::string path = entry != nullptr && !entry->isDirectory ? inst::ftp::JoinPath(this->currentPath, entry->name) : "";
        const auto now = std::chrono::steady_clock::now();
        if (path != this->detailPath) {
            this->detailPath = path;
            this->detailSince = now;
            this->setPanelVisible(false);
            if (!this->showsGrid()) return;
        }
        if (this->showsGrid()) {
            if (path.empty() || this->detailShown) return;
            this->detailShown = true;
            this->gridTitle->SetText(inst::ftp::FitRow(this->showTitles ? this->titleOf(path) : inst::ftp::BaseName(path),
                entry->hasSize ? "  [" + inst::ftp::FormatSize(entry->size) + "]" : "", 82));
            return;
        }
        if (path.empty() || this->detailShown || now - this->detailSince < std::chrono::milliseconds(120)) return;

        const auto id = inst::ftp::IdentifyPackage(path);
        std::vector<std::uint8_t> data;
        bool loaded = false;
        if (id.baseTitleId != 0 && inst::offline::TryGetIconData(id.baseTitleId, data) && !data.empty()) {
            this->coverImage->SetJpegImage(data.data(), static_cast<s32>(data.size()));
            loaded = this->coverImage->IsImageValid();
        } else if (const auto* package = this->packageAt(path)) {
            for (const auto game : package->games) {
                if (loaded || !inst::offline::TryGetIconData(game, data) || data.empty()) continue;
                this->coverImage->SetJpegImage(data.data(), static_cast<s32>(data.size()));
                loaded = this->coverImage->IsImageValid();
            }
        }
        if (!loaded) this->coverImage->SetImage(inst::theme::Asset("romfs:/images/icons/title-placeholder.png"));
        // Loading resets the dimensions to those of the picture.
        this->coverImage->SetWidth(256);
        this->coverImage->SetHeight(256);

        const std::string title = ftpInstStuff::packageTitle(path);
        const std::string name = inst::ftp::BaseName(path);
        std::string text = title != name ? inst::ftp::WrapColumns(inst::ftp::Displayable(title), 24, 3) + "\n" : "";
        text += inst::ftp::WrapColumns(inst::ftp::Displayable(name), 24, 4);
        if (entry->hasSize) text += "\n" + Tr("Size: {0}", {inst::ftp::FormatSize(entry->size)});
        if (this->inSearch()) text += "\n" + inst::ftp::WrapColumns(Tr("Folder: {0}", {inst::ftp::Displayable(inst::ftp::ParentPath(path))}), 24, 2);
        this->detailText->SetText(text);
        this->setPanelVisible(true);
    }

    void ftpPage::runOperation(Operation& op) {
        try {
            if (op.task == Task::TestFile)
                op.status = inst::ftp::TestRandomAccess(op.profile, op.path, op.fileSize, op.report, op.cancel);
            else if (op.task == Task::Package) {
                op.status = inst::ftp::ListAllFiles(op.profile, op.path, op.files, op.cancel);
                if (!op.status.ok) return;
                const auto plan = inst::ftp::PlanLocalization(op.path, op.files);
                for (std::size_t i = 0; i < plan.texts.size() && i < 4 && !op.cancel; i++) {
                    const auto& file = plan.texts[i];
                    std::vector<std::uint8_t> data;
                    const auto size = static_cast<std::size_t>(std::min<std::uint64_t>(file.size, 16 * 1024));
                    const bool read = inst::ftp::ReadRange(op.profile, file.path, 0, size, data, op.cancel).ok;
                    std::string name = inst::ftp::BaseName(file.path);
                    op.texts.push_back(name.substr(0, name.rfind('.')) + "\n\n" + (!read ? Tr("This file could not be read.") : inst::ftp::DecodeText(data) + (size < file.size ? "\n..." : "")));
                }
            }
            else if (op.task == Task::Sync)
                op.status = inst::ftp::SyncLibrary(op.profile, op.library, op.unreadableFolders, op.progress, op.cancel, &op.previous, *op.cache);
            else
                op.status = inst::ftp::ListDirectory(op.profile, op.path, op.entries, op.cancel);
        } catch (const std::exception& e) {
            op.status = {false, false, e.what()};
        } catch (...) {
            op.status = {false, false, "Unexpected error."};
        }
        op.done.store(true, std::memory_order_release);
    }

    // Quiet unless the user asked for it: the NAS may simply be off.
    void ftpPage::startScan(bool manual) {
        if (this->scan) return;
        if (inst::util::getIPAddress() == "1.0.0.127") {
            if (manual) ShowMessage("main.net.title"_lang, "main.net.desc"_lang);
            return;
        }
        auto next = std::make_unique<Operation>();
        next->task = Task::Sync;
        next->profile = this->profile;
        if (this->usingLibrary) {
            // The user expects every folder to be read again.
            if (!manual) next->previous = this->library;
            this->cache = std::make_shared<inst::ftp::ScanCache>();
        } else {
            next->previous = this->unfinished;
            this->cache->resuming = !this->unfinished.folders.empty();
        }
        next->cache = this->cache;
        Operation* op = next.get();
        try {
            op->worker = std::thread([op] { runOperation(*op); });
        } catch (const std::exception&) {
            if (manual) ShowMessage("FTP", Tr("The network task could not be started."));
            return;
        }
        this->scan = std::move(next);
        this->scanManual = manual;
        this->partialSavedAt = std::chrono::steady_clock::now();
        this->scanFailed = false;
        this->scanStarted = true;
    }

    void ftpPage::stopScan() {
        if (!this->scan) return;
        this->scan->cancel = true;
        if (this->scan->worker.joinable()) this->scan->worker.join();
        this->keepPartial();
        // It may have ended in the meantime.
        if (!this->scan->status.ok) this->keepUnfinished(*this->scan);
        this->scan.reset();
    }

    // What was found on another server or folder is of no use.
    void ftpPage::forgetScan() {
        this->stopScan();
        this->partial = {};
        this->unfinished = {};
        this->partialSavedFiles = this->partialSavedFolders = 0;
        this->cache = std::make_shared<inst::ftp::ScanCache>();
        this->scanFailed = false;
        this->scanStarted = false;
    }

    void ftpPage::keepPartial() {
        if (this->usingLibrary || !this->scan) return;
        auto found = this->scan->progress.Found();
        // A scan that was started again has not caught up yet.
        if (found.size() < this->partial.files.size()) return;
        std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
        this->partial.root = inst::ftp::NormalizePath(this->scan->profile.path);
        this->partial.files = std::move(found);
    }

    // A long first scan continues where it stopped, also after the app was closed.
    void ftpPage::keepUnfinished(Operation& ended) {
        if (this->usingLibrary) return;
        if (ended.library.folders.size() > this->unfinished.folders.size()) this->unfinished = std::move(ended.library);
        this->savePartial();
    }

    // The app can be closed at any time, so this also runs during a scan. The
    // files known before may be more than those read again so far.
    void ftpPage::savePartial() {
        this->partialSavedAt = std::chrono::steady_clock::now();
        if (this->partial.files.size() == this->partialSavedFiles && this->unfinished.folders.size() == this->partialSavedFolders) return;
        inst::ftp::Library saved = this->unfinished;
        if (saved.host.empty()) {
            saved.host = this->profile.host;
            saved.port = this->profile.port;
            saved.username = this->profile.username;
            saved.root = inst::ftp::NormalizePath(this->profile.path);
        }
        std::unordered_set<std::string> known;
        for (const auto& file : saved.files) known.insert(file.path);
        for (const auto& file : this->partial.files)
            if (known.insert(file.path).second) saved.files.push_back(file);
        if (saved.files.empty()) return;
        std::sort(saved.files.begin(), saved.files.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
        if (!inst::ftp::SaveLibrary(saved, inst::ftp::UnfinishedLibraryPath())) return;
        this->partialSavedFiles = this->partial.files.size();
        this->partialSavedFolders = this->unfinished.folders.size();
    }

    // Runs once per frame while this page is shown.
    void ftpPage::pollScan() {

        if (this->handlingInput || this->operation || this->view != View::Browser) return;
        if (this->scan && this->scan->done.load(std::memory_order_acquire)) {
            this->scan->worker.join();
            this->keepPartial();
            const std::unique_ptr<Operation> finished = std::move(this->scan);
            this->finishSync(*finished);
            return;
        }
        if (this->scan && !this->usingLibrary && std::chrono::steady_clock::now() - this->partialSavedAt > std::chrono::seconds(60)) {
            this->keepPartial();
            this->savePartial();
            this->markCountsStale();
        }
        // Without Wi-Fi at the start, or after using another source.
        if (!this->scan && !this->scanStarted && !this->queueAddMode && this->browserLoaded &&
            std::chrono::steady_clock::now() - this->scanTriedAt > std::chrono::seconds(10)) {
            this->scanTriedAt = std::chrono::steady_clock::now();
            this->startScan(false);
        }
        if (this->countsStale && ++this->countsDelay > 3) this->refreshCounts();
        this->setHeading(this->browserHeading());
    }

    void ftpPage::askScan() {
        if (!this->scan) {
            this->startScan(true);
            return;
        }
        const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - this->scan->startedAt).count();
        const int answer = mainApp->CreateShowDialog(Tr("FTP scan"), Tr("Running for: {0} s\nMethod: {1}\nRetry: {2}\nFolders read: {3}\nFiles found: {4}\n\nYou can browse and search meanwhile.",
            {std::to_string(seconds), this->scan->progress.atOnce ? Tr("all folders at once") : Tr("folder by folder"), std::to_string(this->scan->progress.retry),
            std::to_string(this->scan->progress.folders), std::to_string(this->scan->progress.files)}),
            {Tr("Continue"), Tr("Stop scan")}, true);
        if (answer == 1) this->stopScan();
    }

    // The folder itself, or its nearest parent that still has files.
    std::string ftpPage::nearestFolder(std::string path) const {
        while (path != this->library.root && inst::ftp::ListLibraryFolder(this->library, path).empty()) {
            const std::string parent = inst::ftp::ParentPath(path);
            path = parent == path ? this->library.root : parent;
        }
        const std::string prefix = this->library.root == "/" ? "/" : this->library.root + "/";
        if (path != this->library.root && path.compare(0, prefix.size(), prefix) != 0) path = this->library.root;
        return path;
    }

    void ftpPage::startOperation(Task task, const inst::ftp::Profile& target, const std::string& path,
        const std::string& heading, std::uint64_t fileSize, const std::string& selectName) {
        if (this->operation) return;
        if (inst::util::getIPAddress() == "1.0.0.127") {
            ShowMessage("main.net.title"_lang, "main.net.desc"_lang);
            // Only when nothing is on screen: the form may hold unsaved edits.
            if (!this->browserLoaded && this->menu->GetItems().empty()) this->showForm();
            return;
        }
        auto next = std::make_unique<Operation>();
        next->task = task;
        next->profile = target;
        next->path = path;
        next->fileSize = fileSize;
        next->selectName = selectName;
        Operation* op = next.get();
        try {
            op->worker = std::thread([op] { runOperation(*op); });
        } catch (const std::exception&) {
            ShowMessage("FTP", Tr("The network task could not be started."));
            if (!this->browserLoaded && this->menu->GetItems().empty()) this->showForm();
            return;
        }
        this->operation = std::move(next);
        this->menu->SetVisible(false);
        this->grid->SetVisible(false);
        this->gridTitle->SetVisible(false);
        this->emptyText->SetVisible(false);
        this->setHeading(heading);
        this->setHints(BusyHints());
    }

    // Runs once per frame while this page is shown.
    void ftpPage::pollOperation() {
        this->pollScan();
        this->updatePanel();
        if (!this->operation || !this->operation->done.load(std::memory_order_acquire)) return;
        // Detach first: dialogs below render frames and re-enter this function.
        const std::unique_ptr<Operation> finished = std::move(this->operation);
        finished->worker.join();
        this->menu->SetVisible(true);

        if (finished->task == Task::Browse) {
            this->finishBrowse(*finished);
            return;
        }

        const int selected = this->menu->GetSelectedIndex();
        if (this->view == View::Form) {
            this->drawForm(selected);
        } else {
            this->drawBrowser(inst::ftp::BaseName(finished->path));
        }
        if (finished->status.canceled) return;
        if (!finished->status.ok) {
            ShowMessage(finished->task == Task::TestFile ? Tr("Partial read failed") : Tr("Connection failed"), WrapText(Tr(finished->status.error)));
            return;
        }
        if (finished->task == Task::Package) {
            this->finishPackage(*finished);
            return;
        }
        if (finished->task == Task::TestConnection) {
            std::size_t folders = 0;
            std::size_t files = 0;
            for (const auto& entry : finished->entries) {
                if (inst::ftp::IsHiddenName(entry.name)) continue;
                if (entry.isDirectory) folders++;
                else if (inst::ftp::IsInstallableName(entry.name)) files++;
            }
            ShowMessage(Tr("Connection successful"), Tr("Folder: {0}\nSubfolders: {1}\nNSP/NSZ/XCI/XCZ files: {2}", {inst::ftp::Ellipsize(finished->path, 60), std::to_string(folders), std::to_string(files)}));
            return;
        }
        ShowMessage(Tr("Partial read successful"),
            Tr("The server can send any part of this file.\nLast position tested: {0}\nFile header: {1}", {inst::ftp::FormatSize(finished->report.testedOffset),
            finished->report.containerRecognized ? Tr("recognized") : Tr("not recognized, the file may be damaged")}));
    }

    void ftpPage::finishBrowse(Operation& finished) {
        if (finished.status.ok) {
            this->cache->Put(inst::ftp::NormalizePath(finished.path), finished.entries);
            this->showLiveFolder(finished.path, std::move(finished.entries), finished.selectName);
            return;
        }
        // The server may allow fewer connections. Browsing goes first; the scan
        // continues once the folder is on screen.
        if (!finished.status.canceled && !finished.status.accessDenied && this->scan && !this->scan->done) {
            this->stopScan();
            this->scanStarted = false;
            this->startOperation(Task::Browse, finished.profile, finished.path, Tr("Loading {0}...", {finished.path}), 0, finished.selectName);
            return;
        }
        // Keep the folder that is already on screen; without one, fix the settings.
        if (this->browserLoaded) this->drawBrowser(inst::ftp::BaseName(finished.path));
        else this->showForm();
        if (!finished.status.canceled)
            ShowMessage(Tr("FTP error"), WrapText(Tr(finished.status.error)));
    }

    void ftpPage::showLiveFolder(const std::string& path, std::vector<inst::ftp::Entry> listed, const std::string& selectName) {
        listed.erase(std::remove_if(listed.begin(), listed.end(), [](const inst::ftp::Entry& entry) {
            return inst::ftp::IsHiddenName(entry.name) || (!entry.isDirectory && !inst::ftp::IsInstallableName(entry.name));
        }), listed.end());
        inst::ftp::SortEntries(listed);
        this->clearSearch();
        this->currentPath = path;
        this->entries = std::move(listed);
        this->browserLoaded = true;
        this->drawBrowser(selectName);
        this->markCountsStale();
        if (!this->scanStarted) this->startScan(false);
    }

    void ftpPage::finishSync(Operation& finished) {
        const bool manual = this->scanManual;
        // An empty result that nobody asked for is more likely a missing volume.
        const bool suspicious = !manual && finished.library.files.empty() && this->usingLibrary && !this->library.files.empty();
        if (!finished.status.ok || suspicious) {
            this->scanFailed = true;
            if (!finished.status.ok) this->keepUnfinished(finished);
            if (manual && !finished.status.canceled)
                ShowMessage(Tr("Scan failed"), WrapText(Tr(finished.status.error)) +
                    "\n\n" + Tr("Folder: {0}", {inst::ftp::Ellipsize(finished.progress.Folder(), 58)}) +
                    "\n" + Tr("Folders read before: {0}", {std::to_string(finished.progress.folders)}) +
                    (finished.status.detail.empty() ? "" : "\n" + WrapText(inst::ftp::Ellipsize(finished.status.detail, 200))) +
                    (this->usingLibrary ? "\n\n" + Tr("The previous list was kept.") : ""));
            return;
        }
        const bool firstSync = !this->usingLibrary;
        const inst::ftp::Entry* found = this->entryAt(this->focusedIndex());
        const std::string focused = found != nullptr ? found->name : "";
        const auto changes = inst::ftp::CompareLibraries(this->library, finished.library);
        this->library = std::move(finished.library);
        this->usingLibrary = true;
        this->partial = {};
        this->unfinished = {};
        this->cache = std::make_shared<inst::ftp::ScanCache>();
        std::error_code ignored;
        std::filesystem::remove(inst::ftp::UnfinishedLibraryPath(), ignored);
        const bool saved = inst::ftp::SaveLibrary(this->library);
        // Files selected while browsing live may be outside the start folder.
        if (!firstSync) this->selectedFiles.erase(std::remove_if(this->selectedFiles.begin(), this->selectedFiles.end(), [&](const auto& selected) {
            return std::none_of(this->library.files.begin(), this->library.files.end(), [&](const auto& file) { return file.path == selected.path; });
        }), this->selectedFiles.end());

        this->markCountsStale();
        // Keep the place on screen; do not even redraw when nothing has changed.
        if (firstSync || changes.added + changes.removed + changes.changed > 0) {
            if (!this->inSearch()) {
                this->openFolder(this->nearestFolder(this->currentPath), focused);
            } else {
                this->searchReturnPath = this->nearestFolder(this->searchReturnPath);
                this->refreshSearch(firstSync ? inst::ftp::BaseName(focused) : focused);
            }
        }
        if (!manual) return;

        std::string text = Tr("Files in the list: {0}", {std::to_string(this->library.files.size())});
        if (!firstSync)
            text += "\n" + Tr("New: {0}\nRemoved: {1}\nChanged: {2}", {std::to_string(changes.added), std::to_string(changes.removed), std::to_string(changes.changed)});
        if (finished.unreadableFolders > 0)
            text += "\n" + Tr("Folders without access, skipped: {0}", {std::to_string(finished.unreadableFolders)});
        if (!saved)
            text += "\n\n" + Tr("The list could not be saved to the SD card.\nIt will be lost when the app closes.");
        ShowMessage(Tr("Scan complete"), text);
    }

    void ftpPage::onInput(u64 Down, u64 Up, u64 Held, pu::ui::Touch Pos) {
        (void)Up;
        // Nested when files are added to the queue of a running installation.
        struct Scope {
            bool& flag;
            const bool before;
            explicit Scope(bool& value) : flag(value), before(value) { flag = true; }
            ~Scope() { flag = before; }
        } scope(this->handlingInput);
        int bottomTapX = 0;
        if (DetectBottomHintTap(Pos, this->bottomHintTouch, 668, 52, bottomTapX))
            Down |= FindBottomHintButton(this->bottomHintSegments, bottomTapX);
        inst::util::playNavigationClickIfNeeded(Down);

        if (this->operation) {
            this->touchTapActive = false;
            if ((Down & HidNpadButton_B) && !this->operation->cancel.exchange(true))
                this->setHeading(Tr("Canceling..."));
            return;
        }

        // Not while the app fades in: whatever opens then stays dark.
        if (!this->queueOffered && mainApp->IsShown() && !this->queueAddMode && this->view == View::Browser && this->browserLoaded) {
            this->queueOffered = true;
            if (!this->savedQueue().empty()) {
                this->offerQueue();
                return;
            }
        }

        // A tap focuses, and a tap on what is focused opens it. Holding selects.
        bool tap = false;
        const auto now = std::chrono::steady_clock::now();
        if (!Pos.IsEmpty()) {
            if (!this->touchTapActive) {
                this->touchTapActive = true;
                this->touchTapSince = now;
                this->touchTapFocus = this->focusedIndex(); // The list has not seen this touch yet.
                this->touchTapMoved = Pos.Y < kListY || (this->showsGrid() ? Pos.X >= kSideWidth && this->grid->TileAt(Pos.X, Pos.Y) < 0 :
                    Pos.Y >= kListY + 500 || (Pos.X >= (this->view == View::Browser ? kSideWidth : 0) && // Below the last row.
                        this->menu->GetVisibleTopIndex() + (Pos.Y - kListY) / 50 >= static_cast<s32>(this->menu->GetItems().size())) || (this->view == View::Browser && Pos.X >= kSideWidth + kListWidth));
                // This touch only stops the list.
                if (this->showsGrid() ? this->grid->IsScrollingFast() : this->menu->IsScrollingFast()) this->touchTapMoved = true;
                if (this->sideActive && Pos.X >= kSideWidth) this->focusSide(false);
                this->touchTapStartX = Pos.X;
                this->touchTapStartY = Pos.Y;
            } else if (std::max(std::abs(Pos.X - this->touchTapStartX), std::abs(Pos.Y - this->touchTapStartY)) > inst::util::DragScroll::kTapDistance) {
                this->touchTapMoved = true;
            } else if (!this->touchTapMoved && this->view == View::Browser && this->touchTapStartX >= kSideWidth &&
                now - this->touchTapSince > std::chrono::milliseconds(500)) {
                this->touchTapMoved = true; // Letting go does nothing more.
                if (this->showsGrid()) this->grid->position.Select(this->grid->TileAt(this->touchTapStartX, this->touchTapStartY));
                this->toggleFocused();
            }
        } else if (this->touchTapActive) {
            this->touchTapActive = false;
            const bool onSide = this->view == View::Browser && this->touchTapStartX < kSideWidth;
            if (onSide) {
                const int index = this->side->GetSelectedIndex();
                if (this->touchTapMoved || this->touchTapStartY >= kSideY + SideCount * kSideRowHeight) this->syncSide();
                else this->openSide(index);
                return;
            }
            if (!this->touchTapMoved) {
                if (this->showsGrid()) this->grid->position.Select(this->grid->TileAt(this->touchTapStartX, this->touchTapStartY));
                tap = this->focusedIndex() == this->touchTapFocus;
            }
        }

        if (this->view == View::Browser && this->sideActive) {
            if (Down & (HidNpadButton_A | HidNpadButton_AnyRight)) this->openSide(this->side->GetSelectedIndex());
            else if (Down & HidNpadButton_B) this->focusSide(false);
            return;
        }
        if (this->showsGrid()) {
            const u64 again = this->gridRepeat.Update(Down, Held, std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count());
            if (this->moveInGrid(Down) || this->moveInGrid(again, true)) return;
        }
        if (this->view == View::Browser && (Down & HidNpadButton_AnyLeft)) {
            this->focusSide(true);
            return;
        }
        if (this->view == View::Actions && (Down & (HidNpadButton_B | HidNpadButton_X))) {
            this->drawBrowser(this->actionsReturnName);
            return;
        }
        if ((Down & (HidNpadButton_ZL | HidNpadButton_ZR)) && this->view == View::Browser) {
            if (this->showsGrid()) this->grid->position.MovePage((Down & HidNpadButton_ZR) ? 1 : -1);
            else this->menu->MovePage((Down & HidNpadButton_ZR) ? 1 : -1);
            return;
        }
        if ((Down & HidNpadButton_Minus) && this->view == View::Browser && this->inSearch()) {
            this->toggleGrid();
            return;
        }
        if (Down & HidNpadButton_B) {
            if (this->view == View::Form && this->browserLoaded) this->drawBrowser("");
            else if (this->view == View::Browser) this->goBack();
            else mainApp->LoadLayout(mainApp->mainPage);
            return;
        }
        if (Down & HidNpadButton_Y) {
            if (this->view == View::Form) this->clearField(this->menu->GetSelectedIndex());
            else if (this->view == View::Browser) this->toggleFocused();
            return;
        }
        if ((Down & HidNpadButton_X) && this->view == View::Browser) {
            this->showActions();
            return;
        }
        if ((Down & HidNpadButton_Plus) && this->view == View::Browser) {
            this->startSearch();
            return;
        }
        if ((Down & HidNpadButton_A) || tap)
            this->activate(this->focusedIndex());
    }
}
