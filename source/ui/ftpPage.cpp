#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <unordered_set>
#include "ftpInstall.hpp"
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

    namespace {
        enum FormRow { RowHost, RowPort, RowUser, RowPassword, RowPath, RowSecurity, RowTest, RowConnect };

        const char* kFormHints = "\uE0E0 Edit/Select    \uE0E3 Clear field    \uE0E1 Back";
        const char* kBrowserHints = "\uE0E0 Open/Select    \uE0EF Install    \uE0F0 Options    \uE0E7 Search    \uE0E6 New    \uE0E3 Rescan    \uE0E2 Connection    \uE0E1 Back";
        const char* kQueueHints = "\uE0E0 Open/Select    \uE0EF Add to queue    \uE0F0 Options    \uE0E7 Search    \uE0E6 New    \uE0E1 Queue";
        const char* kBusyHints = "\uE0E1 Cancel";

        constexpr std::size_t kMaxSearchResults = 500;
        constexpr int kListWidth = 900; // The rest of the screen describes the focused file.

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
                if (column > 0 && column + 1 + length > width) {
                    wrapped += "\n";
                    column = 0;
                } else if (column > 0) {
                    wrapped += " ";
                    column++;
                }
                wrapped += text.substr(start, length);
                column += length;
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
                return "unknown date";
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
        this->topRect = Rectangle::New(0, 0, 1280, 74, topColor);
        this->infoRect = Rectangle::New(0, 75, 1280, 60, infoColor);
        this->botRect = Rectangle::New(0, 660, 1280, 60, botColor);
        const std::string version = "v" + inst::config::appVersion + (inst::config::appGitMeta.empty() ? "" : ("\n" + inst::config::appGitMeta));
        this->titleImage = Image::New(inst::config::gayMode ? -113 : 0, -8, inst::theme::Asset("romfs:/images/logo.png"));
        this->appVersionText = TextBlock::New(inst::config::gayMode ? 367 : 480, 29, version, 22);
        this->titleImage->SetWidth(480);
        this->titleImage->SetHeight(93);
        this->appVersionText->SetColor(COLOR("#FFFFFFFF"));
        this->timeText = TextBlock::New(0, 18, "--:--", 22);
        this->timeText->SetColor(COLOR("#FFFFFFFF"));
        this->ipText = TextBlock::New(0, 26, "IP: --", 16);
        this->ipText->SetColor(COLOR("#FFFFFFFF"));
        this->sysLabelText = TextBlock::New(0, 6, "System Memory", 16);
        this->sysLabelText->SetColor(COLOR("#FFFFFFFF"));
        this->sysFreeText = TextBlock::New(0, 42, "Free --", 16);
        this->sysFreeText->SetColor(COLOR("#FFFFFFFF"));
        this->sdLabelText = TextBlock::New(0, 6, "microSD Card", 16);
        this->sdLabelText->SetColor(COLOR("#FFFFFFFF"));
        this->sdFreeText = TextBlock::New(0, 42, "Free --", 16);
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
        this->butText = TextBlock::New(10, 678, kFormHints, 20);
        this->butText->SetColor(COLOR("#FFFFFFFF"));
        this->menu = inst::theme::Menu::New(0, 136, 1280, COLOR("#FFFFFF00"), 50, 10);
        if (inst::config::oledMode) {
            this->menu->SetOnFocusColor(inst::theme::Color("highlight", COLOR("#FFFFFF33")));
            this->menu->SetScrollbarColor(inst::theme::Color("scrollbar", COLOR("#FFFFFF66")));
        } else {
            this->menu->SetOnFocusColor(inst::theme::Color("highlight", COLOR("#00000033")));
            this->menu->SetScrollbarColor(inst::theme::Color("scrollbar", COLOR("#17090980")));
        }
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
        this->Add(this->menu);
        this->coverImage = Image::New(962, 156, inst::theme::Asset("romfs:/images/icons/title-placeholder.png"));
        this->detailText = TextBlock::New(920, 430, "", 20);
        this->detailText->SetColor(COLOR("#FFFFFFFF"));
        this->Add(this->coverImage);
        this->Add(this->detailText);
        this->setPanelVisible(false);
        this->AddThread([this] { this->pollOperation(); });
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

    void ftpPage::start() {
        const inst::ftp::Profile previous = this->profile;
        this->profile = inst::ftp::LoadProfile();
        if (!SameProfile(previous, this->profile)) this->forgetScan();
        this->browserLoaded = false;
        this->entries.clear();
        this->selectedFiles.clear();
        this->clearSearch();
        this->menu->ClearItems();
        this->lastTapIndex = -1;
        mainApp->LoadLayout(mainApp->ftppage);
        if (this->profile.host.empty()) {
            this->showForm();
            return;
        }
        this->openProfile();
    }

    // The saved list needs no network, so it opens at once and with the NAS off.
    void ftpPage::openProfile() {
        this->usingLibrary = inst::ftp::LibraryMatches(this->library, this->profile);
        if (!this->usingLibrary) {
            inst::ftp::Library saved;
            if (inst::ftp::LoadLibrary(saved) && inst::ftp::LibraryMatches(saved, this->profile)) {
                this->library = std::move(saved);
                this->usingLibrary = true;
            }
        }
        if (this->usingLibrary) {
            this->openFolder(this->library.root);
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
        this->startOperation(Task::Browse, this->profile, this->profile.path, "Connecting to " + this->profile.host + "...");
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
            this->startOperation(Task::Browse, this->profile, path, "Loading " + path + "...", 0, selectName);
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
        this->setHeading("FTP connection");
        this->setHints(kFormHints);
        this->setPanelVisible(false);
        this->menu->SetWidth(1280);
        this->rowTemplates.clear(); // The theme may have changed.
        this->menu->ClearItems();
        const auto& d = this->draft;
        this->addRow("Server: " + (d.host.empty() ? "Not set" : inst::ftp::Ellipsize(d.host, 60)), "settings.png");
        this->addRow("Port: " + std::to_string(d.port), "settings.png");
        this->addRow("Username: " + (d.username.empty() ? "Anonymous" : inst::ftp::Ellipsize(d.username, 60)), "settings.png");
        this->addRow(std::string("Password: ") + (d.password.empty() ? "Not set" : "Set"), "settings.png");
        this->addRow("Start folder: " + inst::ftp::Ellipsize(d.path, 60), "folder.png");
        this->addRow(std::string("Security: ") + (d.useTls ? "FTPS (encrypted, certificate not verified)" : "FTP (not encrypted, home network only)"), "settings.png");
        this->addRow("Test connection", "lan-connection-waiting.png");
        this->addRow("Save and connect", "cloud-download.png");
        this->menu->SetSelectedIndex(selectedIndex);
    }

    std::string ftpPage::browserHeading() const {
        std::string state;
        if (this->usingLibrary)
            state = std::to_string(this->library.files.size()) + " files, " + (this->scan ? "updating" :
                (this->scanFailed ? "not updated since " : "updated ") + FormatDate(this->library.syncedAt));
        else if (this->scan)
            state = "scanning, " + std::to_string(std::max<std::size_t>(this->scan->progress.files, this->partial.files.size())) + " files so far";
        else
            state = this->scanFailed ? "scan failed" : "not scanned";
        const std::string selection = this->selectedFiles.empty() ? "" : ", " + std::to_string(this->selectedFiles.size()) + " selected";
        if (!this->inSearch())
            return inst::ftp::Ellipsize(this->currentPath, 40) + "  (" + state + (this->entries.empty() ? ", empty" : "") + selection + ")";
        const std::string name = this->newList == NewList::Games ? "New games" : this->newList == NewList::Updates ? "New updates" :
            this->newList == NewList::Dlc ? "New DLC" : "Search: " + inst::ftp::Ellipsize(this->searchQuery, 24);
        return name + "  (" + std::to_string(this->searchTotal) + " found" +
            (this->searchTotal > this->entries.size() ? ", first " + std::to_string(this->entries.size()) + " shown" : "") + selection +
            (this->usingLibrary ? "" : "; " + state) + ")";
    }

    void ftpPage::drawBrowser(const std::string& selectName) {
        this->view = View::Browser;
        this->setHeading(this->browserHeading());
        this->setHints(this->queueAddMode ? kQueueHints : kBrowserHints);
        this->menu->SetWidth(kListWidth);
        this->detailPath.clear();
        this->setPanelVisible(false);
        this->rowTemplates.clear();
        this->menu->ClearItems();
        const bool hasParent = this->currentPath != this->topPath();
        if (hasParent) this->addRow("..", "folder-upload.png");
        int selected = 0;
        for (std::size_t i = 0; i < this->entries.size(); i++) {
            const auto& entry = this->entries[i];
            if (entry.isDirectory) {
                this->addRow(inst::ftp::FitColumns(!this->inSearch() ? entry.name : inst::ftp::BaseName(entry.name), 60), "folder.png");
            } else {
                const std::string path = inst::ftp::JoinPath(this->currentPath, entry.name);
                const bool taken = this->queueAddMode && !instPage::canEnqueueTitle(path);
                std::string text = inst::ftp::FitColumns(this->showTitles ? ftpInstStuff::packageTitle(path) : inst::ftp::BaseName(path), 48);
                if (taken) text += "  [In queue]";
                else if (entry.hasSize) text += "  [" + inst::ftp::FormatSize(entry.size) + "]";
                this->addRow(text, taken ? "title-placeholder.png" : this->isSelected(path) ? "check-box-outline.png" : "checkbox-blank-outline.png");
            }
            if (!selectName.empty() && (entry.name == selectName || inst::ftp::BaseName(entry.name) == selectName))
                selected = static_cast<int>(i) + (hasParent ? 1 : 0);
        }
        if (!this->menu->GetItems().empty()) this->menu->SetSelectedIndex(selected);
    }

    void ftpPage::editField(int index) {
        auto& d = this->draft;
        switch (index) {
            case RowHost: {
                const std::string value = inst::util::softwareKeyboard("NAS IP address or name, e.g. 192.168.1.10", d.host, 200);
                if (value.empty()) break;
                const std::string host = inst::ftp::NormalizeHost(value);
                if (host.empty()) ShowMessage("Invalid server", "Enter only the IP address or name.\nThe port has its own field.");
                else d.host = host;
                break;
            }
            case RowPort: {
                const std::string value = inst::util::numericKeyboard("FTP port (default 21)", std::to_string(d.port), 5);
                if (value.empty()) break;
                const int port = std::atoi(value.c_str());
                if (port < 1 || port > 65535) ShowMessage("Invalid port", "Enter a number from 1 to 65535.");
                else d.port = port;
                break;
            }
            case RowUser: {
                const std::string value = inst::util::softwareKeyboard("FTP username", d.username, 100);
                if (!value.empty()) d.username = value;
                break;
            }
            case RowPassword: {
                // Never put the saved password back on screen.
                const std::string value = inst::util::softwareKeyboard("FTP password", "", 100);
                if (!value.empty()) d.password = value;
                break;
            }
            case RowPath: {
                const std::string value = inst::util::softwareKeyboard("Start folder, e.g. /games", d.path, 400);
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
        ShowMessage("FTP connection", "Enter the server address first.");
        return false;
    }

    void ftpPage::openParent() {
        this->openFolder(inst::ftp::ParentPath(this->currentPath), inst::ftp::BaseName(this->currentPath));
    }

    void ftpPage::activate(int index) {
        if (index < 0 || index >= static_cast<int>(this->menu->GetItems().size())) return;
        if (this->view == View::Form) {
            if (index == RowTest) {
                if (this->validateDraft())
                    this->startOperation(Task::TestConnection, this->draft, this->draft.path, "Testing " + this->draft.host + "...");
            } else if (index == RowConnect) {
                if (!this->validateDraft()) return;
                if (!SameProfile(this->profile, this->draft)) this->forgetScan();
                this->profile = this->draft;
                this->browserLoaded = false;
                this->selectedFiles.clear();
                if (!inst::ftp::SaveProfile(this->profile))
                    ShowMessage("FTP connection", "The settings could not be saved to the SD card.\nThey will be used until the app closes.");
                this->openProfile();
            } else {
                this->editField(index);
            }
            return;
        }

        const inst::ftp::Entry* found = this->entryAt(index);
        if (found == nullptr) {
            if (index == 0 && this->currentPath != this->topPath()) this->openParent();
            return;
        }
        // Copied: opening a folder replaces the listing.
        const inst::ftp::Entry entry = *found;
        if (entry.isDirectory) {
            this->openFolder(inst::ftp::JoinPath(this->currentPath, entry.name));
            return;
        }
        if (this->queueAddMode && !instPage::canEnqueueTitle(inst::ftp::JoinPath(this->currentPath, entry.name))) return;
        this->toggleSelection(entry);
        this->drawBrowser(entry.name);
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

    void ftpPage::showOptions() {
        const inst::ftp::Entry* found = this->entryAt(this->menu->GetSelectedIndex());
        const inst::ftp::Entry entry = found != nullptr ? *found : inst::ftp::Entry{};
        const bool isFile = found != nullptr && !entry.isDirectory;
        std::string text = "Selected files: " + std::to_string(this->selectedFiles.size());
        if (isFile)
            text = WrapText(entry.name) + "\n\nSize: " + (entry.hasSize ? inst::ftp::FormatSize(entry.size) : "Unknown") + "\n" + text;

        enum class Choice { Queue, SelectAll, Clear, Test, Names };
        std::vector<Choice> choices;
        std::vector<std::string> labels;
        const auto add = [&](Choice choice, const std::string& label) { choices.push_back(choice); labels.push_back(label); };
        const auto selectable = [&](const inst::ftp::Entry& item) {
            const std::string path = inst::ftp::JoinPath(this->currentPath, item.name);
            return !item.isDirectory && !this->isSelected(path) && (!this->queueAddMode || instPage::canEnqueueTitle(path));
        };
        const auto waiting = this->queueAddMode ? 0 : this->savedQueue().size();
        if (waiting != 0) add(Choice::Queue, "Waiting files: " + std::to_string(waiting));
        if (std::any_of(this->entries.begin(), this->entries.end(), selectable))
            add(Choice::SelectAll, "Select all");
        if (!this->selectedFiles.empty()) add(Choice::Clear, "Clear selection");
        if (isFile && entry.hasSize && !this->queueAddMode) add(Choice::Test, "Test read");
        add(Choice::Names, this->showTitles ? "File names" : "Titles");
        labels.push_back("Close");
        const int answer = mainApp->CreateShowDialog(isFile ? "FTP file" : "FTP folder", text, labels, true);
        if (answer < 0 || answer >= static_cast<int>(choices.size())) return;

        if (choices[answer] == Choice::Queue) {
            this->offerQueue();
            return;
        }
        if (choices[answer] == Choice::Test) {
            this->startOperation(Task::TestFile, this->profile, inst::ftp::JoinPath(this->currentPath, entry.name), "Testing " + entry.name + "...", entry.size);
            return;
        }
        if (choices[answer] == Choice::Names) {
            this->showTitles = !this->showTitles;
        } else if (choices[answer] == Choice::Clear) {
            this->selectedFiles.clear();
        } else {
            for (const auto& item : this->entries)
                if (selectable(item)) this->toggleSelection(item);
        }
        this->drawBrowser(entry.name);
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
        if (files.size() > 5) text += "and " + std::to_string(files.size() - 5) + " more\n";
        const int answer = mainApp->CreateShowDialog(files.size() == 1 ? "1 file is waiting to be installed" : std::to_string(files.size()) + " files are waiting to be installed",
            text, {"Install", "Later", "Clear queue"}, false);
        if (answer == 0) this->runInstall(files);
        else if (answer == 2) inst::ftp::SaveQueue({});
    }

    // Installs the selected files, or the focused one when none is selected.
    void ftpPage::startInstall() {
        const inst::ftp::Entry* found = this->entryAt(this->menu->GetSelectedIndex());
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
                ShowMessage("Add to queue", "These files are already installed or in the queue.");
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
        const inst::ftp::Entry* found = this->entryAt(this->menu->GetSelectedIndex());
        const std::string focused = found != nullptr ? found->name : "";
        const auto available = this->knownFiles();

        // Leave the network to the installation.
        const bool resumeScan = this->scan && !this->scan->done;
        const bool resumeManual = this->scanManual;
        if (resumeScan) this->stopScan();

        // What was not installed stays selected, so that it can be tried again.
        const auto installed = ftpInstStuff::installFromFtp(this->profile, files, available);
        this->selectedFiles.erase(std::remove_if(this->selectedFiles.begin(), this->selectedFiles.end(), [&](const auto& file) {
            return std::find(installed.begin(), installed.end(), file.path) != installed.end();
        }), this->selectedFiles.end());
        if (this->newList != NewList::None) this->refreshSearch(focused);
        else this->drawBrowser(focused);
        if (resumeScan) this->startScan(resumeManual);
    }

    void ftpPage::beginQueueAddMode() {
        this->queueSavedPlace = {this->currentPath, this->searchQuery, this->newList, this->searchReturnPath, this->selectedFiles, this->entries};
        this->selectedFiles.clear();
        this->queueAddMode = true;
        this->touchTapActive = false;
        this->lastTapIndex = -1;
        this->bottomHintTouch = {};
        this->drawBrowser("");
        mainApp->LoadLayout(mainApp->ftppage);
    }

    void ftpPage::endQueueAddMode() {
        if (!this->queueAddMode) return;
        this->queueAddMode = false;
        this->touchTapActive = false;
        this->lastTapIndex = -1;
        this->bottomHintTouch = {};
        const Place place = std::move(this->queueSavedPlace);
        this->selectedFiles = place.selection;
        // Folders can only be changed in the saved list; see openFolder.
        if (!place.query.empty() || place.list != NewList::None) {
            this->searchReturnPath = place.returnPath;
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
        const std::string query = inst::util::softwareKeyboard("Search by title or file name", this->searchQuery, 60);
        if (query.find_first_not_of(' ') == std::string::npos) return;
        this->enterSearch();
        this->showSearch(query);
    }

    // Remembers the folder to return to.
    void ftpPage::enterSearch() {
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
#ifdef DEV_REMOTE
        if (inst::dev::pretendInstalled != 0) installed[inst::dev::pretendInstalled] = 0;
#endif
        return inst::ftp::FindMissing(this->knownFiles(), installed, static_cast<std::int64_t>(std::time(nullptr)));
    }

    void ftpPage::askNewList() {
        this->keepPartial();
        const auto missing = this->findMissing();
        const auto label = [](const std::string& name, std::size_t count) { return name + " (" + std::to_string(count) + ")"; };
        std::string text = "Games that are not on this console, and newer updates\nand missing DLC for the games that are.";
        if (!this->usingLibrary) text += "\n\nThe server has not been scanned completely yet,\nso more may be found later.";
        const int answer = mainApp->CreateShowDialog("New on the server", text,
            {label("Games", missing.games.size()), label("Updates", missing.updates.size()), label("DLC", missing.dlc.size()), "Close"}, true);
        if (answer < 0 || answer > 2) return;
        if ((answer == 0 ? missing.games : answer == 1 ? missing.updates : missing.dlc).empty()) {
            ShowMessage("New on the server", answer == 0 ? "Every game on the server is installed." :
                answer == 1 ? "The server has no newer updates for the installed games." : "No DLC is missing for the installed games.");
            return;
        }
        this->enterSearch();
        this->showNewList(answer == 0 ? NewList::Games : answer == 1 ? NewList::Updates : NewList::Dlc);
    }

    void ftpPage::showNewList(NewList list, const std::string& selectName) {
        auto missing = this->findMissing();
        auto& files = list == NewList::Games ? missing.games : list == NewList::Updates ? missing.updates : missing.dlc;
        if (list != NewList::Games) {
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
        this->searchTotal = files.size();
        this->currentPath = this->usingLibrary ? this->library.root : "/";
        const std::size_t nameStart = this->currentPath == "/" ? 1 : this->currentPath.size() + 1;
        this->entries.clear();
        for (const auto& file : files) {
            if (this->entries.size() == kMaxSearchResults) break;
            inst::ftp::Entry entry;
            entry.name = file.path.substr(std::min(nameStart, file.path.size()));
            entry.hasSize = file.hasSize;
            entry.size = file.size;
            entry.modified = file.modified;
            this->entries.push_back(std::move(entry));
        }
        this->drawBrowser(selectName);
    }

    void ftpPage::showSearch(const std::string& query, const std::string& selectName) {
        this->newList = NewList::None;
        this->searchQuery = query;
        // Names of search results are relative to the root.
        if (this->usingLibrary) {
            this->currentPath = this->library.root;
            this->entries = inst::ftp::SearchLibrary(this->library, query, ftpInstStuff::packageTitle, kMaxSearchResults, this->searchTotal);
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
        this->entries.insert(this->entries.end(), found.begin(), found.end());
        this->searchTotal += fileTotal;
        this->drawBrowser(selectName);
    }

    void ftpPage::leaveSearch() {
        if (this->usingLibrary) {
            this->openFolder(this->searchReturnPath);
            return;
        }
        this->clearSearch();
        this->currentPath = this->searchReturnPath;
        this->entries = this->searchReturnEntries; // Kept: a queue may return to the search.
        this->drawBrowser("");
    }

    void ftpPage::setPanelVisible(bool visible) {
        this->detailShown = visible;
        this->coverImage->SetVisible(visible);
        this->detailText->SetVisible(visible);
    }

    // Runs once per frame. Waits until the focus rests, so that scrolling does
    // not read a cover from the SD card for every row.
    void ftpPage::updatePanel() {
        const inst::ftp::Entry* entry = this->view == View::Browser && !this->operation && !this->menu->GetItems().empty()
            ? this->entryAt(this->menu->GetSelectedIndex()) : nullptr;
        const std::string path = entry != nullptr && !entry->isDirectory ? inst::ftp::JoinPath(this->currentPath, entry->name) : "";
        const auto now = std::chrono::steady_clock::now();
        if (path != this->detailPath) {
            this->detailPath = path;
            this->detailSince = now;
            this->setPanelVisible(false);
            return;
        }
        if (path.empty() || this->detailShown || now - this->detailSince < std::chrono::milliseconds(120)) return;

        const auto id = inst::ftp::IdentifyPackage(path);
        std::vector<std::uint8_t> data;
        bool loaded = false;
        if (id.baseTitleId != 0 && inst::offline::TryGetIconData(id.baseTitleId, data) && !data.empty()) {
            this->coverImage->SetJpegImage(data.data(), static_cast<s32>(data.size()));
            loaded = this->coverImage->IsImageValid();
        }
        if (!loaded) this->coverImage->SetImage(inst::theme::Asset("romfs:/images/icons/title-placeholder.png"));
        // Loading resets the dimensions to those of the picture.
        this->coverImage->SetWidth(256);
        this->coverImage->SetHeight(256);

        const std::string title = ftpInstStuff::packageTitle(path);
        const std::string name = inst::ftp::BaseName(path);
        std::string text = title != name ? inst::ftp::WrapColumns(title, 30, 3) + "\n" : "";
        text += inst::ftp::WrapColumns(name, 30, 3);
        if (entry->hasSize) text += "\nSize: " + inst::ftp::FormatSize(entry->size);
        if (this->inSearch()) text += "\n" + inst::ftp::WrapColumns("Folder: " + inst::ftp::ParentPath(path), 30, 2);
        this->detailText->SetText(text);
        this->setPanelVisible(true);
    }

    void ftpPage::runOperation(Operation& op) {
        try {
            if (op.task == Task::TestFile)
                op.status = inst::ftp::TestRandomAccess(op.profile, op.path, op.fileSize, op.report, op.cancel);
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
            if (manual) ShowMessage("FTP", "The network task could not be started.");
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
        }
        this->setHeading(this->browserHeading());
    }

    void ftpPage::askScan() {
        if (!this->scan) {
            this->startScan(true);
            return;
        }
        const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - this->scan->startedAt).count();
        const int answer = mainApp->CreateShowDialog("FTP scan", "Running for: " + std::to_string(seconds) + " s\nMethod: " +
            (this->scan->progress.atOnce ? "all folders at once" : "folder by folder") + "\nRetry: " + std::to_string(this->scan->progress.retry) +
            "\nFolders read: " + std::to_string(this->scan->progress.folders) +
            "\nFiles found: " + std::to_string(this->scan->progress.files) + "\n\nYou can browse and search meanwhile.",
            {"Continue", "Stop scan"}, true);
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
            ShowMessage("FTP", "The network task could not be started.");
            if (!this->browserLoaded && this->menu->GetItems().empty()) this->showForm();
            return;
        }
        this->operation = std::move(next);
        this->menu->SetVisible(false);
        this->setHeading(heading);
        this->setHints(kBusyHints);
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
            ShowMessage(finished->task == Task::TestFile ? "Partial read failed" : "Connection failed", WrapText(finished->status.error));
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
            ShowMessage("Connection successful", "Folder: " + inst::ftp::Ellipsize(finished->path, 60) +
                "\nSubfolders: " + std::to_string(folders) + "\nNSP/NSZ/XCI/XCZ files: " + std::to_string(files));
            return;
        }
        ShowMessage("Partial read successful",
            "The server can send any part of this file.\nLast position tested: " + inst::ftp::FormatSize(finished->report.testedOffset) +
            "\nFile header: " + (finished->report.containerRecognized ? "recognized" : "not recognized, the file may be damaged"));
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
            this->startOperation(Task::Browse, finished.profile, finished.path, "Loading " + finished.path + "...", 0, finished.selectName);
            return;
        }
        // Keep the folder that is already on screen; without one, fix the settings.
        if (this->browserLoaded) this->drawBrowser(inst::ftp::BaseName(finished.path));
        else this->showForm();
        if (!finished.status.canceled)
            ShowMessage("FTP error", WrapText(finished.status.error));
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
                ShowMessage("Scan failed", WrapText(finished.status.error) +
                    "\n\nFolder: " + inst::ftp::Ellipsize(finished.progress.Folder(), 58) +
                    "\nFolders read before: " + std::to_string(finished.progress.folders) +
                    (finished.status.detail.empty() ? "" : "\n" + WrapText(inst::ftp::Ellipsize(finished.status.detail, 200))) +
                    (this->usingLibrary ? "\n\nThe previous list was kept." : ""));
            return;
        }
        const bool firstSync = !this->usingLibrary;
        const inst::ftp::Entry* found = this->menu->GetItems().empty() ? nullptr : this->entryAt(this->menu->GetSelectedIndex());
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

        // Keep the place on screen; do not even redraw when nothing has changed.
        if (firstSync || changes.added + changes.removed + changes.changed > 0) {
            this->lastTapIndex = -1;
            if (!this->inSearch()) {
                this->openFolder(this->nearestFolder(this->currentPath), focused);
            } else {
                this->searchReturnPath = this->nearestFolder(this->searchReturnPath);
                this->refreshSearch(firstSync ? inst::ftp::BaseName(focused) : focused);
            }
        }
        if (!manual) return;

        std::string text = "Files in the list: " + std::to_string(this->library.files.size());
        if (!firstSync)
            text += "\nNew: " + std::to_string(changes.added) + "\nRemoved: " + std::to_string(changes.removed) + "\nChanged: " + std::to_string(changes.changed);
        if (finished.unreadableFolders > 0)
            text += "\nFolders without access, skipped: " + std::to_string(finished.unreadableFolders);
        if (!saved)
            text += "\n\nThe list could not be saved to the SD card.\nIt will be lost when the app closes.";
        ShowMessage("Scan complete", text);
    }

    void ftpPage::onInput(u64 Down, u64 Up, u64 Held, pu::ui::Touch Pos) {
        (void)Up;
        (void)Held;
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
            this->lastTapIndex = -1;
            if ((Down & HidNpadButton_B) && !this->operation->cancel.exchange(true))
                this->setHeading("Canceling...");
            return;
        }

        if (!this->queueOffered && !this->queueAddMode && this->view == View::Browser && this->browserLoaded) {
            this->queueOffered = true;
            if (!this->savedQueue().empty()) {
                this->offerQueue();
                return;
            }
        }

        // Double tap opens a row, as in the other file browsers.
        bool doubleTap = false;
        if (!Pos.IsEmpty()) {
            if (!this->touchTapActive) {
                this->touchTapActive = true;
                this->touchTapMoved = Pos.Y < 136 || Pos.Y >= 636 || (this->view == View::Browser && Pos.X >= kListWidth);
                this->touchTapStartX = Pos.X;
                this->touchTapStartY = Pos.Y;
            } else if (std::abs(Pos.X - this->touchTapStartX) > 12 || std::abs(Pos.Y - this->touchTapStartY) > 12) {
                this->touchTapMoved = true;
            }
        } else if (this->touchTapActive) {
            this->touchTapActive = false;
            if (!this->touchTapMoved) {
                const int index = this->menu->GetSelectedIndex();
                const auto now = std::chrono::steady_clock::now();
                doubleTap = this->lastTapIndex == index && now - this->lastTapTime <= std::chrono::milliseconds(350);
                this->lastTapIndex = doubleTap ? -1 : index;
                this->lastTapTime = now;
            }
        }

        if ((Down & HidNpadButton_B) && this->view == View::Browser && this->inSearch()) {
            this->leaveSearch();
            return;
        }
        if (this->queueAddMode) {
            if (Down & HidNpadButton_B) {
                instPage::showQueue();
                return;
            }
            // The connection and the list must not change during an installation.
            Down &= ~(HidNpadButton_X | HidNpadButton_Y);
        }
        if ((Down & HidNpadButton_ZL) && this->view == View::Browser) {
            this->askNewList();
            return;
        }
        if ((Down & HidNpadButton_ZR) && this->view == View::Browser) {
            this->startSearch();
            return;
        }
        if (Down & HidNpadButton_B) {
            if (this->view == View::Form && this->browserLoaded) this->drawBrowser("");
            else if (this->view == View::Browser && this->currentPath != this->topPath() && this->currentPath != this->profile.path) this->openParent();
            else mainApp->LoadLayout(mainApp->mainPage);
            return;
        }
        if (Down & HidNpadButton_Y) {
            if (this->view == View::Form) this->clearField(this->menu->GetSelectedIndex());
            else this->askScan();
            return;
        }
        if ((Down & HidNpadButton_X) && this->view == View::Browser) {
            this->showForm();
            return;
        }
        if ((Down & HidNpadButton_Plus) && this->view == View::Browser) {
            this->startInstall();
            return;
        }
        if ((Down & HidNpadButton_Minus) && this->view == View::Browser) {
            this->showOptions();
            return;
        }
        if ((Down & HidNpadButton_A) || doubleTap)
            this->activate(this->menu->GetSelectedIndex());
    }
}
