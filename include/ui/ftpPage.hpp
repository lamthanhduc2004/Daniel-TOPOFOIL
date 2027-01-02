#pragma once
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include <pu/Plutonium>
#include "ui/bottomHint.hpp"
#include "ui/coverGrid.hpp"
#include "util/ftp_bundle.hpp"
#include "util/ftp_client.hpp"
#include "util/ftp_library.hpp"
#include "util/ftp_localization.hpp"
#include "util/ftp_queue.hpp"
#include "util/theme.hpp"

using namespace pu::ui::elm;
namespace inst::ui {
    // Browses an FTP server: from the saved list when there is one, otherwise
    // live. Selected files are installed straight from the server.
    class ftpPage : public pu::ui::Layout
    {
        public:
            ftpPage();
            ~ftpPage();
            PU_SMART_CTOR(ftpPage)
            // The start page of the app once a server has been set up.
            void show();
            static bool HasServer();
            void onInput(u64 Down, u64 Up, u64 Held, pu::ui::Touch Pos);
            // Browsing for more files while an installation is running.
            void beginQueueAddMode();
            void endQueueAddMode();
            // The network must stay up until this has returned.
            void stopBackgroundWork();
            inst::theme::Menu::Ref menu;
            TextBlock::Ref pageInfoText;
            Image::Ref titleImage;
            TextBlock::Ref appVersionText;
            TextBlock::Ref timeText;
            TextBlock::Ref ipText;
            TextBlock::Ref sysLabelText;
            TextBlock::Ref sysFreeText;
            TextBlock::Ref sdLabelText;
            TextBlock::Ref sdFreeText;
            Rectangle::Ref sysBarBack;
            Rectangle::Ref sysBarFill;
            Rectangle::Ref sdBarBack;
            Rectangle::Ref sdBarFill;
            Rectangle::Ref netIndicator;
            Rectangle::Ref wifiBar1;
            Rectangle::Ref wifiBar2;
            Rectangle::Ref wifiBar3;
            Rectangle::Ref batteryOutline;
            Rectangle::Ref batteryFill;
            Rectangle::Ref batteryCap;
        private:
            enum class View { Form, Browser, Actions };
            enum Side { SideGames, SideNewGames, SideUpdates, SideDlc, SideLocal, SideQueue, SideFiles, SideOther, SideOptions, SideCount };
            enum class Action { SelectAll, Clear, Names, Rescan, Connection, TestRead };
            enum class Task { Browse, TestConnection, TestFile, Sync, Package };
            // Written by the worker before done is set, read by the UI afterwards.
            struct Operation {
                Task task = Task::Browse;
                inst::ftp::Profile profile;
                std::string path;
                std::uint64_t fileSize = 0;
                std::string selectName; // Row to focus after a folder is loaded.
                inst::ftp::Status status;
                std::vector<inst::ftp::Entry> entries;
                inst::ftp::RandomAccessReport report;
                std::vector<inst::ftp::LibraryFile> files; // Of a translation.
                std::vector<std::string> texts; // What its text files say.
                inst::ftp::Library library;
                inst::ftp::Library previous; // Lets a scan skip unchanged folders.
                std::size_t unreadableFolders = 0;
                inst::ftp::ScanProgress progress;
                std::shared_ptr<inst::ftp::ScanCache> cache;
                std::chrono::steady_clock::time_point startedAt = std::chrono::steady_clock::now();
                std::atomic<bool> cancel{false};
                std::atomic<bool> done{false};
                std::thread worker;
            };

