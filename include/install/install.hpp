/*
Copyright (c) 2017-2018 Adubbz

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/

#pragma once

extern "C"
{
#include <switch/services/fs.h>
}

#include <memory>
#include <tuple>
#include <vector>

#include "install/simple_filesystem.hpp"
#include "data/byte_buffer.hpp"

#include "install/file_contents.hpp"
#include "nx/content_meta.hpp"
#include "nx/ipc/tin_ipc.h"

namespace tin::install
{
    class Install
    {
        protected:
            const NcmStorageId m_destStorageId;
            bool m_ignoreReqFirmVersion = false;
            bool m_declinedValidation = false;
            bool m_replaceExisting = false;
            ExtraChoice m_extras;

            std::vector<nx::ncm::ContentMeta> m_contentMeta;
            std::vector<NcmContentId> m_sessionInstalledNcas;
            std::vector<tin::data::ByteBuffer> m_pendingContentMeta;
            struct MetaBackup {
                NcmContentMetaKey key;
                bool existed;
                std::vector<u8> data;
            };
            std::vector<MetaBackup> m_metaBackups;
            bool m_committed = false;
            void RollbackContentMeta() noexcept;

            Install(NcmStorageId destStorageId, bool ignoreReqFirmVersion);

            virtual std::vector<std::tuple<nx::ncm::ContentMeta, NcmContentInfo>> ReadCNMT() = 0;
            bool IsSessionInstalledNca(const NcmContentId& ncaId) const;
            void TrackSessionInstalledNca(const NcmContentId& ncaId);
            void CleanupSessionInstalledNcas();
            // Throws unless the user wants to install the file anyway.
            void AskInvalidSignature(const NcmContentId& ncaId);
            void LeaveOutExtras(std::vector<std::tuple<nx::ncm::ContentMeta, NcmContentInfo>>& titles);

            virtual void InstallContentMetaRecords(tin::data::ByteBuffer& installContentMetaBuf, int i);
            virtual void InstallApplicationRecord(int i);
            virtual void InstallTicketCert() = 0;
            virtual void InstallNCA(const NcmContentId &ncaId) = 0;

        public:
            virtual ~Install();
            // Downloads content again that is already installed. The installed copy
            // stays in place until the new one is complete.
            void ReplaceExisting(bool replace) { m_replaceExisting = replace; }
            // Which extras to install when the file also contains the game.
            void ChooseExtras(const ExtraChoice& extras) { m_extras = extras; }

            virtual void Prepare();
            virtual void Begin();

            int GetTitleCount() const { return static_cast<int>(m_contentMeta.size()); }
            virtual u64 GetTitleId(int i = 0);
            virtual NcmContentMetaType GetContentMetaType(int i = 0);
    };
}
