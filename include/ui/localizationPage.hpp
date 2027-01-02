#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <pu/Plutonium>
#include "util/ftp_bundle.hpp"
#include "util/ftp_localization.hpp"
#include "util/mod_store.hpp"
#include "util/theme.hpp"

namespace inst::ui {
    // Shows where a translation goes, its instructions, and what stands in the way.
    class localizationPage : public pu::ui::Layout
    {
        public:
            struct Answer {
                enum class Action { None, Install, Remove } action = Action::None;
                bool replace = true;
                std::vector<inst::ftp::LibraryFile> packages; // NSP files to install first.
                std::uint64_t downgradeGame = 0;
                std::uint32_t downgradeVersion = 0;
            };
            localizationPage(const inst::ftp::LocalizationPackage& package, const inst::ftp::LocalizationPlan& plan, const inst::ftp::InstalledVersions& installed, const std::vector<std::string>& texts);
            PU_SMART_CTOR(localizationPage)
            // UI thread only. Texts are what the text files of the package say.
            static Answer Ask(const inst::ftp::LocalizationPackage& package, const inst::ftp::LocalizationPlan& plan, const inst::ftp::InstalledVersions& installed, const std::vector<std::string>& texts);
        private:
            struct Nsp { inst::ftp::LibraryFile file; inst::ftp::PackageCheck check; };
            const inst::ftp::LocalizationPackage& package;
            const inst::ftp::LocalizationPlan& plan;
            const std::vector<std::string>& texts;
            const inst::mods::Package* earlier = nullptr;
            std::vector<Nsp> needed; // Not installed yet, or installed in a newer version.
            std::size_t existing = 0; // Files of other mods.
            std::int64_t freeSpace = -1;
            bool installNsp = true;
            bool gameInstalled = false;
            Answer answer;
            bool canceled = false;
            int pressed = -1;
            std::vector<int> shown;
            inst::theme::Menu::Ref menu;
            pu::ui::elm::Rectangle::Ref installButton;
            std::vector<pu::ui::elm::TextBlock::Ref> values;
            pu::ui::elm::Image::Ref cover;
            pu::ui::elm::TextBlock::Ref heading, title, summary, language, warning, notes, hints;

            bool canInstall() const;
            std::uint64_t spaceNeeded() const;
            void loop();
            void draw(int selectedRow);
            void activate(int index);
            bool confirm();
            void showTexts();
            void onInput(u64 Down);
    };
}
