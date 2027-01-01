#include "util/ftp_queue.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>

using namespace inst::ftp;

namespace {
    int failures = 0;
    void Check(bool ok, const std::string& name)
    {
        std::cout << (ok ? "ok   " : "FAIL ") << name << "\n";
        if (!ok) failures++;
    }
    std::string Names(const std::vector<QueuedFile>& files)
    {
        std::string text;
        for (const auto& item : files) text += item.file.path + (item.nand ? "N" : "") + (item.reinstall ? "R" : "") + " ";
        return text;
    }
}

int main()
{
    SavedQueue queue{"nas.example", 2121, "someone", {
        {{"/z.nsp", true, 5000000000ull, ""}, false, false},
        {{"/a [v0].nsz", false, 0, ""}, true, false},
        {{"/tab\there.xci", true, 7, ""}, false, true, false, true}}};
    const std::string text = SerializeQueue(queue);
    SavedQueue read;
    Check(ParseQueue(text, read) && SerializeQueue(read) == text, "the queue is read back unchanged");
    Check(Names(read.files) == "/z.nsp /a [v0].nszN /tab\there.xciR ", "the order and choices are kept");
    Check(read.files[0].file.size == 5000000000ull && !read.files[1].file.hasSize, "sizes above 4 GB and unknown sizes");
    Check(read.files[0].xciUpdate && read.files[0].xciDlc && !read.files[2].xciUpdate && read.files[2].xciDlc, "extras in XCI files");
    bool rejected = true;
    for (std::size_t length = 0; length < text.size(); length++) rejected = rejected && !ParseQueue(text.substr(0, length), read);
    Check(rejected, "a cut off file is rejected at every length");
    Check(!ParseQueue("cyberfoil-ftp-queue 2" + text.substr(text.find('\n')), read), "an unknown version is rejected");

    Profile profile;
    profile.host = "nas.example";
    profile.port = 2121;
    profile.username = "someone";
    Check(QueueMatches(queue, profile), "same server");
    profile.username = "other";
    Check(!QueueMatches(queue, profile) && !QueueMatches({}, {}), "another account, and no server");

    std::vector<QueuedFile> files = {queue.files[1]};
    AppendQueue(files, queue.files);
    Check(Names(files) == "/a [v0].nszN /z.nsp /tab\there.xciR ", "appending skips what is there");

    const std::string path = (std::filesystem::temp_directory_path() / "cyberfoil-queue-test.txt").string();
    Check(SaveQueue(queue, path) && SaveQueue(queue, path) && LoadQueue(read, path) && SerializeQueue(read) == text, "saving replaces the file");
    std::filesystem::rename(path, path + ".bak");
    std::ofstream(path + ".tmp") << text.substr(0, 40);
    Check(LoadQueue(read, path) && SerializeQueue(read) == text, "an interrupted save leaves the old queue");
    queue.files.clear();
    Check(SaveQueue(queue, path) && !LoadQueue(read, path), "an empty queue removes every copy");
    Check(SaveQueue(queue, path), "removing twice is fine");
    return failures == 0 ? 0 : 1;
}