            View view = View::Form;
            inst::ftp::Profile profile;  // Used by the browser.
            inst::ftp::Profile draft;    // Edited by the form.
            bool browserLoaded = false;
            inst::ftp::Library library;
            bool usingLibrary = false;   // The browser shows the saved list, not live folders.
            std::string currentPath = "/";
            std::vector<inst::ftp::Entry> entries;
            std::vector<inst::ftp::LibraryFile> selectedFiles; // Kept while changing folders.
            std::string searchQuery;     // Not empty: entries are search results.
            enum class NewList { None, All, Games, Updates, Dlc, Local };
            NewList newList = NewList::None; // All games, or what the console lacks, instead of a folder.
            // Translations by folder, as of the saved list with this date.
            std::map<std::string, inst::ftp::LocalizationPackage> packages;
            std::int64_t packagesOf = -1;
            inst::ftp::InstalledVersions installed; // As of the last count.
            void findPackages();
            bool showsPackages() const { return this->newList == NewList::Local || (!this->searchQuery.empty() && this->searchReturnList == NewList::Local); }
            const inst::ftp::LocalizationPackage* packageAt(const std::string& path) const;
            bool isForConsole(const inst::ftp::LocalizationPackage& package) const;
            void listPackages(const std::string& query, const std::string& selectName);
            void openPackage(const std::string& path);
            void finishPackage(Operation& finished);
            NewList searchReturnList = NewList::None; // List the search was started from.
            std::string searchReturnPath; // The folder to return to.
            std::vector<inst::ftp::Entry> searchReturnEntries; // The same without a saved list.
            std::size_t searchTotal = 0;
            bool showTitles = true;      // Titles instead of file names.
            struct Place { std::string path; std::string query; NewList list = NewList::None; NewList returnList = NewList::None; std::string returnPath; std::vector<inst::ftp::LibraryFile> selection; std::vector<inst::ftp::Entry> entries; };
            std::vector<Action> actions; // Rows of the page's own menu.
            std::string actionsReturnName; // Row to focus afterwards.
            bool queueAddMode = false;
            Place queueSavedPlace;
            inst::theme::Menu::Ref side;  // Left menu.
            std::vector<TextBlock::Ref> sideCounts;
            TextBlock::Ref emptyText;     // Says why a list is empty.
            inst::ftp::MissingFiles missing; // As of the last count.
            bool sideActive = false;
            bool countsStale = false;    // Counting takes a moment, so it waits until the list is on screen.
            int countsDelay = 0;
            int openPending = 0;         // Frames until the server is opened, so that the page shows first.
            std::chrono::steady_clock::time_point scanTriedAt{};
            CoverGrid::Ref grid;         // Replaces the rows of game lists; see showsGrid.
            TextBlock::Ref gridTitle;    // Full name of the focused cover.
            Image::Ref coverImage;
            TextBlock::Ref detailText;
            std::string detailPath;      // File the panel describes, or about to.
            bool detailShown = false;
            std::chrono::steady_clock::time_point detailSince{};
            std::unique_ptr<Operation> operation; // Blocks the page until it is done.
            std::unique_ptr<Operation> scan;      // Refreshes the list in the background.
            std::size_t partialSavedFiles = 0;
            std::size_t partialSavedFolders = 0;
            std::chrono::steady_clock::time_point partialSavedAt{};
            bool scanManual = false;     // Asked for by the user, who wants to see the result.
            bool scanFailed = false;
            bool scanStarted = false;    // For this connection, since the app was opened.
            inst::ftp::Library partial;  // What scans have found while there is no complete list.
            inst::ftp::Library unfinished; // The same for the next scan, also after a restart.
            std::shared_ptr<inst::ftp::ScanCache> cache = std::make_shared<inst::ftp::ScanCache>();
            std::map<std::string, pu::ui::elm::MenuItem::Ref> rowTemplates; // By icon.
            bool queueOffered = false;   // The saved queue is offered once after starting the app.
            bool handlingInput = false;  // Dialogs keep drawing frames; the list must not change below them.
            std::string shownHeading;
            BottomHintTouchState bottomHintTouch;
            std::vector<BottomHintSegment> bottomHintSegments;
            TextBlock::Ref butText;
            Rectangle::Ref topRect;
            Rectangle::Ref sideCard;
            Rectangle::Ref listCard;
            Rectangle::Ref detailCard;
            Rectangle::Ref infoRect;
            Rectangle::Ref botRect;
            bool touchTapActive = false;
            bool touchTapMoved = false;
            int touchTapStartX = 0;
            int touchTapStartY = 0;
            std::chrono::steady_clock::time_point touchTapSince{};
            int touchTapFocus = -1; // What was focused before the touch.
            void toggleFocused();

            void start();
            void setSideVisible(bool visible);
            void focusSide(bool active);
            void syncSide();
            int currentSide() const;
            void openSide(int index);
            void openFiles();
            void markCountsStale() { this->countsStale = true; this->countsDelay = 0; this->allGames.clear(); }
            void refreshCounts();
            const std::string& titleOf(const std::string& path);
            std::unordered_map<std::string, std::string> titles; // By path.
            std::vector<inst::ftp::Entry> allGames; // Of the saved list, in order. Empty when out of date.
            std::map<NewList, std::string> lastFocus; // Where the user was in each list; None is the folder.
            void rememberFocus();
            void goBack();
            // Folders are always rows.
            bool showsGrid() const;
            int focusedIndex() const;
            void toggleGrid();
            bool moveInGrid(u64 down, bool held = false);
            inst::util::HeldRepeat gridRepeat;
            CoverGrid::Source gridSource();
            void setHeading(const std::string& text);
            void setHints(const std::string& text);
            void addRow(const std::string& text, const std::string& icon);
            void showForm();
            void drawForm(int selectedIndex);
            void drawBrowser(const std::string& selectName);
            void editField(int index);
            void clearField(int index);
            bool validateDraft();
            void activate(int index);
            const inst::ftp::Entry* entryAt(int index) const;
            bool isSelected(const std::string& path) const;
            void toggleSelection(const inst::ftp::Entry& entry);
            void showSelection();
            std::string browserHints() const;
            void showActions();
            void runAction(Action action);
            void startInstall();
            void runInstall(const std::vector<inst::ftp::QueuedFile>& files);
            std::vector<inst::ftp::QueuedFile> savedQueue() const;
            void offerQueue();
            std::vector<inst::ftp::LibraryFile> knownFiles() const;
            void startSearch();
            static void groupByGame(std::vector<inst::ftp::Entry>& found);
            void showSearch(const std::string& query, const std::string& selectName = "");
            void leaveSearch();
            bool inSearch() const { return !this->searchQuery.empty() || this->newList != NewList::None; }
            void clearSearch() { this->searchQuery.clear(); this->newList = NewList::None; }
            void enterSearch();
            void showNewList(NewList list, const std::string& selectName = "");
            inst::ftp::MissingFiles findMissing();
            void refreshSearch(const std::string& selectName = "");
            void setPanelVisible(bool visible);
            void updatePanel();
            void openParent();
            std::string topPath() const;
            void openProfile();
            void openFolder(const std::string& path, const std::string& selectName = "");
            void startOperation(Task task, const inst::ftp::Profile& target, const std::string& path,
                const std::string& heading, std::uint64_t fileSize = 0, const std::string& selectName = "");
            void pollOperation();
            void finishBrowse(Operation& finished);
            void finishSync(Operation& finished);
            static void runOperation(Operation& op);
            std::string browserHeading() const;
            void startScan(bool manual);
            void stopScan();
            void forgetScan();
            void pollScan();
            void askScan();
            void keepPartial();
            void savePartial();
            void keepUnfinished(Operation& ended);
            void showLiveFolder(const std::string& path, std::vector<inst::ftp::Entry> listed, const std::string& selectName);
            std::string nearestFolder(std::string path) const;
    };
}
