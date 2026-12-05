// Client-level test of live/client.h's content calls (ContentTitleUpdate, ContentOffers, ContentOfferInfo,
// ContentPurchase, ContentGetLink, ContentLicenses) against a running ports server (XboxLIVEServer: XboxLIVE.exe ports
// --port <port> --data <file> --content <folder> --content-port <cport>), and the download the link is for: HTTP with
// a Range resume and the SHA-256 check.
//   content_client_test.exe <port> <content-title-id-hex> <expected-tu-version>
// (run_content_test.py makes the packages, builds, starts the server and runs this.)
#include "live/client.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>

namespace
{
    int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                                                              \
    do                                                                                                           \
    {                                                                                                            \
        g_checks++;                                                                                              \
        if (!(cond))                                                                                             \
        {                                                                                                        \
            g_failures++;                                                                                        \
            std::printf("FAIL line %d: %s\n", __LINE__, #cond);                                                  \
        }                                                                                                        \
    } while (0)

    uint64_t Xuid(int n) { return 0x0009000000000000ull + uint64_t(n); }

    std::string Sha256Hex(const std::vector<uint8_t>& data)
    {
        BCRYPT_ALG_HANDLE alg = nullptr;
        uint8_t out[32] = {};
        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
            return {};
        BCryptHash(alg, nullptr, 0, PUCHAR(data.data()), ULONG(data.size()), out, 32);
        BCryptCloseAlgorithmProvider(alg, 0);
        std::string s;
        for (uint8_t b : out)
            s += std::format("{:02x}", b);
        return s;
    }

    // GET `url` (http://host:port/path), from `from` (a Range request when > 0), stopping after `stopAfter` body bytes when
    // that is not 0 (an interrupted download). Returns the status and the body bytes.
    struct Http
    {
        int status = 0;
        std::vector<uint8_t> body;
        std::string contentRange;
    };

    Http Get(const std::string& url, uint64_t from, size_t stopAfter)
    {
        Http out;
        const std::string rest = url.substr(7);
        const size_t slash = rest.find('/');
        const std::string hostPort = rest.substr(0, slash), path = rest.substr(slash);
        const size_t colon = hostPort.rfind(':');
        const std::string host = hostPort.substr(0, colon), port = hostPort.substr(colon + 1);
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        if (getaddrinfo(host.c_str(), port.c_str(), &hints, &res) != 0)
            return out;
        SOCKET s = socket(res->ai_family, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET || connect(s, res->ai_addr, int(res->ai_addrlen)) != 0)
        {
            freeaddrinfo(res);
            return out;
        }
        freeaddrinfo(res);
        std::string request = std::format("GET {} HTTP/1.1\r\nHost: {}\r\nConnection: close\r\n", path, hostPort);
        if (from)
            request += std::format("Range: bytes={}-\r\n", from);
        request += "\r\n";
        send(s, request.data(), int(request.size()), 0);
        std::string head;
        std::vector<uint8_t> all;
        char buf[16384];
        size_t headEnd = std::string::npos;
        for (;;)
        {
            const int n = recv(s, buf, sizeof buf, 0);
            if (n <= 0)
                break;
            all.insert(all.end(), buf, buf + n);
            if (headEnd == std::string::npos)
            {
                const std::string text(all.begin(), all.end());
                headEnd = text.find("\r\n\r\n");
            }
            if (headEnd != std::string::npos && stopAfter && all.size() >= headEnd + 4 + stopAfter)
                break;
        }
        closesocket(s);
        if (headEnd == std::string::npos)
            return out;
        head.assign(all.begin(), all.begin() + long(headEnd));
        out.status = std::atoi(head.c_str() + head.find(' ') + 1);
        const size_t cr = head.find("Content-Range: ");
        if (cr != std::string::npos)
            out.contentRange = head.substr(cr + 15, head.find("\r\n", cr) - cr - 15);
        out.body.assign(all.begin() + long(headEnd) + 4, all.end());
        if (stopAfter && out.body.size() > stopAfter)
            out.body.resize(stopAfter);
        return out;
    }

    bool Contains(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }
}

int main(int argc, char** argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 4)
        return 2;
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    const uint32_t title = uint32_t(std::strtoul(argv[2], nullptr, 16));
    const uint32_t tuVersion = uint32_t(std::atoi(argv[3]));
    live::Config config;
    config.host = "127.0.0.1";
    config.port = uint16_t(std::atoi(argv[1]));
    config.client = "content_client_test";
    config.titleId = title;
    config.voiceDevices = false;
    live::Start(config);
    if (!live::Connect())
    {
        std::printf("FAIL: no server on port %s\n", argv[1]);
        return 1;
    }
    if (const auto error = live::SignIn(0, Xuid(1), "Alice"))
    {
        std::printf("FAIL: sign-in: %s\n", error->c_str());
        return 1;
    }

