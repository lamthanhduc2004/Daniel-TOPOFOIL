#include "install/ftp_source.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <exception>
#include <thread>
#include "data/buffered_placeholder_writer.hpp"
#include "ui/MainApplication.hpp"
#include "ui/instPage.hpp"
#include "util/error.hpp"
#include "util/lang.hpp"

namespace inst::ui { extern MainApplication *mainApp; }

namespace tin::install
{
    namespace {
        using Clock = std::chrono::steady_clock;

        inst::ftp::StreamControl MakeControl()
        {
            inst::ftp::StreamControl control;
            control.waitsMs = {2000, 5000, 10000};
            control.canceled = [] { return inst::ui::instPage::isInstallCancelRequested(); };
            control.onRetry = [](int retry) {
                inst::ui::instPage::setProgressDetailText(Tr("Connection lost, reconnecting ({0}/3)...", {std::to_string(retry)}));
            };
            control.confirmRetry = [](const inst::ftp::Status&) {
                inst::ui::instPage::wakeScreen();
                // A long queue runs unattended, so it must survive a router that restarts.
                const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(30);
                std::atomic<bool> unanswered{false};
                const int answer = inst::ui::mainApp->CreateShowDialog("inst.net.retry.title"_lang,
                    "inst.net.retry.desc"_lang + "\nWithout an answer, it tries again after 30 seconds.",
                    {"inst.net.retry.yes"_lang, "inst.net.retry.no"_lang}, true, "", [&] {
                        if (std::chrono::steady_clock::now() < until) return false;
                        unanswered = true;
                        return true;
                    });
                return answer == 0 || unanswered;
            };
            return control;
        }

        void ThrowOnFailure(const inst::ftp::Status& status)
        {
            if (status.canceled || inst::ui::instPage::isInstallCancelRequested())
                THROW_FORMAT("Installation canceled.");
            // install_diagnostics.cpp shows the text after this prefix to the user.
            if (!status.ok) THROW_FORMAT("FTP transfer failed: %s", status.error.c_str());
        }

        std::string Megabytes(double bytes)
        {
            char text[32];
            std::snprintf(text, sizeof(text), "%.1f", bytes / (1024.0 * 1024.0));
            return text;
        }

        // Updates the install page at most twice per second.
        class Progress
        {
            public:
                Progress(tin::data::BufferedPlaceholderWriter& writer, const std::string& name) : m_writer(writer), m_name(name) {}

                // Called by the writing thread after each segment.
                void Wrote(double bytes, double seconds)
                {
                    if (seconds <= 0.0) return;
                    const double before = m_writeSpeed;
                    m_writeSpeed = before <= 0.0 ? bytes / seconds : before * 0.7 + bytes / seconds * 0.3;
                }

                // Called by the writing thread. The last speed would stay on the screen.
                void Waiting()
                {
                    if (m_stalled || Clock::now() - m_lastData.load() < std::chrono::seconds(4)) return;
                    m_stalled = true;
                    inst::ui::instPage::setProgressDetailText(Tr("No data from the server, waiting..."));
                }

                void Downloading()
                {
                    const auto now = Clock::now();
                    m_lastData = now;
                    m_stalled = false;
                    const double seconds = std::chrono::duration<double>(now - m_last).count();
                    if (seconds < 0.5) return;
                    const double done = static_cast<double>(m_writer.GetSizeBuffered());
                    const double total = static_cast<double>(m_writer.GetTotalDataSize());
                    const double current = (done - m_lastDone) / seconds;
                    m_speed = m_speed <= 0.0 ? current : m_speed * 0.7 + current * 0.3;
                    m_last = now;
                    m_lastDone = done;

                    std::string eta = "--:--";
                    if (m_speed > 0.0 && (total - done) / m_speed < 86400.0) {
                        const int left = static_cast<int>((total - done) / m_speed);
                        char text[32];
                        if (left >= 3600) std::snprintf(text, sizeof(text), "%d:%02d:%02d", left / 3600, left / 60 % 60, left % 60);
                        else std::snprintf(text, sizeof(text), "%d:%02d", left / 60, left % 60);
                        eta = text;
                    }
                    const std::string speed = Megabytes(m_speed) + " MB/s";
                    inst::ui::instPage::setInstInfoText("inst.info_page.downloading"_lang + m_name);
                    inst::ui::instPage::setInstBarPerc(done / total * 100.0);
                    inst::ui::instPage::setProgressDetailText(Tr("Downloaded {0} / {1} MB", {Megabytes(done), Megabytes(total)}) + " • " + Tr("Down {0}", {speed}) + WriteSpeed() + " • " + Tr("{0} left", {eta}));
                }

                void Installing()
                {
                    const auto now = Clock::now();
                    if (now - m_last < std::chrono::milliseconds(200)) return;
                    m_last = now;
                    const double done = static_cast<double>(m_writer.GetSizeWrittenToPlaceholder());
                    const double total = static_cast<double>(m_writer.GetTotalDataSize());
                    inst::ui::instPage::setInstInfoText("inst.info_page.top_info0"_lang + m_name + "...");
                    inst::ui::instPage::setInstBarPerc(done / total * 100.0);
                    inst::ui::instPage::setProgressDetailText(Tr("Installing {0} / {1} MB", {Megabytes(done), Megabytes(total)}) + WriteSpeed());
                }
            private:
                std::string WriteSpeed() const { return m_writeSpeed > 0.0 ? " • " + Tr("Write {0} MB/s", {Megabytes(m_writeSpeed)}) : ""; }

