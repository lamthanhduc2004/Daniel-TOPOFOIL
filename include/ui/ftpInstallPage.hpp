#pragma once
#include <cstdint>
#include <memory>
#include <vector>
#include <pu/Plutonium>
#include "util/theme.hpp"
#include "util/ftp_bundle.hpp"

namespace inst::ui {
    // Shows what will be installed and lets the user include the update and DLC.
    // Lives only while it is on screen.
    class ftpInstallPage : public pu::ui::Layout
    {
        public:
            ftpInstallPage(std::vector<inst::ftp::BundleItem> items);
            PU_SMART_CTOR(ftpInstallPage)
            // UI thread only. Returns the files in installation order, or nothing when
            // the user went back. The choices are remembered in the settings, except
            // for installing again what is installed.
            static std::vector<inst::ftp::LibraryFile> Ask(std::vector<inst::ftp::BundleItem> items, bool& reinstall);
        private:
            struct Row { pu::ui::elm::TextBlock::Ref name, kind, state; };

            std::vector<inst::ftp::BundleItem> items;
            std::int64_t freeSpace[2] = {-1, -1}; // microSD card, system memory.
            std::size_t firstRow = 0;
            bool reinstall = false;
            bool canceled = false;
            bool confirmed = false;
            int pressed = -1; // What was chosen, handled outside the menu's own callback.
            std::vector<int> shown; // Meaning of each menu row.
            inst::theme::Menu::Ref menu;
            pu::ui::elm::Rectangle::Ref installButton;
            std::vector<pu::ui::elm::TextBlock::Ref> values; // At the right of the menu rows.
            pu::ui::elm::Image::Ref cover;
            pu::ui::elm::TextBlock::Ref heading, title, summary, warning, pages, hints;
            std::vector<Row> rows;

            bool loop();
            inst::ftp::BundleOptions options() const;
            bool hasCartridge() const;
            void activate(int index);
            void draw(int selectedRow);
            void drawRows();
            std::uint64_t includedSize(std::size_t& count) const;
            std::size_t optional(inst::ftp::PackageKind kind, bool onlyMissing) const;
            void onInput(u64 Down, pu::ui::Touch Pos);
    };

    // Versions of the installed games among the selected files, their updates and DLC.
    inst::ftp::InstalledVersions InstalledPackages(const std::vector<inst::ftp::LibraryFile>& selected);
    // All titles that can be played now, including those on the inserted game card.
    inst::ftp::InstalledVersions PlayablePackages();
}
