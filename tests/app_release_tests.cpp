#include "util/app_release.hpp"

#include <iostream>

using namespace inst::update;

namespace {
    int failures = 0;
    void Check(bool ok, const char* what)
    {
        if (ok) return;
        std::cerr << "FAILED: " << what << "\n";
        failures++;
    }

    const std::string kHash(64, 'a');
    std::string Json(const std::string& tag, const std::string& url, const std::string& digest, const std::string& size, const std::string& name = "cyberfoil.nro")
    {
        return R"({"tag_name":")" + tag + R"(","body":"First\r\nSecond","assets":[{"name":"other.zip"},{"name":")" + name +
            R"(","browser_download_url":")" + url + R"(","digest":")" + digest + R"(","size":)" + size + "}]}";
    }
}

int main()
{
    Check(IsNewer("1.6.0", "1.5.1") && IsNewer("v1.10", "1.9.9") && IsNewer("2", "1.9") && IsNewer("1.6.1", "1.6"), "newer versions");
    Check(!IsNewer("1.5.1", "1.5.1") && !IsNewer("1.6", "1.6.0") && !IsNewer("1.5", "1.5.1"), "same or older versions");
    Check(!IsNewer("", "1.0") && !IsNewer("2.", "1.0") && !IsNewer("2.0-beta", "1.0") && !IsNewer("9", "test"), "unreadable versions");

    const std::string url = "https://github.com/me/app/releases/download/v1.6.0/cyberfoil.nro", digest = "sha256:" + kHash;
    const auto release = ParseRelease(Json("v1.6.0", url, digest, "15000000"), "me/app");
    Check(release && release->version == "1.6.0" && release->url == url && release->sha256 == kHash && release->size == 15000000 && release->notes == "First\nSecond", "a complete release");
    Check(!ParseRelease(Json("v1.6.0", url, digest, "15000000"), "you/app"), "another repository");
    Check(!ParseRelease(Json("v1.6.0", "http://github.com/me/app/releases/download/x", digest, "15000000"), "me/app"), "unencrypted download");
    Check(!ParseRelease(Json("v1.6.0", url, "", "15000000"), "me/app") && !ParseRelease(Json("v1.6.0", url, "sha256:12", "15000000"), "me/app"), "missing checksum");
    Check(!ParseRelease(Json("v1.6.0", url, digest, "10"), "me/app") && !ParseRelease(Json("v1.6.0", url, digest, "-1"), "me/app"), "impossible size");
    Check(!ParseRelease(Json("v1.6.0", url, digest, "15000000", "app.zip"), "me/app"), "no app in the release");
    Check(!ParseRelease(Json("nightly", url, digest, "15000000"), "me/app"), "a tag that is no version");
    Check(!ParseRelease("", "me/app") && !ParseRelease("[]", "me/app") && !ParseRelease(R"({"message":"Not Found"})", "me/app"), "other answers");
    if (!failures) std::cout << "App release tests passed\n";
    return failures ? 1 : 0;
}
