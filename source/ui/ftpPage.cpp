#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <exception>
#include "ui/MainApplication.hpp"
#include "ui/ftpPage.hpp"
#include "util/config.hpp"
#include "util/lang.hpp"
#include "util/theme.hpp"
#include "util/util.hpp"

#define COLOR(hex) inst::theme::Palette(hex)

namespace inst::ui {
    extern MainApplication *mainApp;

    namespace {
        enum FormRow { RowHost, RowPort, RowUser, RowPassword, RowPath, RowSecurity, RowTest, RowConnect };

        const char* kFormHints = "\uE0E0 Edit/Select    \uE0E3 Clear field    \uE0E1 Back";
        const char* kBrowserHints = "\uE0E0 Open/Details    \uE0E3 Sync list    \uE0E2 Connection    \uE0E1 Back";
        const char* kBusyHints = "\uE0E1 Cancel";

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
        this->AddThread([this] { this->pollOperation(); });
    }

    ftpPage::~ftpPage() {
        this->stopWorker();
    }

    void ftpPage::stopWorker() {
        if (!this->operation) return;
        this->operation->cancel = true;
        if (this->operation->worker.joinable()) this->operation->worker.join();
        this->operation.reset();
    }

    void ftpPage::setHeading(const std::string& text) {
        this->pageInfoText->SetText(inst::ftp::Ellipsize(text, 78));
    }

    void ftpPage::setHints(const std::string& text) {
        this->butText->SetText(text);
        this->bottomHintSegments = BuildBottomHintSegments(text, 10, 20);
    }

    void ftpPage::addRow(const std::string& text, const std::string& icon) {
        auto row = pu::ui::elm::MenuItem::New(text);
        row->SetColor(COLOR("#FFFFFFFF"));
        row->SetIcon(inst::theme::Asset("romfs:/images/icons/" + icon));
        this->menu->AddItem(row);
    }

    void ftpPage::start() {
        this->profile = inst::ftp::LoadProfile();
        this->browserLoaded = false;
        this->entries.clear();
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
        if (this->usingLibrary) this->openFolder(this->library.root);
        else this->startOperation(Task::Browse, this->profile, this->profile.path, "Connecting to " + this->profile.host + "...");
    }

    std::string ftpPage::topPath() const {
        return this->usingLibrary ? this->library.root : "/";
    }

