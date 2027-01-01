#include "ftpInstall.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <memory>
#include <thread>
#include <unordered_set>
#include "install/ftp_source.hpp"
#include "install/install_nsp.hpp"
#include "install/install_xci.hpp"
#include "ui/MainApplication.hpp"
#include "ui/instPage.hpp"
#include "util/config.hpp"
#include "util/error.hpp"
#include "util/ftp_titles.hpp"
#include "util/install_diagnostics.hpp"
#include "util/lang.hpp"
#include "util/offline_title_db.hpp"
#include "util/util.hpp"

namespace inst::ui {
    extern MainApplication *mainApp;
}

namespace ftpInstStuff {
    namespace {
        bool IsCartridge(const std::string& path)
        {
            std::string extension = std::filesystem::path(path).extension().string();
            std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return extension == ".xci" || extension == ".xcz";
        }

        std::unique_ptr<tin::install::Install> CreateTask(const inst::ftp::Profile& profile, const std::string& path, NcmStorageId storage)
        {
            if (IsCartridge(path))
                return std::make_unique<tin::install::xci::XCIInstallTask>(storage, inst::config::ignoreReqVers,
                    std::make_shared<tin::install::FTPXCI>(profile, path));
            return std::make_unique<tin::install::nsp::NSPInstall>(storage, inst::config::ignoreReqVers,
                std::make_shared<tin::install::FTPNSP>(profile, path));
        }

        void ShowResult(const std::string& sound, const std::string& title, const std::string& text)
        {
            std::string audioPath = inst::config::soundEnabled ? "romfs:/audio/" + sound : "";
            if (std::filesystem::exists(inst::config::appDir + "/" + sound)) audioPath = inst::config::appDir + "/" + sound;
            std::thread audioThread(inst::util::playAudio, audioPath);
            inst::ui::mainApp->CreateShowDialog(title, text, {"common.ok"_lang}, true);
            audioThread.join();
        }

        void ShowCover(std::uint64_t titleId)
        {
            // The database is not synchronized, so it is only used on the UI thread.
            inst::ui::mainApp->RunOnUiThread([=] {
                std::vector<std::uint8_t> data;
                if (titleId != 0 && inst::offline::TryGetIconData(titleId, data) && !data.empty())
                    inst::ui::instPage::setInstallIconData(data.data(), static_cast<std::uint32_t>(data.size()));
                else
                    inst::ui::instPage::clearInstallIcon();
            });
        }