                tin::data::BufferedPlaceholderWriter& m_writer;
                std::string m_name;
                Clock::time_point m_last = Clock::now();
                double m_lastDone = 0.0;
                double m_speed = 0.0;
                std::atomic<double> m_writeSpeed{0.0};
                std::atomic<Clock::time_point> m_lastData{Clock::now()};
                std::atomic<bool> m_stalled{false};
        };
    }

    FtpSource::FtpSource(const inst::ftp::Profile& profile, const std::string& path) : m_reader(profile, path, MakeControl()) {}

    void FtpSource::Read(void* buf, u64 offset, size_t size)
    {
        ThrowOnFailure(m_reader.Read(offset, buf, size));
    }

    // The calling thread downloads while a second one writes to storage, so a
    // slow write does not stall the network until the buffer is full.
    void FtpSource::StreamToPlaceholder(std::shared_ptr<nx::ncm::ContentStorage>& contentStorage, NcmContentId ncaId,
        u64 offset, u64 size)
    {
        // The names of the parts mean nothing to the user.
        const std::string part = "part " + std::to_string(++m_parts);
        tin::data::BufferedPlaceholderWriter writer(contentStorage, ncaId, size);
        Progress progress(writer, part);
        std::atomic<bool> stop{false};
        std::exception_ptr writeError;
        const auto pause = [] { std::this_thread::sleep_for(std::chrono::milliseconds(1)); };

        inst::ui::instPage::setInstInfoText("inst.info_page.downloading"_lang + part);
        inst::ui::instPage::setProgressDetailText(Tr("Waiting for the server..."));
        inst::ui::instPage::setInstBarPerc(0);
        std::thread writeThread([&] {
            try {
                while (!stop && !writer.IsPlaceholderComplete()) {
                    if (!writer.CanWriteSegmentToPlaceholder()) {
                        if (!writer.IsBufferDataComplete()) progress.Waiting();
                        pause();
                        continue;
                    }
                    const auto start = Clock::now();
                    const auto before = writer.GetSizeWrittenToPlaceholder();
                    writer.WriteSegmentToPlaceholder();
                    progress.Wrote(static_cast<double>(writer.GetSizeWrittenToPlaceholder() - before), std::chrono::duration<double>(Clock::now() - start).count());
                }
            } catch (...) {
                writeError = std::current_exception();
                stop = true;
            }
        });

        inst::ftp::Status status;
        std::exception_ptr downloadError;
        try {
            status = m_reader.Stream(offset, size, [&](const std::uint8_t* data, std::size_t length) {
                while (!writer.CanAppendData(length)) {
                    if (stop || inst::ui::instPage::isInstallCancelRequested()) return false;
                    progress.Downloading();
                    pause();
                }
                writer.AppendData(const_cast<std::uint8_t*>(data), length);
                progress.Downloading();
                return true;
            });
            while (status.ok && !stop && !writer.IsPlaceholderComplete()) {
                if (inst::ui::instPage::isInstallCancelRequested()) break;
                progress.Installing();
                pause();
            }
        } catch (...) {
            downloadError = std::current_exception();
        }
        stop = true;
        writeThread.join();

        if (inst::ui::instPage::isInstallCancelRequested()) THROW_FORMAT("Installation canceled.");
        // A failed write also stops the download, so it is the actual cause.
        if (writeError) std::rethrow_exception(writeError);
        if (downloadError) std::rethrow_exception(downloadError);
        ThrowOnFailure(status);
        writer.close();
        inst::ui::instPage::setInstBarPerc(100);
        inst::ui::instPage::setProgressDetailText(Tr("Finishing..."));
    }

    void FTPNSP::StreamToPlaceholder(std::shared_ptr<nx::ncm::ContentStorage>& contentStorage, NcmContentId placeholderId)
    {
        const PFS0FileEntry* entry = this->GetFileEntryByNcaId(placeholderId);
        m_source.StreamToPlaceholder(contentStorage, placeholderId, this->GetDataOffset() + entry->dataOffset, entry->fileSize);
    }

    void FTPNSP::BufferData(void* buf, off_t offset, size_t size)
    {
        m_source.Read(buf, offset, size);
    }

    void FTPXCI::StreamToPlaceholder(std::shared_ptr<nx::ncm::ContentStorage>& contentStorage, NcmContentId placeholderId)
    {
        const HFS0FileEntry* entry = this->GetFileEntryByNcaId(placeholderId);
        m_source.StreamToPlaceholder(contentStorage, placeholderId, this->GetDataOffset() + entry->dataOffset, entry->fileSize);
    }

    void FTPXCI::BufferData(void* buf, off_t offset, size_t size)
    {
        m_source.Read(buf, offset, size);
    }
}
