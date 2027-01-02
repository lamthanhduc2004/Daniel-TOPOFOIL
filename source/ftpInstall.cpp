#include "ftpInstall.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <memory>
#include <thread>
#include <unordered_set>
#include "install/ftp_source.hpp"
#include "install/install_nsp.hpp"
#include "install/install_xci.hpp"
#include "ui/MainApplication.hpp"
#include "ui/instPage.hpp"
#include "util/config.hpp"
#include "util/dev_remote.hpp"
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
        std::unique_ptr<tin::install::Install> CreateTask(const inst::ftp::Profile& profile, const std::string& path, NcmStorageId storage)
        {
            if (inst::ftp::IsCartridge(path))
                return std::make_unique<tin::install::xci::XCIInstallTask>(storage, inst::config::ignoreReqVers,
                    std::make_shared<tin::install::FTPXCI>(profile, path));
            return std::make_unique<tin::install::nsp::NSPInstall>(storage, inst::config::ignoreReqVers,
                std::make_shared<tin::install::FTPNSP>(profile, path));
        }

        int ShowResult(const std::string& sound, const std::string& title, const std::string& text,
            const std::vector<std::string>& options = {"common.ok"_lang}, bool lastCancels = true)
        {
            std::string audioPath = inst::config::soundEnabled ? "romfs:/audio/" + sound : "";
            if (std::filesystem::exists(inst::config::appDir + "/" + sound)) audioPath = inst::config::appDir + "/" + sound;
            std::thread audioThread(inst::util::playAudio, audioPath);
            const int answer = inst::ui::mainApp->CreateShowDialog(title, text, options, lastCancels);
            audioThread.join();
            return answer;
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

        // Keeps the saved queue equal to what is left on the install screen.
        void SaveRemaining(const inst::ftp::Profile& profile, const std::vector<inst::ftp::QueuedFile>& catalog, const std::vector<inst::ftp::QueuedFile>& others)
        {
            inst::ftp::SavedQueue queue{profile.host, profile.port, profile.username, {}};
            for (const auto id : inst::ui::instPage::unfinishedQueueItems()) queue.files.push_back(catalog[id]);
            inst::ftp::AppendQueue(queue.files, others);
            if (!inst::ftp::SaveQueue(queue)) LOG_DEBUG("Could not save the FTP queue\n");
        }

        std::string WaitingText(const std::vector<inst::ftp::QueuedFile>& others)
        {
            const auto count = inst::ui::instPage::unfinishedQueueItems().size() + others.size();
            return count == 1 ? Tr("1 file has not been installed.") : Tr("{0} files have not been installed.", {std::to_string(count)});
        }

        // True when the failed files were put back into the queue.
        bool AskRetry(const std::vector<inst::ui::QueueEntry>& entries, const std::map<size_t, inst::diag::InstallFailure>& reasons, size_t installed)
        {
            const auto failed = inst::ui::instPage::failedQueueItems();
            if (failed.empty()) return false;
            std::string title = "inst.info_page.failed"_lang + inst::util::shortenString(entries[failed.front()].name, 42, true) + "!";
            std::string text;
            if (failed.size() == 1) {
                text = inst::diag::BuildUserMessage(reasons.at(failed.front()));
            } else {
                title = Tr("{0} files could not be installed", {std::to_string(failed.size())});
                for (size_t i = 0; i < failed.size() && i < 5; i++)
                    text += inst::util::shortenString(entries[failed[i]].name, 42, true) + ": " + Tr(reasons.at(failed[i]).category) + "\n";
                if (failed.size() > 5) text += Tr("and {0} more", {std::to_string(failed.size() - 5)}) + "\n";
                text += "\n" + Tr("Log: {0}", {inst::diag::GetInstallLogPath()});
            }
            if (installed != 0) text += "\n\n" + Tr("Installed: {0}", {std::to_string(installed)});
            inst::ui::instPage::wakeScreen();
            const int answer = ShowResult("bark.wav", title, text, {Tr("Try again"), Tr("Keep for later"), Tr("Remove")}, false);
            if (answer != 0 && answer != 2) return false;
            std::vector<std::string> paths;
            for (const auto id : failed) paths.push_back(entries[id].key);
            if (answer == 0) return inst::ui::instPage::enqueueTitles(paths) != 0;
            inst::ui::instPage::forgetFailedQueueItems();
            return false;
        }

        // The first files.size() entries are installed; the others can be added.
        void InstallQueue(const inst::ftp::Profile& profile, const std::vector<inst::ui::QueueEntry>& entries, const std::vector<inst::ftp::QueuedFile>& catalog,
            size_t selectedCount, const std::vector<inst::ftp::QueuedFile>& others, std::vector<std::string>& completed, bool quiet)
        {
            inst::util::initInstallServices();
            inst::ui::instPage::loadInstallScreen();
            std::vector<size_t> selected;
            for (size_t i = 0; i < selectedCount; i++) selected.push_back(i);
            inst::ui::instPage::configureQueue(entries, selected, [] { inst::ui::mainApp->ftppage->beginQueueAddMode(); });
            inst::ui::instPage::setQueueChanged([&] { SaveRemaining(profile, catalog, others); });
            SaveRemaining(profile, catalog, others);
            inst::diag::StartSession("ftp", selectedCount);

            std::vector<int> previousClockValues;
            if (inst::config::overClock) {
                previousClockValues.push_back(inst::util::setClockSpeed(0, 1785000000)[0]);
                previousClockValues.push_back(inst::util::setClockSpeed(1, 76800000)[0]);
                previousClockValues.push_back(inst::util::setClockSpeed(2, 1600000000)[0]);
            }

            bool succeeded = true;
            std::string currentName;
            std::string installedName;
            inst::diag::InstallFailure failure;
            std::map<size_t, inst::diag::InstallFailure> reasons;
            const auto installOne = [&](size_t id) {
                const std::string& path = entries[id].key;
                currentName = inst::util::shortenString(entries[id].name, 42, true);
                ShowCover(entries[id].iconTitleId);
                inst::diag::NoteTransferReceived(currentName);
                inst::ui::instPage::setTopInstInfoText(Tr("Installing {0} from FTP", {currentName}));
                inst::ui::instPage::setInstInfoText("inst.info_page.preparing"_lang);
                inst::ui::instPage::setInstBarPerc(0);
                inst::ui::instPage::clearProgressDetailText();
                const auto task = CreateTask(profile, path, catalog[id].nand ? NcmStorageId_BuiltInUser : NcmStorageId_SdCard);
                task->ReplaceExisting(catalog[id].reinstall);
                if (inst::ftp::IsCartridge(path)) task->ChooseExtras({catalog[id].xciUpdate, catalog[id].xciDlc});
                inst::diag::NoteInstallStarted(currentName);
                task->Prepare();
#ifdef DEV_REMOTE
                if (inst::dev::stopBeforeInstall) {
                    for (int i = 0; i < task->GetTitleCount(); i++) inst::dev::Log("would install %016lx, type %x", task->GetTitleId(i), static_cast<unsigned>(task->GetContentMetaType(i)));
                    throw std::runtime_error("Test build: stopped before installing.");
                }
#endif
                task->Begin();
            };
            try {
                do {
                    while (const auto next = inst::ui::instPage::nextQueuedItem()) {
                        try {
                            installOne(*next);
                        } catch (const std::exception& e) {
                            LOG_DEBUG("Failed to install: %s", e.what());
                            failure = inst::diag::ClassifyFailure(e.what());
                            if (failure.canceled || inst::ui::instPage::isInstallCancelRequested()) throw;
                            // The other files do not depend on this one.
                            inst::diag::RecordFailure(currentName, failure);
                            reasons[*next] = failure;
                            inst::ui::instPage::failQueuedItem();
                            continue;
                        }
                        inst::diag::RecordSuccess(currentName);
                        installedName = currentName;
                        completed.push_back(entries[*next].key);
                        inst::ui::instPage::finishQueuedItem();
                    }
                } while (AskRetry(entries, reasons, completed.size()));
            } catch (const std::exception& e) {
                if (currentName.empty()) currentName = inst::util::shortenString(entries.front().name, 42, true);
                failure = inst::diag::ClassifyFailure(e.what());
                inst::diag::RecordFailure(currentName, failure);
                succeeded = false;
            }
            const bool someFailed = !reasons.empty() && !inst::ui::instPage::failedQueueItems().empty();

            inst::ui::instPage::clearProgressDetailText();
            inst::ui::instPage::finishInstall();
            if (!previousClockValues.empty()) {
                inst::util::setClockSpeed(0, previousClockValues[0]);
                inst::util::setClockSpeed(1, previousClockValues[1]);
                inst::util::setClockSpeed(2, previousClockValues[2]);
            }

            if (succeeded && someFailed) {
                inst::ui::instPage::setInstInfoText(WaitingText(others));
            } else if (succeeded && !completed.empty()) {
                inst::ui::instPage::setInstInfoText("inst.info_page.complete"_lang);
                inst::ui::instPage::setInstBarPerc(100);
                if (!quiet) ShowResult("success.wav", completed.size() > 1 ? std::to_string(completed.size()) + "inst.info_page.desc0"_lang : installedName + "inst.info_page.desc1"_lang,
                    "inst.info_page.complete"_lang);
            } else if (!succeeded) {
                inst::ui::instPage::setInstInfoText(failure.canceled ? Tr("Installation canceled.") : "inst.info_page.failed"_lang + currentName);
                inst::ui::instPage::setInstBarPerc(0);
                if (failure.canceled) {
                    const int answer = inst::ui::mainApp->CreateShowDialog(Tr("Canceled"), inst::diag::BuildUserMessage(failure) + "\n" + WaitingText(others),
                        {Tr("Keep for later"), Tr("Clear queue")}, false);
                    if (answer == 1) inst::ftp::SaveQueue({});
                }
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

    std::vector<std::string> installFromFtp(const inst::ftp::Profile& profile, const std::vector<inst::ftp::QueuedFile>& files,
        const std::vector<inst::ftp::LibraryFile>& availableFiles, bool quiet)
    {
        std::vector<std::string> completed;
        if (files.empty()) return completed;
        // Load the title database here, before two threads can ask for it.
        inst::offline::TitleMetadata unused;
        inst::offline::TryGetMetadata(0, unused);
        std::vector<inst::ui::QueueEntry> entries;
        std::vector<inst::ftp::QueuedFile> catalog;
        inst::ftp::AppendQueue(catalog, files);
        const size_t selectedCount = catalog.size();
        std::vector<inst::ftp::QueuedFile> added;
        added.reserve(availableFiles.size());
        for (const auto& file : availableFiles) added.push_back({file, inst::config::ftpInstallToNand, false, inst::config::ftpXciUpdate, inst::config::ftpXciDlc});
        inst::ftp::AppendQueue(catalog, added);

        // Files from an earlier queue that are not part of this one are kept.
        std::vector<inst::ftp::QueuedFile> others;
        inst::ftp::SavedQueue saved;
        if (inst::ftp::LoadQueue(saved) && inst::ftp::QueueMatches(saved, profile)) {
            std::unordered_set<std::string> selected;
            for (const auto& item : files) selected.insert(item.file.path);
            for (const auto& item : saved.files)
                if (selected.count(item.file.path) == 0) others.push_back(item);
        }
        for (const auto& item : catalog) {
            const auto& file = item.file;
            entries.push_back({packageTitle(file.path), file.path, file.hasSize ? "FTP  •  " + inst::ftp::FormatSize(file.size) : "FTP", "",
                inst::ftp::IdentifyPackage(file.path).baseTitleId});
        }
        // Blocks until the work is done, so the references stay valid.
        inst::ui::mainApp->RunInstallWork([&] { InstallQueue(profile, entries, catalog, selectedCount, others, completed, quiet); });
        return completed;
    }
}
