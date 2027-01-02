#include "localizationInstall.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>
#include <switch.h>
#include "ui/MainApplication.hpp"
#include "ui/instPage.hpp"
#include "util/config.hpp"
#include "util/error.hpp"
#include "util/ftp_titles.hpp"
#include "util/lang.hpp"
#include "util/offline_title_db.hpp"
#include "util/title_update.hpp"
#include "util/util.hpp"

namespace inst::ui {
    extern MainApplication *mainApp;
}

namespace localInst {
    namespace {
        using Clock = std::chrono::steady_clock;
        struct Canceled : std::runtime_error { Canceled() : std::runtime_error("Canceled.") {} };

        // Every file needs a connection of its own, which takes longer than the data of
        // a small one. The Switch has sessions for three at a time.
        constexpr int kConnections = 3;
        constexpr std::uint64_t kFileCost = 1024 * 1024;

        // Asks once when several downloads have lost the network together.
        class RetryQuestion {
        public:
            bool Ask()
            {
                const int seen = this->answers;
                std::lock_guard<std::mutex> lock(this->mutex);
                if (this->answers != seen) return this->again;
                inst::ui::instPage::wakeScreen();
                const auto until = Clock::now() + std::chrono::seconds(30);
                std::atomic<bool> unanswered{false};
                const int answer = inst::ui::mainApp->CreateShowDialog("inst.net.retry.title"_lang,
                    "inst.net.retry.desc"_lang + "\n" + Tr("Without an answer, it tries again after 30 seconds."),
                    {"inst.net.retry.yes"_lang, "inst.net.retry.no"_lang}, true, "", [&] {
                        if (Clock::now() < until) return false;
                        unanswered = true;
                        return true;
                    });
                this->again = answer == 0 || unanswered;
                this->answers++;
                return this->again;
            }
        private:
            std::mutex mutex;
            std::atomic<int> answers{0};
            std::atomic<bool> again{false};
        };

        class Download {
        public:
            Download(const inst::ftp::Profile& server, const std::vector<inst::ftp::CopyFile>& list, inst::mods::Store& target)
                : profile(server), files(list), store(target) {}

            void Run()
            {
                std::uint64_t total = 0;
                for (const auto& file : this->files) total += file.size;
                std::vector<std::thread> threads;
                for (int i = 0; i < kConnections; i++) {
                    try { threads.emplace_back([this] { this->work(); }); }
                    catch (const std::exception&) { break; }
                }
                if (threads.empty()) throw std::runtime_error("The download could not be started.");
                const auto count = this->files.size();
                auto lastTime = Clock::now();
                std::uint64_t lastBytes = 0;
                double speed = 0;
                while (this->ended < threads.size()) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(250));
                    const auto now = Clock::now();
                    const double seconds = std::chrono::duration<double>(now - lastTime).count();
                    if (seconds >= 1.0) {
                        const std::uint64_t bytes = this->bytes;
                        speed = (bytes - lastBytes) / seconds / 1048576.0;
                        lastBytes = bytes;
                        lastTime = now;
                    }
                    const std::uint64_t bytes = this->bytes;
                    const std::size_t done = this->done;
                    inst::ui::instPage::setInstBarPerc(100.0 * (bytes + done * kFileCost) / std::max<std::uint64_t>(1, total + count * kFileCost));
                    char text[32];
                    std::snprintf(text, sizeof(text), "%.1f MB/s", speed);
                    inst::ui::instPage::setProgressDetailText(this->waiting > 0 ? Tr("Connection lost, reconnecting...") :
                        Tr("{0} of {1} files  •  {2} of {3}", {std::to_string(done), std::to_string(count), inst::ftp::FormatSize(bytes), inst::ftp::FormatSize(total)}) + "  •  " + text);
                }
                for (auto& thread : threads) thread.join();
                if (inst::ui::instPage::isInstallCancelRequested()) throw Canceled();
                if (!this->error.empty()) throw std::runtime_error(this->error);
            }

        private:
            const inst::ftp::Profile& profile;
            const std::vector<inst::ftp::CopyFile>& files;
            inst::mods::Store& store;
            std::atomic<std::size_t> next{0}, done{0}, ended{0};
            std::atomic<std::uint64_t> bytes{0};
            std::atomic<int> waiting{0};
            std::atomic<bool> stop{false};
            std::mutex mutex; // For the store and the error.
            std::string error;
            RetryQuestion question;

            void fail(const std::string& text)
            {
                std::lock_guard<std::mutex> lock(this->mutex);
                if (this->error.empty()) this->error = text;
                this->stop = true;
            }

