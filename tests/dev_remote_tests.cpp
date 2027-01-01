// The server of the test build, driven by the real tools/switch.pl.
#include "util/dev_remote_server.hpp"

#include <arpa/inet.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <mutex>

namespace {
    int failures = 0;
    void Check(bool ok, const char* what)
    {
        if (ok) return;
        std::cerr << "FAILED: " << what << "\n";
        failures++;
    }
    int Tool(const std::string& arguments)
    {
        return std::system(("SWITCH_IP=127.0.0.1 SWITCH_PORT=28790 perl ../tools/switch.pl " + arguments + " > /dev/null 2>&1").c_str());
    }
}

int main(int, char** argv)
{
    const std::string shot = std::string(argv[1]) + ".png";
    std::vector<std::uint8_t> picture(1500000);
    for (std::size_t i = 0; i < picture.size(); i++) picture[i] = static_cast<std::uint8_t>(i * 31 + i / 257);
    std::mutex mutex;
    std::string seen;
    std::size_t loaded = 0;
    const auto command = [&](const std::string& name, const std::string& arguments) -> inst::dev::Reply {
        std::lock_guard lock(mutex);
        seen += name + "(" + arguments + ")";
        if (name == "SHOT") return {true, "png", picture};
        if (name == "PING") return {true, "done up 1s", {}};
        if (name == "QUIT") return {false, "busy", {}};
        return {};
    };
    const auto load = [&](const std::string&, std::size_t size, const inst::dev::Server::Read& read) -> inst::dev::Reply {
        std::vector<char> data(size);
        loaded = read(data.data(), size);
        return {loaded == size, "done", {}};
    };

    inst::dev::Server server;
    Check(!server.Start(28790, 0, command, load), "no server without a known computer");
    Check(server.Start(28790, inet_addr("127.0.0.1"), command, load), "start");
    Check(Tool("press down*2 a then hold up 30 then text my game then shot " + shot) == 0, "joined commands");
    Check(seen == "PRESS(DOWN)PRESS(DOWN)PRESS(A)PRESS(UP 30)TEXT(my game)SHOT()", "commands arrive in order");
    std::ifstream file(shot, std::ios::binary);
    const std::vector<char> saved((std::istreambuf_iterator<char>(file)), {});
    Check(saved.size() == picture.size() && std::equal(saved.begin(), saved.end(), picture.begin(),
        [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; }), "screenshot is unchanged");
    Check(Tool("quit") != 0, "errors reach the caller");
    Check(Tool("ping") == 0, "server goes on after an error");
    seen.clear();
    for (int i = 0; i < 2; i++)
        Check(std::system("perl -MIO::Socket::INET -e '$s=IO::Socket::INET->new(PeerAddr=>\"127.0.0.1:28790\");"
            "print $s \"#7 PRESS A\\n\"; $s->flush; $_=<$s>; exit(/^OK/?0:1)'") == 0, "numbered command is answered");
    Check(seen == "PRESS(A)", "a command sent again is not repeated");
    // The address comes from a file here, as in normal use.
    std::filesystem::create_directories(shot + ".d/build/dev");
    std::ofstream(shot + ".d/build/dev/switch-ip") << "127.0.0.1\n";
    std::ofstream(shot + ".d/cyberfoil-dev.nro", std::ios::binary) << std::string(3000000, 'n') << "\nend";
    const auto tool = std::filesystem::absolute("../tools/switch.pl").string();
    Check(std::system(("cd " + shot + ".d && SWITCH_PORT=28790 perl " + tool + " load > /dev/null 2>&1").c_str()) == 0, "load with a saved address");
    Check(loaded == 3000004, "load sends the whole build");
    // An upload cut short by the client, then a whole file.
    Check(std::system("perl -MIO::Socket::INET -e '$s=IO::Socket::INET->new(PeerAddr=>\"127.0.0.1:28790\");"
        "print $s \"LOAD 5000\\n\",\"x\"x100; close $s'") == 0, "short upload sent");
    Check(std::system("perl -MIO::Socket::INET -e '$s=IO::Socket::INET->new(PeerAddr=>\"127.0.0.1:28790\");"
        "print $s \"LOAD 20000000\\n\",\"x\"x20000000; $s->flush; $_=<$s>; exit(/^OK 0 done/?0:1)'") == 0, "upload");
    Check(loaded == 20000000, "whole upload received");
    server.Stop();

    seen.clear();
    Check(server.Start(28790, inet_addr("10.1.2.3"), command, load), "restart");
    Check(Tool("ping") != 0 && seen.empty(), "other computers are refused");
    server.Stop();
    if (!failures) std::cout << "dev remote tests passed\n";
    return failures ? 1 : 0;
}