        // The first selectedCount entries are installed; the others can be added.
        void InstallQueue(const inst::ftp::Profile& profile, const std::vector<inst::ui::QueueEntry>& entries, size_t selectedCount,
            NcmStorageId storage, bool reinstall, std::vector<std::string>& completed)
        {
            inst::util::initInstallServices();
            inst::ui::instPage::loadInstallScreen();
            std::vector<size_t> selected;
            for (size_t i = 0; i < selectedCount; i++) selected.push_back(i);
            inst::ui::instPage::configureQueue(entries, selected, [] { inst::ui::mainApp->ftppage->beginQueueAddMode(); });
            inst::diag::StartSession("ftp", selectedCount);

            std::vector<int> previousClockValues;
            if (inst::config::overClock) {
                previousClockValues.push_back(inst::util::setClockSpeed(0, 1785000000)[0]);
                previousClockValues.push_back(inst::util::setClockSpeed(1, 76800000)[0]);
                previousClockValues.push_back(inst::util::setClockSpeed(2, 1600000000)[0]);
            }

            bool succeeded = true;
            std::string currentName;
            inst::diag::InstallFailure failure;
            try {
                while (const auto next = inst::ui::instPage::nextQueuedItem()) {
                    const std::string path = entries[*next].key;
                    currentName = inst::util::shortenString(entries[*next].name, 42, true);
                    ShowCover(entries[*next].iconTitleId);
                    inst::diag::NoteTransferReceived(currentName);
                    inst::ui::instPage::setTopInstInfoText("inst.info_page.top_info0"_lang + currentName + " from FTP");
                    inst::ui::instPage::setInstInfoText("inst.info_page.preparing"_lang);
                    inst::ui::instPage::setInstBarPerc(0);
                    const auto task = CreateTask(profile, path, storage);
                    // Files added later were not part of that choice.
                    task->ReplaceExisting(reinstall && *next < selectedCount);
                    inst::diag::NoteInstallStarted(currentName);
                    task->Prepare();
                    task->Begin();
                    inst::diag::RecordSuccess(currentName);
                    completed.push_back(path);
                    inst::ui::instPage::finishQueuedItem();
                }
            } catch (const std::exception& e) {
                LOG_DEBUG("Failed to install: %s", e.what());
                if (currentName.empty()) currentName = inst::util::shortenString(entries.front().name, 42, true);
                failure = inst::diag::ClassifyFailure(e.what());
                inst::diag::RecordFailure(currentName, failure);
                succeeded = false;
            }

            inst::ui::instPage::finishInstall();
            if (!previousClockValues.empty()) {
                inst::util::setClockSpeed(0, previousClockValues[0]);
                inst::util::setClockSpeed(1, previousClockValues[1]);
                inst::util::setClockSpeed(2, previousClockValues[2]);
            }

            if (succeeded && !completed.empty()) {
                inst::ui::instPage::setInstInfoText("inst.info_page.complete"_lang);
                inst::ui::instPage::setInstBarPerc(100);
                ShowResult("success.wav", completed.size() > 1 ? std::to_string(completed.size()) + "inst.info_page.desc0"_lang : currentName + "inst.info_page.desc1"_lang,
                    "inst.info_page.complete"_lang);
            } else if (!succeeded) {
                inst::ui::instPage::setInstInfoText(failure.canceled ? "Installation canceled." : "inst.info_page.failed"_lang + currentName);
                inst::ui::instPage::setInstBarPerc(0);
                if (failure.canceled)
                    inst::ui::mainApp->CreateShowDialog("Canceled", inst::diag::BuildUserMessage(failure), {"common.ok"_lang}, true);
                else
                    ShowResult("bark.wav", "inst.info_page.failed"_lang + currentName + "!", inst::diag::BuildUserMessage(failure));
            }
            inst::ui::instPage::loadMainMenu();
            inst::util::deinitInstallServices();
        }
    }

    std::string packageTitle(const std::string& path)
    {
        return inst::ftp::PackageTitle(path, [](std::uint64_t titleId, std::string& name) {
            inst::offline::TitleMetadata metadata;
            if (!inst::offline::TryGetMetadata(titleId, metadata)) return false;
            name = metadata.name;
            return true;
        });
    }

    std::vector<std::string> installFromFtp(const inst::ftp::Profile& profile, const std::vector<inst::ftp::LibraryFile>& files,
        const std::vector<inst::ftp::LibraryFile>& availableFiles, int whereToInstall, bool reinstall)
    {
        std::vector<std::string> completed;
        if (files.empty()) return completed;
        const NcmStorageId storage = whereToInstall ? NcmStorageId_BuiltInUser : NcmStorageId_SdCard;
        // Load the title database here, before two threads can ask for it.
        inst::offline::TitleMetadata unused;
        inst::offline::TryGetMetadata(0, unused);
        std::vector<inst::ui::QueueEntry> entries;
        std::unordered_set<std::string> paths;
        for (const auto* list : {&files, &availableFiles}) {
            for (const auto& file : *list) {
                if (!paths.insert(file.path).second) continue;
                entries.push_back({packageTitle(file.path), file.path, file.hasSize ? "FTP  •  " + inst::ftp::FormatSize(file.size) : "FTP", "",
                    inst::ftp::IdentifyPackage(file.path).baseTitleId});
            }
        }
        // Blocks until the work is done, so the references stay valid.
        inst::ui::mainApp->RunInstallWork([&] { InstallQueue(profile, entries, files.size(), storage, reinstall, completed); });
        return completed;
    }
}