            void work()
            {
                try { this->copyFiles(); }
                catch (const std::exception& e) { this->fail(e.what()); }
                this->ended++;
            }

            void copyFiles()
            {
                bool lost = false;
                const auto recovered = [&] { if (lost) { lost = false; this->waiting--; } };
                inst::ftp::StreamControl control;
                control.waitsMs = {2000, 5000, 10000};
                control.canceled = [this] { return this->stop || inst::ui::instPage::isInstallCancelRequested(); };
                control.onRetry = [&](int) { if (!lost) { lost = true; this->waiting++; } };
                control.confirmRetry = [this](const inst::ftp::Status&) { return this->question.Ask(); };
                inst::ftp::RangeReader reader(this->profile, "/", control);
                std::vector<char> buffer(256 * 1024);
                for (std::size_t index; !control.canceled() && (index = this->next++) < this->files.size(); this->done++) {
                    const auto& file = this->files[index];
                    const std::string path = this->store.IncomingPath(file.target);
                    {
                        std::lock_guard<std::mutex> lock(this->mutex);
                        this->store.MakeParent(path);
                    }
                    std::FILE* out = std::fopen(path.c_str(), "wb");
                    if (out == nullptr) throw std::runtime_error("Could not create a file on the SD card:\n" + file.target);
                    std::setvbuf(out, buffer.data(), _IOFBF, buffer.size());
                    inst::ftp::Status status{true, false, ""};
                    if (file.size > 0) {
                        reader.Open(file.source);
                        status = reader.Stream(0, file.size, [&](const std::uint8_t* data, std::size_t size) {
                            recovered();
                            if (std::fwrite(data, 1, size, out) != size) return false;
                            this->bytes += size;
                            return true;
                        });
                    }
                    const bool written = std::ferror(out) == 0;
                    if ((std::fclose(out) != 0 || !written) && !status.canceled) throw std::runtime_error("Could not write to the SD card. It may be full.");
                    if (status.canceled) break;
                    if (!status.ok) throw std::runtime_error(status.error + "\n" + inst::ftp::BaseName(file.source));
                }
                recovered();
            }
        };

        void ShowCover(const std::vector<std::uint64_t>& games)
        {
            const std::uint64_t id = games.empty() ? 0 : games.front();
            inst::ui::mainApp->RunOnUiThread([=] {
                std::vector<std::uint8_t> data;
                if (id != 0 && inst::offline::TryGetIconData(id, data) && !data.empty())
                    inst::ui::instPage::setInstallIconData(data.data(), static_cast<std::uint32_t>(data.size()));
                else
                    inst::ui::instPage::clearInstallIcon();
            });
        }

        int ShowResult(const std::string& sound, const std::string& title, const std::string& text)
        {
            std::string audioPath = inst::config::soundEnabled ? "romfs:/audio/" + sound : "";
            if (std::filesystem::exists(inst::config::appDir + "/" + sound)) audioPath = inst::config::appDir + "/" + sound;
            std::thread audioThread(inst::util::playAudio, audioPath);
            const int answer = inst::ui::mainApp->CreateShowDialog(title, text, {"common.ok"_lang}, true);
            audioThread.join();
            return answer;
        }

        inst::mods::Store::Progress MoveProgress(const std::string& text)
        {
            auto last = std::make_shared<Clock::time_point>();
            return [=](std::size_t done, std::size_t total) {
                if (done != total && Clock::now() - *last < std::chrono::milliseconds(200)) return;
                *last = Clock::now();
                inst::ui::instPage::setInstBarPerc(total == 0 ? 100.0 : 100.0 * done / total);
                inst::ui::instPage::setProgressDetailText(text + " " + Tr("{0} of {1}", {std::to_string(done), std::to_string(total)}));
            };
        }

        // Shows the screen and what has gone wrong.
        bool Run(const std::string& name, const std::vector<std::uint64_t>& games, const std::string& failed, const std::function<std::string()>& work)
        {
            bool ok = false;
            inst::ui::mainApp->RunInstallWork([&] {
                inst::util::initInstallServices();
                inst::ui::instPage::loadInstallScreen();
                ShowCover(games);
                inst::ui::instPage::setInstBarPerc(0);
                appletSetMediaPlaybackState(true); // Keeps the console awake.
                std::string title, text, sound = "bark.wav";
                try {
                    text = work();
                    title = inst::util::shortenString(inst::ftp::Displayable(name), 42, false);
                    sound = "success.wav";
                    ok = true;
                } catch (const Canceled&) {
                    title = Tr("Canceled");
                    text = Tr("Nothing in the game's folders has been changed.");
                } catch (const std::exception& e) {
                    title = failed;
                    text = Tr(e.what());
                }
                appletSetMediaPlaybackState(false);
                inst::ui::instPage::clearProgressDetailText();
                inst::ui::instPage::finishInstall();
                inst::ui::instPage::wakeScreen();
                ShowResult(sound, title, text);
                inst::ui::instPage::loadMainMenu();
                inst::util::deinitInstallServices();
            });
            return ok;
        }
    }

    inst::mods::Store& Store()
    {
        static inst::mods::Store store("sdmc:", inst::config::appDir + "/mods");
        static bool loaded = false;
        if (!loaded) {
            try { store.Load(); loaded = true; }
            catch (const std::exception& e) { LOG_DEBUG("Could not read the installed translations: %s\n", e.what()); }
        }
        return store;
    }

    bool Install(const inst::ftp::Profile& profile, const Job& job)
    {
        auto& store = Store();
        return Run(job.package.name, job.plan.games, Tr("Could not be installed"), [&]() -> std::string {
            inst::ui::instPage::setTopInstInfoText(Tr("Installing {0} from FTP", {inst::util::shortenString(inst::ftp::Displayable(job.package.name), 42, false)}));
            inst::ui::instPage::setInstInfoText(Tr("Downloading..."));
            store.ClearIncoming();
            {
                // Once the files are moved, the store cleans up by itself.
                bool complete = false;
                struct Guard { bool& done; inst::mods::Store& store; ~Guard() { if (!done) store.ClearIncoming(); } } guard{complete, store};
                Download(profile, job.plan.files, store).Run();
                complete = true;
            }
            if (job.downgradeGame != 0) {
                inst::ui::instPage::setInstInfoText(Tr("Removing the newer update..."));
                inst::title::RemoveNewerUpdates(job.downgradeGame, job.downgradeVersion);
            }
            inst::ui::instPage::setInstInfoText(Tr("Copying to the game's folder. Do not turn off the console."));
            inst::mods::Package package;
            package.name = job.package.name;
            package.source = job.package.path;
            package.installedAt = static_cast<std::int64_t>(std::time(nullptr));
            package.titles = job.plan.games;
            package.titles.insert(package.titles.end(), job.plan.system.begin(), job.plan.system.end());
            package.replace = job.replace;
            for (const auto& file : job.plan.files) package.files.push_back({file.target, file.size});
            store.Install(std::move(package), MoveProgress(Tr("File")));
            inst::ui::instPage::setInstBarPerc(100);
            std::string text = job.plan.files.size() == 1 ? Tr("1 file was installed.") : Tr("{0} files were installed.", {std::to_string(job.plan.files.size())});
            if (!job.plan.system.empty()) text += "\n\n" + Tr("Restart the console for the font to change.");
            const std::string language = LanguageHint(job.plan.notes);
            if (!language.empty()) text += "\n\n" + language;
            for (std::size_t i = 0; i < job.plan.notes.size() && i < 4; i++) text += (i == 0 ? "\n\n" : "\n") + inst::ftp::WrapColumns("- " + inst::ftp::Displayable(job.plan.notes[i]), 66, 3);
            return text;
        });
    }

    std::string LanguageHint(const std::vector<std::string>& notes)
    {
        const auto choice = inst::ftp::FindLanguage(notes);
        if (choice.language.empty()) return "";
        return choice.console ? Tr("Language to choose in the console's settings: {0}", {Tr(choice.language)}) : Tr("Language to choose in the game: {0}", {Tr(choice.language)});
    }

    bool Remove(const inst::mods::Package& package)
    {
        const inst::mods::Package removed = package; // The store drops its own.
        std::vector<std::uint64_t> games;
        bool system = false;
        for (const auto title : removed.titles) {
            if (title < 0x0100000000010000ULL) system = true;
            else games.push_back(title);
        }
        return Run(removed.name, games, Tr("Could not be removed"), [&]() -> std::string {
            inst::ui::instPage::setTopInstInfoText(Tr("Removing {0}", {inst::util::shortenString(inst::ftp::Displayable(removed.name), 42, false)}));
            inst::ui::instPage::setInstInfoText(Tr("Putting the earlier files back. Do not turn off the console."));
            const auto kept = Store().Remove(removed.number, MoveProgress(Tr("File")));
            return Tr("It has been removed.") + (removed.saved.empty() ? "" : "\n" + Tr("The files that were there before are back.")) +
                (kept == 0 ? "" : "\n" + Tr("{0} files were left, because they have been changed since.", {std::to_string(kept)})) +
                (system ? "\n\n" + Tr("Restart the console for the font to change.") : "");
        });
    }
}
