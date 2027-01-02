#include "util/title_update.hpp"

#include <stdexcept>
#include <string>
#include <vector>
#include <switch.h>
extern "C" {
#include "nx/ipc/ns_ext.h"
}
#include "util/error.hpp"

namespace inst::title {
    namespace {
        void Require(Result rc, const char* action)
        {
            if (R_SUCCEEDED(rc)) return;
            char code[16];
            std::snprintf(code, sizeof(code), "0x%x", rc);
            throw std::runtime_error(std::string(action) + " failed (" + code + ").");
        }

        struct Database {
            NcmContentMetaDatabase db{};
            bool open = false;
            explicit Database(NcmStorageId storage) { open = R_SUCCEEDED(ncmOpenContentMetaDatabase(&db, storage)); }
            ~Database() { if (open) ncmContentMetaDatabaseClose(&db); }
            std::vector<NcmContentMetaKey> Updates(std::uint64_t game)
            {
                std::vector<NcmContentMetaKey> keys(16);
                s32 total = 0, written = 0;
                if (!open || R_FAILED(ncmContentMetaDatabaseList(&db, &total, &written, keys.data(), keys.size(), NcmContentMetaType_Patch, game, 0, UINT64_MAX, NcmContentInstallType_Full))) written = 0;
                keys.resize(written);
                return keys;
            }
        };

        bool IsNewer(const NcmContentMetaKey& key, std::uint32_t version) { return key.type == NcmContentMetaType_Patch && key.version > version; }

        void Delete(NcmStorageId storage, std::uint64_t game, std::uint32_t version)
        {
            Database database(storage);
            for (const auto& key : database.Updates(game)) {
                if (!IsNewer(key, version)) continue;
                std::vector<NcmContentId> ids;
                std::vector<NcmContentInfo> infos(64);
                for (s32 written = 0, offset = 0; R_SUCCEEDED(ncmContentMetaDatabaseListContentInfo(&database.db, &written, infos.data(), infos.size(), &key, offset)) && written > 0; offset += written)
                    for (s32 i = 0; i < written; i++) ids.push_back(infos[i].content_id);
                Require(ncmContentMetaDatabaseRemove(&database.db, &key), "Removing the update");
                Require(ncmContentMetaDatabaseCommit(&database.db), "Removing the update");
                // Its data, unless another title uses it as well.
                NcmContentStorage contents{};
                if (ids.empty() || R_FAILED(ncmOpenContentStorage(&contents, storage))) continue;
                std::vector<u8> unused(ids.size());
                if (R_SUCCEEDED(ncmContentMetaDatabaseLookupOrphanContent(&database.db, reinterpret_cast<bool*>(unused.data()), ids.data(), ids.size())))
                    for (std::size_t i = 0; i < ids.size(); i++) if (unused[i]) ncmContentStorageDelete(&contents, &ids[i]);
                ncmContentStorageClose(&contents);
            }
        }
    }

    void RemoveNewerUpdates(std::uint64_t game, std::uint32_t version)
    {
        bool present = false, newer = false;
        for (const auto storage : {NcmStorageId_SdCard, NcmStorageId_BuiltInUser})
            for (const auto& key : Database(storage).Updates(game)) {
                present = present || key.version == version;
                newer = newer || IsNewer(key, version);
            }
        if (!newer) return;
        if (!present) throw std::runtime_error("The older update is not installed, so the newer one was kept.");

        // The list the home menu starts the game from. It still names the update.
        std::vector<ContentStorageRecord> before(256), after;
        u32 count = 0;
        Require(nsListApplicationRecordContentMeta(0, game, before.data(), before.size() * sizeof(ContentStorageRecord), &count), "Reading the game record");
        before.resize(count);
        for (const auto& record : before) if (!IsNewer(record.metaRecord, version)) after.push_back(record);
        if (after.empty()) throw std::runtime_error("The game record is not as expected, so the newer update was kept.");
        Require(nsDeleteApplicationRecord(game), "Changing the game record");
        Result rc = nsPushApplicationRecord(game, NsApplicationRecordType_Installed, after.data(), after.size());
        if (R_FAILED(rc)) {
            LOG_DEBUG("Could not push the record: 0x%x\n", rc);
            nsPushApplicationRecord(game, NsApplicationRecordType_Installed, before.data(), before.size());
            Require(rc, "Changing the game record");
        }
        for (const auto storage : {NcmStorageId_SdCard, NcmStorageId_BuiltInUser}) Delete(storage, game, version);
    }

    bool IsGameRunning()
    {
        // Started in place of a game, this app is the only one.
        if (appletGetAppletType() == AppletType_Application || appletGetAppletType() == AppletType_SystemApplication) return false;
        bool running = false;
        if (R_FAILED(nsInitialize())) return false;
        if (R_FAILED(nsIsAnyApplicationRunning(&running))) running = false;
        nsExit();
        return running;
    }
}