    // ---- title update ----
    std::string error = "x";
    auto update = live::ContentTitleUpdate(0, title, 0, 1, 0xFFFFFFFF, &error);
    CHECK(update && error.empty());
    CHECK(update && update->kind == "tu" && update->titleId == title && update->version == tuVersion);
    CHECK(update && update->port != 0 && update->path.rfind("/content/", 0) == 0 && update->size > 0x1000);
    CHECK(update && update->sha256.size() == 64);
    auto upToDate = live::ContentTitleUpdate(0, title, 0, tuVersion, 0xFFFFFFFF, &error);
    CHECK(!upToDate && error.empty());
    auto tuLink = update ? live::ContentLinkOf(*update) : std::nullopt;
    CHECK(tuLink && tuLink->url.rfind("http://127.0.0.1:", 0) == 0);

    // ---- offers ----
    auto offers = live::ContentOffers(0, title, "dlc", &error);
    CHECK(offers && offers->size() == 2); // the free one and the priced one (a hidden one is not listed)
    live::ContentOffer free{}, priced{};
    if (offers)
        for (const auto& o : *offers)
        {
            CHECK(o.kind == "dlc" && o.titleId == title && !o.owned);
            (o.points == 0 ? free : priced) = o;
        }
    CHECK(free.offer != 0 && free.name == "Free Map Pack" && free.size > 0x1000);
    CHECK(priced.offer != 0 && priced.points == 400);
    auto tuOffers = live::ContentOffers(0, title, "tu", &error);
    CHECK(tuOffers && !tuOffers->empty());
    auto none = live::ContentOffers(0, 0x11223344, "dlc", &error);
    CHECK(none && none->empty());
    std::vector<uint8_t> thumbnail;
    auto info = live::ContentOfferInfo(0, free.offer, &thumbnail, &error);
    CHECK(info && info->offer == free.offer && info->sha256 == free.sha256 && !thumbnail.empty());
    CHECK(!live::ContentOfferInfo(0, 0x5800000000000001ull, nullptr, &error) && Contains(error, "no such offer"));

    // ---- licenses and purchase ----
    auto links = live::ContentGetLink(0, free.offer, &error);
    CHECK(!links && Contains(error, "not licensed"));
    bool purchased = false;
    auto bought = live::ContentPurchase(0, priced.offer, &purchased, &error);
    CHECK(!bought && Contains(error, "payment required"));
    bought = live::ContentPurchase(0, free.offer, &purchased, &error);
    CHECK(bought && purchased && bought->owned && bought->port != 0 && !bought->path.empty());
    bought = live::ContentPurchase(0, free.offer, &purchased, &error); // again: kept, not new
    CHECK(bought && !purchased);
    auto licenses = live::ContentLicenses(0, &error);
    CHECK(licenses && licenses->size() == 1 && licenses->front().offer == free.offer && licenses->front().available);
    // another account does not hold it
    CHECK(!live::SignIn(1, Xuid(2), "Bob"));
    CHECK(!live::ContentGetLink(1, free.offer, &error) && Contains(error, "not licensed"));
    auto bobOffers = live::ContentOffers(1, title, "dlc", &error);
    CHECK(bobOffers && !bobOffers->front().owned);
    auto bobLicenses = live::ContentLicenses(1, &error);
    CHECK(bobLicenses && bobLicenses->empty());

    // ---- the link, the download, the resume and the hash ----
    auto link = live::ContentGetLink(0, free.offer, &error);
    CHECK(link && link->offer == free.offer && link->size == free.size && link->sha256 == free.sha256);
    CHECK(link && link->titleId == title && link->name == "Free Map Pack");
    if (link)
    {
        const size_t cut = 0x2345;
        Http first = Get(link->url, 0, cut); // an interrupted download
        CHECK(first.status == 200 && first.body.size() == cut);
        Http rest = Get(link->url, cut, 0); // resumed with a Range
        CHECK(rest.status == 206 && !rest.contentRange.empty());
        CHECK(rest.body.size() == link->size - cut);
        std::vector<uint8_t> whole = first.body;
        whole.insert(whole.end(), rest.body.begin(), rest.body.end());
        CHECK(whole.size() == link->size);
        CHECK(Sha256Hex(whole) == link->sha256);
        CHECK(whole.size() > 4 && std::memcmp(whole.data(), "LIVE", 4) == 0);
        // a tampered link is refused
        std::string bad = link->url;
        size_t mac = bad.find("/content/") + 9; // offer / XUID / expiry / MAC / name
        for (int i = 0; i < 3; i++)
            mac = bad.find('/', mac) + 1;
        bad[mac] = bad[mac] == '0' ? '1' : '0';
        Http denied = Get(bad, 0, 0);
        CHECK(denied.status >= 400);
    }
    if (tuLink)
    {
        Http tu = Get(tuLink->url, 0, 0);
        CHECK(tu.status == 200 && tu.body.size() == tuLink->size && Sha256Hex(tu.body) == tuLink->sha256);
    }

    live::SignOut(0);
    live::SignOut(1);
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    live::Stop();
    return g_failures ? 1 : 0;
}
