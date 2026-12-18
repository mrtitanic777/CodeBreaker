// One console of the P2P test (run_p2p_test.py starts two of them against a test server and drives them over stdin /
// stdout): the live client signed in as one player, with live/game.h started, commands one per line:
//   signin <n>                    sign user 0 in as player n (XUID 0x0009000000000000 + n)
//   game                          start the game-data thread; every datagram received is counted
//   create <sid> / join <sid>     the game session (16 hex digits): host creates, the other joins it
//   send <peer n> <count> <ms>    sends <count> datagrams "SEQ<i>" to player <peer n>, one every <ms>
//   stats                         STATS relaySent relayRecv directSent directRecv received direct(0/1) port
//   block <0|1>                   drops every direct packet (a path that stopped working)
//   forge <port> <from n> <to n>  sends forged direct packets (wrong tag) from this process to 127.0.0.1:<port>
//   replay <peer n>               sends the last direct packet to player <peer n> again, byte for byte (a replay)
//   quit                          live::Stop, game::Stop and a plain return from main (the exit code is the test's)
// Every command answers with one line starting with OK or FAIL.
#include "live/client.h"
#include "live/game.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace
{
    uint64_t Xuid(int n) { return 0x0009000000000000ull + uint64_t(n); }
    std::atomic<uint64_t> g_received = 0, g_forged = 0;
    int g_self = 0;

    void Forge(uint16_t port, uint64_t from, uint64_t to)
    {
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(port);
        inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
        auto put64 = [](std::vector<uint8_t>& p, size_t at, uint64_t v) {
            for (int i = 0; i < 8; i++)
                p[at + i] = uint8_t(v >> (56 - i * 8));
        };
        // "XG02": destination, source, ports, payload FORGED, a tag that is not the pair's HMAC
        std::vector<uint8_t> data(24 + 6 + 8, 0xAB);
        std::memcpy(data.data(), "XG02", 4);
        put64(data, 4, to);
        put64(data, 12, from);
        std::memcpy(data.data() + 24, "FORGED", 6);
        sendto(s, reinterpret_cast<const char*>(data.data()), int(data.size()), 0, reinterpret_cast<sockaddr*>(&a),
               sizeof(a));
        // "XP01" probe with a bad tag: must not be answered or start a direct path
        std::vector<uint8_t> probe(37, 0xCD);
        std::memcpy(probe.data(), "XP01", 4);
        probe[4] = 1; // an answer: would make a path direct if it were believed
        put64(probe, 5, from);
        put64(probe, 13, to);
        sendto(s, reinterpret_cast<const char*>(probe.data()), int(probe.size()), 0, reinterpret_cast<sockaddr*>(&a),
               sizeof(a));
        closesocket(s);
    }
}

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 2)
        return 2;
    live::Config config;
    config.host = "127.0.0.1";
    config.port = uint16_t(std::atoi(argv[1]));
    config.client = "p2p_client_test";
    config.titleId = 0x4D5307E6;
    config.voiceDevices = false;
    live::Start(config);
    if (!live::Connect())
    {
        std::printf("FAIL no server\n");
        return 1;
    }
    std::string line;
    while (std::getline(std::cin, line))
    {
        std::istringstream in(line);
        std::string cmd;
        in >> cmd;
        if (cmd == "signin")
        {
            int n = 0;
            in >> n;
            g_self = n;
            const auto error = live::SignIn(0, Xuid(n), "P" + std::to_string(n));
            std::printf(error ? "FAIL %s\n" : "OK\n", error ? error->c_str() : "");
        }
        else if (cmd == "game")
        {
            live::game::Start([](uint64_t, uint64_t, uint16_t, uint16_t, const std::vector<uint8_t>& data) {
                if (data.size() >= 6 && std::memcmp(data.data(), "FORGED", 6) == 0)
                    g_forged++;
                else
                    g_received++;
            });
            std::printf("OK\n");
        }
        else if (cmd == "create" || cmd == "join")
        {
            std::string sid;
            in >> sid;
            const uint64_t id = std::stoull(sid, nullptr, 16);
            const auto error = cmd == "create" ? live::CreateGameSession(0, id, 0, 8, 0)
                                               : live::JoinGameSession(0, id, { Xuid(g_self) });
            std::printf(error ? "FAIL %s\n" : "OK\n", error ? error->c_str() : "");
        }
        else if (cmd == "send")
        {
            int peer = 0, count = 0, ms = 0;
            in >> peer >> count >> ms;
            bool ok = true;
            for (int i = 0; i < count; i++)
            {
                const std::string payload = "SEQ" + std::to_string(i);
                ok = live::game::Send(0, live::game::AddressHandle(Xuid(peer)), 2000, 1000,
                                      reinterpret_cast<const uint8_t*>(payload.data()), payload.size()) && ok;
                std::this_thread::sleep_for(std::chrono::milliseconds(ms));
            }
            std::printf(ok ? "OK\n" : "FAIL send\n");
        }
        else if (cmd == "stats")
        {
            const auto s = live::game::GetStats();
            bool direct = false;
            for (const auto& p : live::game::Peers())
                direct = direct || p.direct;
            std::printf("OK STATS %llu %llu %llu %llu %llu %d %u %llu %llu\n", (unsigned long long)s.relaySent,
                        (unsigned long long)s.relayReceived, (unsigned long long)s.directSent,
                        (unsigned long long)s.directReceived, (unsigned long long)g_received.load(), direct ? 1 : 0,
                        unsigned(live::game::LocalPort()), (unsigned long long)g_forged.load(), (unsigned long long)s.replayDropped);
        }
        else if (cmd == "block")
        {
            int on = 0;
            in >> on;
            live::game::SetDirectBlocked(on != 0);
            std::printf("OK\n");
        }
        else if (cmd == "forge")
        {
            int port = 0, from = 0, to = 0;
            in >> port >> from >> to;
            WSADATA wsa;
            WSAStartup(MAKEWORD(2, 2), &wsa);
            Forge(uint16_t(port), Xuid(from), Xuid(to));
            std::printf("OK\n");
        }
        else if (cmd == "replay")
        {
            int peer = 0;
            in >> peer;
            std::printf(live::game::ReplayLastDirect(Xuid(peer)) ? "OK\n" : "FAIL no direct packet to replay\n");
        }
        else if (cmd == "quit")
            break;
        else
            std::printf("FAIL unknown command\n");
    }
    live::game::Stop();
    live::Stop();
    return 0; // a plain return: its exit code is part of the test
}