    void ftpPage::openFolder(const std::string& path, const std::string& selectName) {
        if (!this->usingLibrary) {
            this->startOperation(Task::Browse, this->profile, path, "Loading " + path + "...", 0, selectName);
            return;
        }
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

    void ftpPage::drawBrowser(const std::string& selectName) {
        this->view = View::Browser;
        const std::string state = this->usingLibrary
            ? std::to_string(this->library.files.size()) + " files, synced " + FormatDate(this->library.syncedAt)
            : std::string("live, not synced");
        this->setHeading(inst::ftp::Ellipsize(this->currentPath, 40) + "  (" + state + (this->entries.empty() ? ", empty" : "") + ")");
        this->setHints(kBrowserHints);
        this->menu->ClearItems();
        const bool hasParent = this->currentPath != this->topPath();
        if (hasParent) this->addRow("..", "folder-upload.png");
        int selected = 0;
        for (std::size_t i = 0; i < this->entries.size(); i++) {
            const auto& entry = this->entries[i];
            std::string text = inst::ftp::Ellipsize(entry.name, 72);
            if (entry.hasSize) text += "  [" + inst::ftp::FormatSize(entry.size) + "]";
            this->addRow(text, entry.isDirectory ? "folder.png" : "title-placeholder.png");
            if (!selectName.empty() && entry.name == selectName)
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
                this->profile = this->draft;
                this->browserLoaded = false;
                if (!inst::ftp::SaveProfile(this->profile))
                    ShowMessage("FTP connection", "The settings could not be saved to the SD card.\nThey will be used until the app closes.");
                this->openProfile();
            } else {
                this->editField(index);
            }
            return;
        }

        if (this->currentPath != this->topPath()) {
            if (index == 0) {
                this->openParent();
                return;
            }
            index--;
        }
        if (index >= static_cast<int>(this->entries.size())) return;
        // Copied: starting an operation may replace the listing.
        const inst::ftp::Entry entry = this->entries[index];
        const std::string path = inst::ftp::JoinPath(this->currentPath, entry.name);
        if (entry.isDirectory) {
            this->openFolder(path);
            return;
        }
        const std::string details = WrapText(entry.name) + "\n\nSize: " +
            (entry.hasSize ? inst::ftp::FormatSize(entry.size) : "Unknown") +
            "\n\nInstalling from FTP is not available in this version.";
        if (!entry.hasSize) {
            ShowMessage("FTP file", details);
            return;
        }
        if (mainApp->CreateShowDialog("FTP file", details, {"Test partial read", "Close"}, true) == 0)
            this->startOperation(Task::TestFile, this->profile, path, "Testing " + entry.name + "...", entry.size);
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
            op->worker = std::thread([op] {
                try {
                    if (op->task == Task::TestFile)
                        op->status = inst::ftp::TestRandomAccess(op->profile, op->path, op->fileSize, op->report, op->cancel);
                    else if (op->task == Task::Sync)
                        op->status = inst::ftp::SyncLibrary(op->profile, op->library, op->unreadableFolders, op->progress, op->cancel);
                    else
                        op->status = inst::ftp::ListDirectory(op->profile, op->path, op->entries, op->cancel);
                } catch (const std::exception& e) {
                    op->status = {false, false, e.what()};
                } catch (...) {
                    op->status = {false, false, "Unexpected error."};
                }
                op->done.store(true, std::memory_order_release);
            });
        } catch (const std::exception&) {
            ShowMessage("FTP", "The network task could not be started.");
            if (!this->browserLoaded && this->menu->GetItems().empty()) this->showForm();
            return;
        }
        this->operation = std::move(next);
        this->shownProgress.clear();
        this->menu->SetVisible(false);
        this->setHeading(heading);
        this->setHints(kBusyHints);
    }

    // Runs once per frame while this page is shown.
    void ftpPage::pollOperation() {
        if (!this->operation) return;
        if (!this->operation->done.load(std::memory_order_acquire)) {
            if (this->operation->task != Task::Sync || this->operation->cancel) return;
            const auto& progress = this->operation->progress;
            const int retry = progress.retry;
            std::string text = std::to_string(progress.folders) + " folders, " + std::to_string(progress.files) + " files. ";
            text += retry > 0 ? "No reply, retry " + std::to_string(retry) + "/3: " : "Reading ";
            text += inst::ftp::Ellipsize(progress.Folder(), 44);
            if (text != this->shownProgress) {
                this->shownProgress = text;
                this->setHeading(text);
            }
            return;
        }
        // Detach first: dialogs below render frames and re-enter this function.
        const std::unique_ptr<Operation> finished = std::move(this->operation);
        finished->worker.join();
        this->menu->SetVisible(true);

        if (finished->task == Task::Browse) {
            this->finishBrowse(*finished);
            return;
        }
        if (finished->task == Task::Sync) {
            this->finishSync(*finished);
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
            this->currentPath = finished.path;
            this->entries = std::move(finished.entries);
            this->entries.erase(std::remove_if(this->entries.begin(), this->entries.end(), [](const inst::ftp::Entry& entry) {
                return inst::ftp::IsHiddenName(entry.name) || (!entry.isDirectory && !inst::ftp::IsInstallableName(entry.name));
            }), this->entries.end());
            this->browserLoaded = true;
            this->drawBrowser(finished.selectName);
            return;
        }
        // Keep the folder that is already on screen; without one, fix the settings.
        if (this->browserLoaded) this->drawBrowser(inst::ftp::BaseName(finished.path));
        else this->showForm();
        if (!finished.status.canceled)
            ShowMessage("FTP error", WrapText(finished.status.error));
    }

    void ftpPage::finishSync(Operation& finished) {
        if (!finished.status.ok) {
            this->drawBrowser("");
            if (!finished.status.canceled)
                ShowMessage("Sync failed", WrapText(finished.status.error) +
                    "\n\nFolder: " + inst::ftp::Ellipsize(finished.progress.Folder(), 58) +
                    "\nFolders read before: " + std::to_string(finished.progress.folders) +
                    (finished.status.detail.empty() ? "" : "\n" + WrapText(inst::ftp::Ellipsize(finished.status.detail, 200))) +
                    (this->usingLibrary ? "\n\nThe previous list was kept." : ""));
            return;
        }
        const bool firstSync = !this->usingLibrary;
        const auto changes = inst::ftp::CompareLibraries(this->library, finished.library);
        this->library = std::move(finished.library);
        this->usingLibrary = true;
        const bool saved = inst::ftp::SaveLibrary(this->library);

        // Stay in the same folder, or in its nearest parent that still has files.
        std::string path = this->currentPath;
        while (path != this->library.root && inst::ftp::ListLibraryFolder(this->library, path).empty()) {
            const std::string parent = inst::ftp::ParentPath(path);
            path = parent == path ? this->library.root : parent;
        }
        const std::string prefix = this->library.root == "/" ? "/" : this->library.root + "/";
        if (path != this->library.root && path.compare(0, prefix.size(), prefix) != 0) path = this->library.root;
        this->openFolder(path);

        std::string text = "Files in the list: " + std::to_string(this->library.files.size());
        if (!firstSync)
            text += "\nNew: " + std::to_string(changes.added) + "\nRemoved: " + std::to_string(changes.removed) + "\nChanged: " + std::to_string(changes.changed);
        if (finished.unreadableFolders > 0)
            text += "\nFolders without access, skipped: " + std::to_string(finished.unreadableFolders);
        if (!saved)
            text += "\n\nThe list could not be saved to the SD card.\nIt will be lost when the app closes.";
        ShowMessage("Sync complete", text);
    }

    void ftpPage::onInput(u64 Down, u64 Up, u64 Held, pu::ui::Touch Pos) {
        (void)Up;
        (void)Held;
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

        // Double tap opens a row, as in the other file browsers.
        bool doubleTap = false;
        if (!Pos.IsEmpty()) {
            if (!this->touchTapActive) {
                this->touchTapActive = true;
                this->touchTapMoved = Pos.Y < 136 || Pos.Y >= 636;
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

        if (Down & HidNpadButton_B) {
            if (this->view == View::Form && this->browserLoaded) this->drawBrowser("");
            else if (this->view == View::Browser && this->currentPath != this->topPath() && this->currentPath != this->profile.path) this->openParent();
            else mainApp->LoadLayout(mainApp->mainPage);
            return;
        }
        if (Down & HidNpadButton_Y) {
            if (this->view == View::Form) this->clearField(this->menu->GetSelectedIndex());
            else this->startOperation(Task::Sync, this->profile, this->profile.path, "Syncing " + this->profile.path + "...");
            return;
        }
        if ((Down & HidNpadButton_X) && this->view == View::Browser) {
            this->showForm();
            return;
        }
        if ((Down & HidNpadButton_A) || doubleTap)
            this->activate(this->menu->GetSelectedIndex());
    }
}
