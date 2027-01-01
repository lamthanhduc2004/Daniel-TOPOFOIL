#pragma once

#include <string>
#include <vector>
#include "util/ftp_library.hpp"

// The files that still have to be installed, kept on the SD card so that the
// queue survives a cancellation, a crash, or closing the app.
namespace inst::ftp {
    struct QueuedFile {
        LibraryFile file;
        bool nand = false;      // Otherwise the SD card.
        bool reinstall = false;
        bool xciUpdate = true;  // What to install of the extras in an XCI file.
        bool xciDlc = true;
    };

    // Belongs to one server and account; the password is not part of it.
    struct SavedQueue {
        std::string host;
        int port = 21;
        std::string username;
        std::vector<QueuedFile> files; // In the order of installation.
    };

    bool QueueMatches(const SavedQueue& queue, const Profile& profile);
    // Appends the files that are not in the list yet.
    void AppendQueue(std::vector<QueuedFile>& files, const std::vector<QueuedFile>& more);

    std::string SerializeQueue(const SavedQueue& queue);
    // Rejects unknown versions and incomplete files.
    bool ParseQueue(const std::string& text, SavedQueue& queue);

    std::string QueuePath();
    // An empty queue removes the file.
    bool SaveQueue(const SavedQueue& queue, const std::string& file = QueuePath());
    bool LoadQueue(SavedQueue& queue, const std::string& file = QueuePath());
}
