#pragma once

#include <memory>
#include <string>
#include "install/nsp.hpp"
#include "install/xci.hpp"
#include "util/ftp_client.hpp"

namespace tin::install
{
    // One package file on an FTP server, shared by the NSP and XCI readers.
    // Errors and cancellation are reported as exceptions.
    class FtpSource
    {
        public:
            FtpSource(const inst::ftp::Profile& profile, const std::string& path);

            void Read(void* buf, u64 offset, size_t size);
            void StreamToPlaceholder(std::shared_ptr<nx::ncm::ContentStorage>& contentStorage, NcmContentId ncaId,
                u64 offset, u64 size);
        private:
            inst::ftp::RangeReader m_reader;
            int m_parts = 0;
    };

    class FTPNSP : public nsp::NSP
    {
        public:
            FTPNSP(const inst::ftp::Profile& profile, const std::string& path) : m_source(profile, path) {}

            virtual void StreamToPlaceholder(std::shared_ptr<nx::ncm::ContentStorage>& contentStorage, NcmContentId placeholderId) override;
            virtual void BufferData(void* buf, off_t offset, size_t size) override;
        private:
            FtpSource m_source;
    };

    class FTPXCI : public xci::XCI
    {
        public:
            FTPXCI(const inst::ftp::Profile& profile, const std::string& path) : m_source(profile, path) {}

            virtual void StreamToPlaceholder(std::shared_ptr<nx::ncm::ContentStorage>& contentStorage, NcmContentId placeholderId) override;
            virtual void BufferData(void* buf, off_t offset, size_t size) override;
        private:
            FtpSource m_source;
    };
}
