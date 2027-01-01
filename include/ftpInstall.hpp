#pragma once

#include <string>
#include <vector>
#include "util/ftp_client.hpp"
#include "util/ftp_library.hpp"

namespace ftpInstStuff {
    // Title from the offline database, or the file name. UI thread only.
    std::string packageTitle(const std::string& path);

    // Runs on the UI thread and returns when the batch has ended. The result
    // holds the paths of the files that were installed. availableFiles can be
    // added to the queue while the batch is running.
    std::vector<std::string> installFromFtp(const inst::ftp::Profile& profile, const std::vector<inst::ftp::LibraryFile>& files,
        const std::vector<inst::ftp::LibraryFile>& availableFiles, int whereToInstall, bool reinstall);
}
