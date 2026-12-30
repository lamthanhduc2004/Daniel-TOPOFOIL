#pragma once
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include <pu/Plutonium>
#include "ui/bottomHint.hpp"
#include "util/ftp_client.hpp"
#include "util/ftp_library.hpp"

using namespace pu::ui::elm;
namespace inst::ui {
    // Browses an FTP server: from the saved list when there is one, otherwise
    // live. Installing from FTP is not part of this page yet.
    class ftpPage : public pu::ui::Layout
    {
        public:
            ftpPage();
            ~ftpPage();
            PU_SMART_CTOR(ftpPage)
            void start();
            void onInput(u64 Down, u64 Up, u64 Held, pu::ui::Touch Pos);
            pu::ui::elm::Menu::Ref menu;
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
            enum class View { Form, Browser };
            enum class Task { Browse, TestConnection, TestFile, Sync };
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
                inst::ftp::Library library;
                std::size_t unreadableFolders = 0;
                inst::ftp::ScanProgress progress;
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
            std::string shownProgress;
            std::string currentPath = "/";
            std::vector<inst::ftp::Entry> entries;
            std::unique_ptr<Operation> operation;
            BottomHintTouchState bottomHintTouch;
            std::vector<BottomHintSegment> bottomHintSegments;
            TextBlock::Ref butText;
            Rectangle::Ref topRect;
            Rectangle::Ref infoRect;
            Rectangle::Ref botRect;
            bool touchTapActive = false;
            bool touchTapMoved = false;
            int touchTapStartX = 0;
            int touchTapStartY = 0;
            int lastTapIndex = -1;
            std::chrono::steady_clock::time_point lastTapTime{};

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
            void openParent();
            std::string topPath() const;
            void openProfile();
            void openFolder(const std::string& path, const std::string& selectName = "");
            void startOperation(Task task, const inst::ftp::Profile& target, const std::string& path,
                const std::string& heading, std::uint64_t fileSize = 0, const std::string& selectName = "");
            void pollOperation();
            void finishBrowse(Operation& finished);
            void finishSync(Operation& finished);
            void stopWorker();
    };
}
