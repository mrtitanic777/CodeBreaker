// The live client (live/client.h): a background thread owns the socket and reads lines; requests are written under a
// lock and wait for their reply on a condition variable.

#include "live/client.h"
#include "live/game.h"
#include "live/voice.h"

#include "log.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <subauth.h>
#define SECURITY_WIN32
#define SCHANNEL_USE_BLACKLISTS // schannel.h: SCH_CREDENTIALS (Windows 10 1809 and later)
#include <sspi.h>
#include <schannel.h>
#include <wincrypt.h>
#include <bcrypt.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <condition_variable>
#include <deque>
#include <cctype>
#include <cstring>
#include <format>
#include <fstream>
#include <sstream>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

using json = nlohmann::json;

#pragma comment(lib, "secur32.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "bcrypt.lib")

namespace live
{
    namespace
    {
        constexpr auto kRequestTimeout = std::chrono::seconds(3);
        constexpr auto kRetryDelay = std::chrono::seconds(3);
        constexpr auto kConnectTimeout = std::chrono::seconds(4);
        constexpr uint32_t kMaxUsers = 4;

        struct UserState
        {
            bool wanted = false;   // signed in by the runtime (to sign in again after a reconnect)
            bool signedIn = false; // the server accepted it on this connection
            // Kept offline (owner, 2026-10-16: as a console, no automatic sign-in): its sign-in found no server, the
            // connection dropped, or the account signed in elsewhere. Only SignIn or Reconnect sign it in again.
            bool held = false;
            bool pending = false; // SignIn / Reconnect is signing it in (the connection thread leaves it alone)
            uint64_t xuid = 0;
            std::string gamertag;
            std::array<uint8_t, 8> voiceToken{}; // the signin reply's (UDP voice packets)
            PublicProfile profile;
            std::vector<TitleSummary> titles; // published after each sign-in (Compare Games)
            uint32_t titleId = 0;
            std::string title, rich;
            std::vector<Friend> friends;
            std::vector<Message> messages;
            std::optional<Party> party;
            std::vector<Chat> chats;
            std::string channel = "party";
            std::array<uint8_t, 16> onlineKey{}; // SetOnlineKey (console_proof)
        };

        // ---- TLS (Windows Schannel; the server's protocol document, not in this repository, "Encryption") ----
        // One session at a time (one connection). Encrypt / Decrypt calls are serialised by `mutex` (never held while
        // blocking on the socket); the send side is also under State::sendMutex, the receive side is the read thread's.
        struct TlsSession
        {
            std::atomic<bool> active = false;
            bool haveCred = false, haveCtx = false;
            CredHandle cred{};
            CtxtHandle ctx{};
            SecPkgContext_StreamSizes sizes{};
            std::string raw;   // received, not yet decrypted
            std::string plain; // decrypted, not yet returned
            std::mutex mutex;
        };

        enum class TlsResult { Ok, NotTls, Failed };

        void TlsReset(TlsSession& t)
        {
            t.active = false;
            if (t.haveCtx)
                DeleteSecurityContext(&t.ctx);
            if (t.haveCred)
                FreeCredentialsHandle(&t.cred);
            t.haveCtx = t.haveCred = false;
            t.raw.clear();
            t.plain.clear();
        }

        bool SendAll(SOCKET sock, const char* data, size_t size)
        {
            size_t sent = 0;
            while (sent < size)
            {
                const int n = send(sock, data + sent, int(size - sent), 0);
                if (n <= 0)
                    return false;
                sent += size_t(n);
            }
            return true;
        }

        std::string Sha256Hex(const uint8_t* data, size_t size)
        {
            uint8_t hash[32]{};
            if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(data), ULONG(size), hash, sizeof(hash)) != 0)
                return {};
            std::string hex;
            for (uint8_t b : hash)
                hex += std::format("{:02x}", b);
            return hex;
        }

        bool HmacSha256(const uint8_t* key, size_t keySize, const std::vector<uint8_t>& message, uint8_t (&out)[32])
        {
            return BCryptHash(BCRYPT_HMAC_SHA256_ALG_HANDLE, const_cast<PUCHAR>(key), ULONG(keySize),
                              const_cast<PUCHAR>(message.data()), ULONG(message.size()), out, sizeof(out)) == 0;
        }

        // "AB:CD ..." -> "abcd..."
        std::string NormalizeFingerprint(const std::string& text)
        {
            std::string out;
            for (char c : text)
                if (std::isxdigit(static_cast<unsigned char>(c)))
                    out += char(std::tolower(static_cast<unsigned char>(c)));
            return out;
        }

        // The TLS handshake on a connected socket. Ok: `fingerprint` is the SHA-256 of the server's certificate.
        // NotTls: the peer is not a TLS server (nothing, a close or non-TLS bytes came back).
        TlsResult TlsHandshake(TlsSession& t, SOCKET sock, const std::string& host, std::string& fingerprint)
        {
            SCH_CREDENTIALS credentials{};
            credentials.dwVersion = SCH_CREDENTIALS_VERSION;
            credentials.dwFlags = SCH_CRED_NO_DEFAULT_CREDS | SCH_CRED_MANUAL_CRED_VALIDATION | SCH_USE_STRONG_CRYPTO;
            TimeStamp expiry;
            SECURITY_STATUS st = AcquireCredentialsHandleW(nullptr, const_cast<LPWSTR>(UNISP_NAME_W), SECPKG_CRED_OUTBOUND,
                                                           nullptr, &credentials, nullptr, nullptr, &t.cred, &expiry);
            if (st != SEC_E_OK)
            {
                Log("Live: TLS: AcquireCredentialsHandle failed ({:#x})", uint32_t(st));
                return TlsResult::Failed;
            }
            t.haveCred = true;
            // Nothing within a few seconds: not a TLS server (an older one waits for its JSON line).
            DWORD timeoutMs = 3000;
            setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
            const std::wstring target(host.begin(), host.end());
            const DWORD flags = ISC_REQ_SEQUENCE_DETECT | ISC_REQ_REPLAY_DETECT | ISC_REQ_CONFIDENTIALITY |
                                ISC_RET_EXTENDED_ERROR | ISC_REQ_ALLOCATE_MEMORY | ISC_REQ_STREAM |
                                ISC_REQ_MANUAL_CRED_VALIDATION;
            std::string in;
            bool first = true, needRead = false, gotRecord = false;
            TlsResult result = TlsResult::Failed;
            for (;;)
            {
                if (needRead)
                {
                    char chunk[16384];
                    const int n = recv(sock, chunk, sizeof(chunk), 0);
                    if (n <= 0)
                    {
                        result = gotRecord ? TlsResult::Failed : TlsResult::NotTls;
                        break;
                    }
                    if (!gotRecord)
                    {
                        const uint8_t type = uint8_t(chunk[0]);
                        if (n < 3 || type < 0x14 || type > 0x18 || uint8_t(chunk[1]) != 3)
                        {
                            result = TlsResult::NotTls;
                            break;
                        }
                        gotRecord = true;
                    }
                    in.append(chunk, size_t(n));
                    needRead = false;
                }
                SecBuffer inBuffers[2] = { { ULONG(in.size()), SECBUFFER_TOKEN, in.data() }, { 0, SECBUFFER_EMPTY, nullptr } };
                SecBuffer outBuffer = { 0, SECBUFFER_TOKEN, nullptr };
                SecBufferDesc inDesc = { SECBUFFER_VERSION, 2, inBuffers }, outDesc = { SECBUFFER_VERSION, 1, &outBuffer };
                DWORD attributes = 0;
                st = InitializeSecurityContextW(&t.cred, first ? nullptr : &t.ctx, const_cast<SEC_WCHAR*>(target.c_str()), flags, 0, 0,
                                                first ? nullptr : &inDesc, 0, &t.ctx, &outDesc, &attributes, &expiry);
                if (first && (st == SEC_E_OK || st == SEC_I_CONTINUE_NEEDED))
                    t.haveCtx = true;
                first = false;
                bool sent = true;
                if (outBuffer.cbBuffer && outBuffer.pvBuffer)
                {
                    sent = SendAll(sock, static_cast<const char*>(outBuffer.pvBuffer), outBuffer.cbBuffer);
                    FreeContextBuffer(outBuffer.pvBuffer);
                }
                if (!sent)
                    break;
                if (st == SEC_E_INCOMPLETE_MESSAGE)
                {
                    needRead = true;
                    continue;
                }
                if (st == SEC_E_OK || st == SEC_I_CONTINUE_NEEDED)
                {
                    if (inBuffers[1].BufferType == SECBUFFER_EXTRA && inBuffers[1].cbBuffer <= in.size())
                        in = in.substr(in.size() - inBuffers[1].cbBuffer);
                    else
                        in.clear();
                    if (st == SEC_E_OK)
                    {
                        t.raw = in; // application data that came with the last handshake record
                        result = TlsResult::Ok;
                        break;
                    }
                    needRead = in.empty();
                    continue;
                }
                Log("Live: TLS handshake failed ({:#x})", uint32_t(st));
                break;
            }
            DWORD none = 0;
            setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&none), sizeof(none));
            if (result != TlsResult::Ok)
                return result;
            if (QueryContextAttributes(&t.ctx, SECPKG_ATTR_STREAM_SIZES, &t.sizes) != SEC_E_OK)
                return TlsResult::Failed;
            PCCERT_CONTEXT cert = nullptr;
            if (QueryContextAttributes(&t.ctx, SECPKG_ATTR_REMOTE_CERT_CONTEXT, &cert) != SEC_E_OK || !cert)
                return TlsResult::Failed;
            fingerprint = Sha256Hex(cert->pbCertEncoded, cert->cbCertEncoded);
            CertFreeCertificateContext(cert);
            return fingerprint.empty() ? TlsResult::Failed : TlsResult::Ok;
        }

        // Encrypts and sends (caller holds sendMutex).
        bool TlsSend(TlsSession& t, SOCKET sock, const char* data, size_t size)
        {
            std::string record;
            while (size > 0)
            {
                const size_t chunk = (std::min<size_t>)(size, t.sizes.cbMaximumMessage);
                record.assign(t.sizes.cbHeader + chunk + t.sizes.cbTrailer, '\0');
                std::memcpy(record.data() + t.sizes.cbHeader, data, chunk);
                SecBuffer buffers[4] = { { t.sizes.cbHeader, SECBUFFER_STREAM_HEADER, record.data() },
                                         { ULONG(chunk), SECBUFFER_DATA, record.data() + t.sizes.cbHeader },
                                         { t.sizes.cbTrailer, SECBUFFER_STREAM_TRAILER, record.data() + t.sizes.cbHeader + chunk },
                                         { 0, SECBUFFER_EMPTY, nullptr } };
                SecBufferDesc desc = { SECBUFFER_VERSION, 4, buffers };
                SECURITY_STATUS st;
                {
                    std::lock_guard lock(t.mutex);
                    st = EncryptMessage(&t.ctx, 0, &desc, 0);
                }
                if (st != SEC_E_OK)
                    return false;
                if (!SendAll(sock, record.data(), buffers[0].cbBuffer + buffers[1].cbBuffer + buffers[2].cbBuffer))
                    return false;
                data += chunk;
                size -= chunk;
            }
            return true;
        }

        // recv() for the read thread: decrypted bytes (0: closed, < 0: error).
        int TlsRecv(TlsSession& t, SOCKET sock, char* out, int size)
        {
            for (;;)
            {
                if (!t.plain.empty())
                {
                    const size_t n = (std::min<size_t>)(size_t(size), t.plain.size());
                    std::memcpy(out, t.plain.data(), n);
                    t.plain.erase(0, n);
                    return int(n);
                }
                if (!t.raw.empty())
                {
                    SecBuffer buffers[4] = { { ULONG(t.raw.size()), SECBUFFER_DATA, t.raw.data() },
                                             { 0, SECBUFFER_EMPTY, nullptr }, { 0, SECBUFFER_EMPTY, nullptr },
                                             { 0, SECBUFFER_EMPTY, nullptr } };
                    SecBufferDesc desc = { SECBUFFER_VERSION, 4, buffers };
                    SECURITY_STATUS st;
                    {
                        std::lock_guard lock(t.mutex);
                        st = DecryptMessage(&t.ctx, &desc, 0, nullptr);
                    }
                    if (st == SEC_E_OK)
                    {
                        std::string rest;
                        for (const SecBuffer& b : buffers)
                        {
                            if (b.BufferType == SECBUFFER_DATA && b.cbBuffer)
                                t.plain.append(static_cast<const char*>(b.pvBuffer), b.cbBuffer);
                            else if (b.BufferType == SECBUFFER_EXTRA && b.cbBuffer)
                                rest = t.raw.substr(t.raw.size() - b.cbBuffer);
                        }
                        t.raw = std::move(rest);
                        continue;
                    }
                    if (st == SEC_I_CONTEXT_EXPIRED)
                        return 0;
                    if (st != SEC_E_INCOMPLETE_MESSAGE)
                    {
                        Log("Live: TLS: DecryptMessage failed ({:#x})", uint32_t(st));
                        return -1;
                    }
                }
                char chunk[16384];
                const int n = recv(sock, chunk, sizeof(chunk), 0);
                if (n <= 0)
                    return n;
                t.raw.append(chunk, size_t(n));
            }
        }

        // The known servers (trust on first use): "host:port fingerprint" lines.
        std::wstring WidePath(const std::string& utf8)
        {
            const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
            std::wstring w(size_t(n > 0 ? n - 1 : 0), L'\0');
            if (n > 1)
                MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, w.data(), n);
            return w;
        }

        std::map<std::string, std::string> ReadKnownServers(const std::string& file)
        {
            std::map<std::string, std::string> known;
            if (file.empty())
                return known;
            std::ifstream in(WidePath(file));
            std::string line;
            while (std::getline(in, line))
            {
                std::istringstream fields(line);
                std::string address, fingerprint;
                if ((fields >> address >> fingerprint) && address[0] != '#' && address[0] != ';')
                    known[address] = NormalizeFingerprint(fingerprint);
            }
            return known;
        }

        struct State
        {
            Config config;
            TlsSession tls;
            std::map<std::string, std::string> knownMemory; // first-use fingerprints of this run (no known-servers file)
            std::mutex mutex; // everything below
            std::condition_variable replied;
            SOCKET socket = INVALID_SOCKET;
            bool connected = false;
            std::pair<std::string, uint16_t> server; // the address connected to (config.host or a fallback)
            uint64_t attempts = 0;            // connection attempts finished (connected or not)
            std::condition_variable attempted; // attempts changed
            bool retryNow = false;            // Connect: skip the wait before the next attempt
            uint32_t nextId = 1;
            std::map<uint32_t, json> replies;
            std::array<UserState, kMaxUsers> users;
            std::map<uint64_t, PublicProfile> profiles; // other players' public profiles (session cache)
            std::map<std::string, std::string> livehive;
            // This connection's hello: answered (helloed; sign-ins wait for it, the server's link_nonce goes with
            // console_proof) and its nonce (none: an older server, no proof).
            bool helloed = false;
            std::optional<std::array<uint8_t, 16>> linkNonce;
            std::condition_variable helloAnswered;
            std::map<std::string, std::vector<uint8_t>> content; // downloaded content files, by "package/file"
            bool xonSchemaSent = false; // this connection has the service schema (op xon_schema)
            std::function<void(const Event&)> handler;
            std::mutex sendMutex;
            std::thread thread;
            std::atomic<bool> stop = false;
        };

        State& S()
        {
            static State state;
            return state;
        }

        // Live debugging (SendLog): its own lock, never taken with S().mutex held by the sender (Log may be called
        // with S().mutex held, and Log queues here).
        struct LogQueue
        {
            std::mutex mutex;
            std::deque<std::string> lines;
            size_t dropped = 0;    // lines that did not fit (oldest first), reported to the server
            int mode = 0;          // 0 before Start (kept up to kMaxEarlyLogLines), 1 sending, -1 off
            std::thread thread;
        };
        constexpr size_t kMaxLogLines = 20000, kMaxEarlyLogLines = 5000, kLogBatch = 400;

        LogQueue& L()
        {
            static LogQueue queue;
            return queue;
        }

        const json& Get(const json& j, const char* key)
        {
            static const json null;
            if (!j.is_object())
                return null;
            const auto it = j.find(key);
            return it != j.end() ? *it : null;
        }

        bool Bool(const json& j, const char* key)
        {
            const json& v = Get(j, key);
            return v.is_boolean() && v.get<bool>();
        }

        uint32_t U32(const json& j, const char* key)
        {
            const json& v = Get(j, key);
            return v.is_number_integer() ? v.get<uint32_t>() : 0;
        }

        int64_t I64(const json& j, const char* key)
        {
            const json& v = Get(j, key);
            return v.is_number_integer() ? v.get<int64_t>() : 0;
        }

        double Number(const json& j, const char* key)
        {
            const json& v = Get(j, key);
            return v.is_number() ? v.get<double>() : 0;
        }

        std::string Base64(const std::vector<uint8_t>& data)
        {
            static const char* const kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string out;
            for (size_t i = 0; i < data.size(); i += 3)
            {
                const uint32_t n = uint32_t(data[i]) << 16 | (i + 1 < data.size() ? uint32_t(data[i + 1]) << 8 : 0) |
                    (i + 2 < data.size() ? data[i + 2] : 0);
                out += kAlphabet[n >> 18 & 63];
                out += kAlphabet[n >> 12 & 63];
                out += i + 1 < data.size() ? kAlphabet[n >> 6 & 63] : '=';
                out += i + 2 < data.size() ? kAlphabet[n & 63] : '=';
            }
            return out;
        }

        std::vector<uint8_t> FromBase64(const std::string& text);

        // The user's played titles to the server (titles_update), if any are set.
        void SendTitles(uint32_t user);

        std::vector<uint8_t> FromBase64(const std::string& text)
        {
            std::vector<uint8_t> out;
            uint32_t bits = 0;
            int count = 0;
            for (const char c : text)
            {
                int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 :
                        c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
                if (v < 0)
                    continue;
                bits = bits << 6 | uint32_t(v);
                if (++count == 4)
                {
                    out.push_back(uint8_t(bits >> 16));
                    out.push_back(uint8_t(bits >> 8));
                    out.push_back(uint8_t(bits));
                    bits = 0;
                    count = 0;
                }
            }
            if (count == 3)
            {
                out.push_back(uint8_t(bits >> 10));
                out.push_back(uint8_t(bits >> 2));
            }
            else if (count == 2)
                out.push_back(uint8_t(bits >> 4));
            return out;
        }


        std::string Hex64(uint64_t v)
        {
            return std::format("{:016X}", v);
        }

        std::string HexBytes(std::span<const uint8_t> b)
        {
            std::string out;
            for (const uint8_t c : b)
                out += std::format("{:02X}", c);
            return out;
        }

        uint64_t ParseHex64(const json& j)
        {
            if (!j.is_string())
                return 0;
            const std::string s = j.get<std::string>();
            return s.empty() ? 0 : std::stoull(s, nullptr, 16);
        }

        uint32_t ParseHex32(const json& j)
        {
            return uint32_t(ParseHex64(j));
        }

        std::string Str(const json& j, const char* key)
        {
            const auto it = j.find(key);
            return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
        }

        Friend ToFriend(const json& j)
        {
            Friend f;
            f.xuid = ParseHex64(Get(j, "xuid"));
            f.gamertag = Str(j, "gamertag");
            f.online = Bool(j, "online");
            f.party = Bool(j, "party");
            f.titleId = ParseHex32(Get(j, "title_id"));
            f.title = Str(j, "title");
            f.rich = Str(j, "rich");
            f.request = Str(j, "request");
            f.lastSeen = I64(j, "last_seen");
            f.sessionId = ParseHex64(Get(j, "session_id"));
            f.sessionHost = ParseHex64(Get(j, "session_host"));
            f.joinable = Bool(j, "joinable");
            f.status = Str(j, "status");
            return f;
        }

        Message ToMessage(const json& j)
        {
            Message m;
            m.id = U32(j, "id");
            if (const auto from = j.find("from"); from != j.end() && from->is_object())
            {
                m.from = ParseHex64(Get(*from, "xuid"));
                m.fromGamertag = Str(*from, "gamertag");
            }
            m.sent = I64(j, "sent");
            m.text = Str(j, "text");
            m.kind = Str(j, "kind");
            m.read = Bool(j, "read");
            m.titleId = ParseHex32(Get(j, "title_id"));
            m.sessionId = ParseHex64(Get(j, "session_id"));
            if (const auto a = j.find("attachment"); a != j.end() && a->is_object())
            {
                m.attachment = Str(*a, "type");
                m.attachmentMs = U32(*a, "duration_ms");
            }
            return m;
        }

        Chat ToChat(const json& j)
        {
            Chat c;
            c.id = Str(j, "id");
            c.created = I64(j, "created");
            for (const char* field : { "members", "invited" })
                if (const json& list = Get(j, field); list.is_array())
                    for (const json& m : list)
                        (std::string(field) == "members" ? c.members : c.invited)
                            .push_back({ ParseHex64(Get(m, "xuid")), Str(m, "gamertag") });
            return c;
        }

        // A chat's push or reply into the user's list (an ended one leaves it; the voice channel falls back to the
        // party when its chat goes, as the server does).
        void PutChat(UserState& u, const json& view)
        {
            const std::string id = Str(view, "id");
            std::erase_if(u.chats, [&](const Chat& c) { return c.id == id; });
            if (Bool(view, "ended"))
            {
                if (u.channel == "chat:" + id)
                    u.channel = "party";
                return;
            }
            u.chats.push_back(ToChat(view));
        }

        std::optional<Party> ToParty(const json& j)
        {
            if (!j.is_object())
                return std::nullopt;
            Party p;
            p.id = Str(j, "id");
            p.leader = ParseHex64(Get(j, "leader"));
            p.open = Bool(j, "open");
            p.inviteOnly = Bool(j, "invite_only");
            if (const uint32_t max = U32(j, "max"))
                p.max = max;
            for (const json& m : Get(j, "members"))
                p.members.push_back({ ParseHex64(Get(m, "xuid")), Str(m, "gamertag"),
                                      ParseHex32(Get(m, "title_id")), Str(m, "title"), ParseHex64(Get(m, "session_id")) });
            return p;
        }

        void Notify(const Event& e)
        {
            std::function<void(const Event&)> handler;
            {
                std::lock_guard lock(S().mutex);
                handler = S().handler;
            }
            if (handler)
                handler(e);
        }

        bool SendLine(const json& j)
        {
            State& s = S();
            const std::string line = j.dump() + "\n";
            std::lock_guard lock(s.sendMutex);
            if (s.socket == INVALID_SOCKET)
                return false;
            if (s.tls.active)
                return TlsSend(s.tls, s.socket, line.data(), line.size());
            return SendAll(s.socket, line.data(), line.size());
        }

        // Sends a request and waits for its reply; nullopt when not connected or no reply in time.
        std::optional<json> Request(json request)
        {
            State& s = S();
            uint32_t id;
            {
                std::lock_guard lock(s.mutex);
                if (!s.connected)
                    return std::nullopt;
                id = s.nextId++;
            }
            request["id"] = id;
            if (!SendLine(request))
                return std::nullopt;
            std::unique_lock lock(s.mutex);
            if (!s.replied.wait_for(lock, kRequestTimeout, [&] { return s.replies.contains(id) || !s.connected; }))
            {
                Log("Live: {} timed out", Str(request, "op"));
                return std::nullopt;
            }
            const auto it = s.replies.find(id);
            if (it == s.replies.end())
                return std::nullopt;
            json reply = std::move(it->second);
            s.replies.erase(it);
            return reply;
        }

        // A request whose reply carries no data: nullopt on success, else the error text.
        std::optional<std::string> Simple(json request)
        {
            const auto reply = Request(std::move(request));
            if (!reply)
                return Connected() ? std::string("timeout") : std::string("not connected");
            if (!Bool(*reply, "ok"))
                return Str(*reply, "error");
            return std::nullopt;
        }

        void RefreshUser(uint32_t user)
        {
            const auto friends = Request({ { "op", "friends" }, { "user", user } });
            const auto messages = Request({ { "op", "messages" }, { "user", user } });
            const auto party = Request({ { "op", "party" }, { "user", user } });
            const auto chats = Request({ { "op", "chats" }, { "user", user } });
            std::lock_guard lock(S().mutex);
            UserState& u = S().users[user];
            if (friends && Bool(*friends, "ok"))
            {
                u.friends.clear();
                for (const json& f : Get(*friends, "friends"))
                    u.friends.push_back(ToFriend(f));
            }
            if (messages && Bool(*messages, "ok"))
            {
                u.messages.clear();
                for (const json& m : Get(*messages, "messages"))
                    u.messages.push_back(ToMessage(m));
            }
            if (party && Bool(*party, "ok"))
                u.party = ToParty(Get(*party, "party"));
            if (chats && Bool(*chats, "ok"))
            {
                u.chats.clear();
                if (const json& list = Get(*chats, "chats"); list.is_array())
                    for (const json& v : list)
                        u.chats.push_back(ToChat(v));
            }
        }

        // A public profile's text parts (the pictures go only with `signin`).
        json ProfileJson(const PublicProfile& p)
        {
            return { { "gamerscore", p.gamerscore }, { "motto", p.motto }, { "zone", p.zone }, { "name", p.name },
                     { "location", p.location }, { "bio", p.bio }, { "reputation", p.reputation } };
        }

        // Signs a wanted user in on the current connection; returns the server's error.
        std::optional<std::string> DoSignIn(uint32_t user)
        {
            uint64_t xuid;
            std::string gamertag, title, rich;
            uint32_t titleId;
            json profile;
            std::string proof;
            {
                std::unique_lock lock(S().mutex);
                // The hello's link_nonce first (the server's console accounts need console_proof made with it).
                S().helloAnswered.wait_for(lock, std::chrono::seconds(10), [] { return S().helloed || !S().connected; });
                const UserState& u = S().users[user];
                if (S().linkNonce && u.onlineKey != std::array<uint8_t, 16>{})
                    proof = ConsoleProof(u.onlineKey, *S().linkNonce, u.xuid);
                xuid = u.xuid;
                gamertag = u.gamertag;
                profile = ProfileJson(u.profile);
                profile["picture"] = Base64(u.profile.picture);
                profile["picture_small"] = Base64(u.profile.pictureSmall);
                titleId = u.titleId;
                title = u.title;
                rich = u.rich;
            }
            json signin = { { "op", "signin" }, { "user", user }, { "xuid", Hex64(xuid) }, { "gamertag", gamertag },
                            { "profile", profile } };
            // The key here too: a sign-in can reach the server before the hello that carries it (another thread).
            if (!S().config.key.empty())
                signin["key"] = S().config.key;
            if (!proof.empty())
                signin["console_proof"] = proof;
            const auto reply = Request(signin);
            std::optional<std::string> error;
            if (!reply)
                error = Connected() ? std::string("timeout") : std::string("not connected");
            else if (!Bool(*reply, "ok"))
                error = Str(*reply, "error");
            if (error)
            {
                Log("Live: {} ({}) not signed in: {}", gamertag, Hex64(xuid), *error);
                return error;
            }
            {
                std::lock_guard lock(S().mutex);
                UserState& u = S().users[user];
                u.signedIn = true;
                const std::string token = Str(*reply, "voice_token");
                for (size_t i = 0; i < 8 && 2 * i + 1 < token.size(); i++)
                    u.voiceToken[i] = uint8_t(std::stoul(token.substr(2 * i, 2), nullptr, 16));
            }
            if (titleId)
                SendLine({ { "op", "presence" }, { "user", user }, { "title_id", std::format("{:08X}", titleId) },
                           { "title", title }, { "rich", rich } });
            RefreshUser(user);
            Log("Live: {} signed in (user {})", gamertag, user);
            Notify({ EventKind::SignedIn, user });
            // The played titles last: the server stores each title_achievements_update as it comes (~0.2 s each), and
            // requests behind them (RefreshUser's) waited for all of them, ~10 s for a profile of 50 titles, while the
            // dash sat on its sign-in screen (owner, 2026-10-22).
            SendTitles(user);
            return std::nullopt;
        }

        void SendTitles(uint32_t user)
        {
            json titles = json::array();
            std::vector<json> lists; // a title_achievements_update each
            {
                std::lock_guard lock(S().mutex);
                size_t tiles = 0; // the line's tiles kept well under the server's 1 MB line
                for (const TitleSummary& t : S().users[user].titles)
                {
                    const bool tile = t.tile.size() <= 18000 && tiles + t.tile.size() <= 480000;
                    if (tile)
                        tiles += t.tile.size();
                    const std::string id = std::format("{:08X}", t.titleId);
                    titles.push_back({ { "id", id }, { "name", t.name }, { "achievements", t.achievements },
                                       { "earned", t.earned }, { "gamerscore", t.gamerscore },
                                       { "tile", tile ? Base64(t.tile) : std::string() } });
                    if (t.list.empty())
                        continue;
                    json list = json::array();
                    for (const AchievementSummary& a : t.list)
                        list.push_back({ { "name", a.name }, { "description", a.description },
                                         { "unachieved", a.unachieved }, { "gamerscore", a.gamerscore },
                                         { "earned", a.earned }, { "shown", a.shown }, { "time", a.time } });
                    lists.push_back({ { "op", "title_achievements_update" }, { "user", user }, { "title_id", id },
                                      { "achievements", std::move(list) } });
                }
            }
            if (titles.empty())
                return;
            SendLine({ { "op", "titles_update" }, { "user", user }, { "titles", titles } });
            for (const json& j : lists)
                SendLine(j);
        }

        GameSessionInfo ParseGameSession(const json& j); // (defined with the session requests)

        // Events of extensions that keep their own state (title servers, titleserver.cpp): every "ts_*" event goes to
        // this handler as its JSON line.
        std::mutex g_rawMutex;
        std::function<void(const std::string&)> g_rawHandler;

        void HandleEvent(const json& j)
        {
            const std::string op = Str(j, "op");
            if (op.rfind("ts_", 0) == 0)
            {
                std::function<void(const std::string&)> handler;
                {
                    std::lock_guard lock(g_rawMutex);
                    handler = g_rawHandler;
                }
                if (handler)
                    handler(j.dump());
                return;
            }
            const uint32_t user = U32(j, "user");
            if (user >= kMaxUsers)
                return;
            if (op == "peer") // direct connections (game.cpp): the other console's endpoints and the pair's secret
            {
                std::vector<std::string> lan;
                if (const json& l = Get(j, "lan"); l.is_array())
                    for (const json& endpoint : l)
                        if (endpoint.is_string())
                            lan.push_back(endpoint.get<std::string>());
                game::OnPeerEvent(user, ParseHex64(Get(j, "xuid")), Str(j, "public"), lan, Str(j, "token"));
                return;
            }
            Event e{ EventKind::FriendChanged, user };
            {
                std::lock_guard lock(S().mutex);
                UserState& u = S().users[user];
                if (op == "friend")
                {
                    const Friend f = ToFriend(Get(j, "friend"));
                    auto it = std::find_if(u.friends.begin(), u.friends.end(), [&](const Friend& x) {
                        return x.xuid == f.xuid; });
                    if (it == u.friends.end())
                        u.friends.push_back(f);
                    else
                        *it = f;
                    e.xuid = f.xuid;
                    S().profiles.erase(f.xuid); // they may have signed in with a new picture or gamerscore
                }
                else if (op == "friend_removed")
                {
                    const uint64_t xuid = ParseHex64(Get(j, "xuid"));
                    std::erase_if(u.friends, [&](const Friend& x) { return x.xuid == xuid; });
                    e = { EventKind::FriendRemoved, user, xuid };
                }
                else if (op == "message")
                {
                    u.messages.insert(u.messages.begin(), ToMessage(Get(j, "message")));
                    e.kind = EventKind::MessageArrived;
                }
                else if (op == "party")
                {
                    u.party = ToParty(Get(j, "party"));
                    e.kind = EventKind::PartyChanged;
                }
                else if (op == "chat")
                {
                    PutChat(u, Get(j, "chat"));
                    e.kind = EventKind::ChatChanged;
                }
                else if (op == "signed_out")
                {
                    // The same account signed in on another console: off Xbox LIVE, and not signed in again by a
                    // reconnect (the two consoles would take the account from each other forever).
                    Log("Live: {} was signed out of Xbox LIVE: {}", u.gamertag, Str(j, "reason"));
                    const uint64_t xuid = u.xuid;
                    u.signedIn = false;
                    u.held = true; // Connect to Xbox LIVE (Reconnect) takes it back
                    u.friends.clear();
                    u.messages.clear();
                    u.party.reset();
                    u.chats.clear();
                    u.channel = "party";
                    e = { EventKind::SignedOut, user, xuid };
                }
                else if (op == "match_found" || op == "match_timeout")
                {
                    e = { op == "match_found" ? EventKind::MatchFound : EventKind::MatchTimeout, user };
                    e.ticket = uint64_t(std::max<int64_t>(0, I64(j, "ticket")));
                    if (op == "match_found")
                    {
                        e.host = Str(j, "role") == "host";
                        if (e.host)
                        {
                            if (const json& players = Get(j, "players"); players.is_array())
                                for (const json& p : players)
                                    e.players.push_back(ParseHex64(Get(p, "xuid")));
                        }
                        else if (const json& session = Get(j, "session"); session.is_object())
                            e.session = std::make_shared<GameSessionInfo>(ParseGameSession(session));
                        else
                        {
                            Log("Live: match_found without a session");
                            return;
                        }
                    }
                }
                else
                {
                    Log("Live: unknown event {}", op);
                    return;
                }
            }
            Notify(e);
        }

        // A TCP connection to host:port, or INVALID_SOCKET (connect gives up after kConnectTimeout: an address that
        // drops packets would otherwise block for ~20 s before the next one is tried).
        SOCKET Connect(const std::string& host, uint16_t port)
        {
            addrinfo hints{}, *result = nullptr;
            hints.ai_family = AF_UNSPEC;
            hints.ai_socktype = SOCK_STREAM;
            hints.ai_protocol = IPPROTO_TCP;
            if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &result) != 0)
                return INVALID_SOCKET;
            SOCKET sock = INVALID_SOCKET;
            for (addrinfo* a = result; a && sock == INVALID_SOCKET; a = a->ai_next)
            {
                sock = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
                if (sock == INVALID_SOCKET)
                    continue;
                u_long nonBlocking = 1;
                ioctlsocket(sock, FIONBIO, &nonBlocking);
                bool ok = connect(sock, a->ai_addr, int(a->ai_addrlen)) == 0;
                if (!ok && WSAGetLastError() == WSAEWOULDBLOCK)
                {
                    fd_set writable, failed;
                    FD_ZERO(&writable);
                    FD_ZERO(&failed);
                    FD_SET(sock, &writable);
                    FD_SET(sock, &failed);
                    timeval timeout{ long(kConnectTimeout.count()), 0 };
                    ok = select(0, nullptr, &writable, &failed, &timeout) > 0 && FD_ISSET(sock, &writable);
                }
                nonBlocking = 0;
                ioctlsocket(sock, FIONBIO, &nonBlocking);
                if (!ok)
                {
                    closesocket(sock);
                    sock = INVALID_SOCKET;
                }
            }
            freeaddrinfo(result);
            if (sock != INVALID_SOCKET)
            {
                const BOOL on = TRUE;
                setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
            }
            return sock;
        }

        std::string& SecurityError()
        {
            static std::string error;
            return error;
        }

        // Connect plus the encryption: the socket of a connection that is ready for hello, or INVALID_SOCKET. A server
        // that does not speak TLS is used in plain text when allowed (the older servers); a certificate that is not
        // the pinned / remembered one is refused.
        SOCKET Open(const std::string& host, uint16_t port)
        {
            State& s = S();
            SOCKET sock = Connect(host, port);
            if (sock == INVALID_SOCKET || !s.config.tls)
                return sock;
            const std::string address = std::format("{}:{}", host, port);
            std::string fingerprint;
            TlsResult r = TlsHandshake(s.tls, sock, host, fingerprint);
            if (r == TlsResult::Ok)
            {
                std::string wanted = NormalizeFingerprint(s.config.pinnedFingerprint);
                std::string why;
                if (!wanted.empty())
                {
                    if (wanted != fingerprint)
                        why = std::format("the server's identity changed: {} presented certificate {} but the pinned one is {}",
                                          address, fingerprint, wanted);
                }
                else
                {
                    auto known = ReadKnownServers(s.config.knownServersFile);
                    if (s.config.knownServersFile.empty())
                    {
                        auto it = s.knownMemory.find(address);
                        if (it != s.knownMemory.end())
                            known[address] = it->second;
                    }
                    auto it = known.find(address);
                    if (it == known.end())
                    {
                        Log("Live: first connection to {}: trusting its certificate {} from now on", address, fingerprint);
                        s.knownMemory[address] = fingerprint;
                        if (!s.config.knownServersFile.empty())
                        {
                            std::ofstream out(WidePath(s.config.knownServersFile), std::ios::app);
                            out << address << " " << fingerprint << "\n";
                        }
                    }
                    else if (it->second != fingerprint)
                        why = std::format("the server's identity changed: {} presented certificate {} but {} was remembered{}",
                                          address, fingerprint, it->second,
                                          s.config.knownServersFile.empty() ? "" : std::format(" (delete its line in {} if the server was reinstalled)", s.config.knownServersFile));
                }
                if (why.empty())
                {
                    s.tls.active = true;
                    Log("Live: encrypted connection (TLS) to {}, certificate {}", address, fingerprint);
                    return sock;
                }
                Log("Live: REFUSED: {}", why);
                {
                    std::lock_guard lock(s.mutex);
                    SecurityError() = why;
                }
                TlsReset(s.tls);
                closesocket(sock);
                return INVALID_SOCKET;
            }
            TlsReset(s.tls);
            closesocket(sock);
            if (r == TlsResult::NotTls && s.config.allowPlain)
            {
                Log("Live: {} does not speak TLS: connecting in plain text (an older server; update it to encrypt)", address);
                return Connect(host, port);
            }
            if (r == TlsResult::NotTls)
            {
                const std::string why = std::format("{} does not speak TLS and plain connections are not allowed", address);
                Log("Live: REFUSED: {}", why);
                std::lock_guard lock(s.mutex);
                SecurityError() = why;
            }
            return INVALID_SOCKET;
        }

        // Reads lines until the connection drops; replies go to the waiting requests, events to HandleEvent. Sign-in
        // (which itself waits for replies) runs on a helper thread so this one keeps reading.
        void ReadLoop(SOCKET sock)
        {
            std::string buffer;
            char chunk[4096];
            while (!S().stop)
            {
                const int n = S().tls.active ? TlsRecv(S().tls, sock, chunk, sizeof(chunk)) : recv(sock, chunk, sizeof(chunk), 0);
                if (n <= 0)
                    return;
                buffer.append(chunk, size_t(n));
                size_t at;
                while ((at = buffer.find('\n')) != std::string::npos)
                {
                    const std::string line = buffer.substr(0, at);
                    buffer.erase(0, at + 1);
                    json j = json::parse(line, nullptr, false);
                    if (j.is_discarded() || !j.is_object())
                    {
                        Log("Live: bad line from the server: {}", line.substr(0, 200));
                        continue;
                    }
                    if (Str(j, "op") == "reply")
                    {
                        std::lock_guard lock(S().mutex);
                        const uint32_t id = U32(j, "id"); // before the move (C++17 sequences the right side first)
                        S().replies[id] = std::move(j);
                        S().replied.notify_all();
                    }
                    else
                        HandleEvent(j);
                }
            }
        }

        void Run()
        {
            State& s = S();
            bool reported = false;
            while (!s.stop)
            {
                {
                    // Our server is tried only when something asks (Connect: a LIVE profile signing in, Connect to
                    // Xbox Live, Join Xbox Live), never by itself, also not after a lost connection (owner, Guide.txt
                    // 103-104: as a console, the player connects again). Live debugging (sendLog) keeps trying every
                    // few seconds, to deliver its log.
                    std::unique_lock lock(s.mutex);
                    if (!s.config.sendLog)
                        s.attempted.wait(lock, [&] { return s.stop || s.retryNow; });
                    s.retryNow = false;
                    if (s.stop)
                        break;
                }
                // The configured address first, then the fallbacks; the one that answers is the server (voice too).
                std::vector<std::pair<std::string, uint16_t>> addresses{ { s.config.host, s.config.port } };
                addresses.insert(addresses.end(), s.config.fallbacks.begin(), s.config.fallbacks.end());
                SOCKET sock = INVALID_SOCKET;
                std::pair<std::string, uint16_t> server;
                for (const auto& address : addresses)
                {
                    if (s.stop || (sock = Open(address.first, address.second)) != INVALID_SOCKET)
                    {
                        server = address;
                        break;
                    }
                }
                if (sock == INVALID_SOCKET)
                {
                    if (!reported)
                    {
                        std::string list;
                        for (const auto& [host, port] : addresses)
                            list += std::format("{}{}:{}", list.empty() ? "" : ", ", host, port);
                        Log("Live: no server at {} (offline)", list);
                    }
                    reported = true;
                    {
                        std::unique_lock lock(s.mutex);
                        s.attempts++;
                        s.attempted.notify_all();
                        if (s.config.sendLog)
                            s.attempted.wait_for(lock, kRetryDelay, [&] { return s.stop || s.retryNow; });
                    }
                    continue;
                }
                reported = false;
                {
                    std::lock_guard lock(s.mutex);
                    s.socket = sock;
                    s.connected = true;
                    s.helloed = false;
                    s.linkNonce.reset();
                    s.xonSchemaSent = false;
                    s.server = server;
                    s.attempts++;
                    s.attempted.notify_all();
                }
                {
                    std::lock_guard securityLock(s.mutex);
                    SecurityError().clear();
                }
                Log("Live: connected to {}:{}{}", server.first, server.second, s.tls.active ? " (encrypted)" : " (plain text)");
                std::thread helper([] {
                    try
                    {
                    json helloRequest = { { "op", "hello" }, { "version", 1 }, { "client", S().config.client },
                                          { "title_id", std::format("{:08X}", S().config.titleId) } };
                    if (!S().config.key.empty())
                        helloRequest["key"] = S().config.key;
                    const auto hello = Request(helloRequest);
                    {
                        std::lock_guard lock(S().mutex);
                        S().helloed = true;
                        if (hello)
                            if (const std::string nonce = Str(*hello, "link_nonce"); nonce.size() == 32)
                            {
                                std::array<uint8_t, 16> n{};
                                for (size_t i = 0; i < 16; i++)
                                    n[i] = uint8_t(std::stoul(nonce.substr(2 * i, 2), nullptr, 16));
                                S().linkNonce = n;
                            }
                        S().helloAnswered.notify_all();
                    }
                    if (hello)
                    {
                        std::lock_guard lock(S().mutex);
                        S().livehive.clear();
                        const json& hive = Get(*hello, "livehive");
                        if (hive.is_object())
                            for (const auto& [key, value] : hive.items())
                                if (value.is_string())
                                    S().livehive[key] = value.get<std::string>();
                    }
                    for (uint32_t user = 0; user < kMaxUsers; user++)
                    {
                        bool wanted;
                        {
                            std::lock_guard lock(S().mutex);
                            const UserState& u = S().users[user];
                            wanted = u.wanted && !u.signedIn && !u.held && !u.pending;
                        }
                        if (wanted)
                            DoSignIn(user);
                    }
                    Notify({ EventKind::Connected });
                    }
                    catch (const std::exception& e)
                    {
                        Fatal("Live: signing in after connecting failed: {}", e.what());
                    }
                });
                ReadLoop(sock);
                {
                    std::lock_guard lock(s.mutex);
                    std::lock_guard sendLock(s.sendMutex);
                    closesocket(s.socket);
                    s.socket = INVALID_SOCKET;
                    TlsReset(s.tls);
                    s.connected = false;
                    s.helloAnswered.notify_all();
                    for (UserState& u : s.users)
                    {
                        u.held = u.held || u.wanted; // offline until the player connects again
                        u.signedIn = false;
                        u.friends.clear();
                        u.messages.clear();
                        u.party.reset();
                        u.chats.clear(); // the server ends a player's chats when the connection drops
                        u.channel = "party";
                    }
                    s.replied.notify_all();
                }
                helper.join();
                if (!s.stop)
                {
                    Log("Live: disconnected from the server");
                    Notify({ EventKind::Disconnected });
                }
            }
        }
    }

    namespace
    {
        // Live debugging: sends the queued log lines in batches (`log`, no reply) while connected; lines stay queued
        // while the server is away.
        void LogSender()
        {
            LogQueue& q = L();
            while (!S().stop)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
                while (Connected() && !S().stop)
                {
                    std::vector<std::string> batch;
                    size_t dropped;
                    {
                        std::lock_guard lock(q.mutex);
                        while (!q.lines.empty() && batch.size() < kLogBatch)
                        {
                            batch.push_back(std::move(q.lines.front()));
                            q.lines.pop_front();
                        }
                        dropped = std::exchange(q.dropped, 0);
                    }
                    if (batch.empty() && !dropped)
                        break;
                    json request = { { "op", "log" }, { "lines", json::array() } };
                    for (std::string& line : batch)
                        request["lines"].push_back(std::move(line));
                    if (dropped)
                        request["dropped"] = dropped;
                    // Not valid UTF-8 (a guest string): sent with replacement characters rather than dropped.
                    std::string text = request.dump(-1, ' ', false, json::error_handler_t::replace);
                    if (!SendLine(json::parse(text)))
                    {
                        std::lock_guard lock(q.mutex);
                        q.dropped += batch.size() + dropped; // the connection dropped: those lines are lost
                        break;
                    }
                }
            }
        }
    }

    void FlushLog()
    {
        // From the exiting thread: what is queued goes now (the sender thread may not run again), up to ~2 s.
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        LogQueue& q = L();
        while (Connected() && std::chrono::steady_clock::now() < until)
        {
            json request = { { "op", "log" }, { "lines", json::array() } };
            {
                std::lock_guard lock(q.mutex);
                if (q.mode != 1 || q.lines.empty())
                    return;
                while (!q.lines.empty() && request["lines"].size() < kLogBatch)
                {
                    request["lines"].push_back(std::move(q.lines.front()));
                    q.lines.pop_front();
                }
            }
            if (!SendLine(json::parse(request.dump(-1, ' ', false, json::error_handler_t::replace))))
                return;
        }
    }

    void SendLog(const std::string& line)
    {
        LogQueue& q = L();
        std::lock_guard lock(q.mutex);
        if (q.mode < 0)
            return;
        q.lines.push_back(line);
        const size_t limit = q.mode == 0 ? kMaxEarlyLogLines : kMaxLogLines;
        while (q.lines.size() > limit)
        {
            q.lines.pop_front();
            q.dropped++;
        }
    }

    bool ParseServers(const std::string& list, Config& config)
    {
        std::vector<std::pair<std::string, uint16_t>> servers;
        size_t at = 0;
        while (at <= list.size())
        {
            size_t end = list.find(',', at);
            if (end == std::string::npos)
                end = list.size();
            std::string item = list.substr(at, end - at);
            item.erase(0, item.find_first_not_of(" \t"));
            item.erase(item.find_last_not_of(" \t") + 1);
            at = end + 1;
            if (item.empty())
                continue;
            uint16_t port = 36074;
            const size_t colon = item.rfind(':');
            if (colon != std::string::npos && item.find(':') == colon) // host:port (a bare IPv6 address has more)
            {
                port = uint16_t(std::strtoul(item.c_str() + colon + 1, nullptr, 10));
                item.resize(colon);
            }
            servers.emplace_back(item, port);
        }
        if (servers.empty())
            return false;
        config.host = servers.front().first;
        config.port = servers.front().second;
        config.fallbacks.assign(servers.begin() + 1, servers.end());
        return true;
    }

    void Start(const Config& config)
    {
        State& s = S();
        if (s.thread.joinable())
            return;
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
        {
            Log("Live: WSAStartup failed; offline");
            return;
        }
        s.config = config;
        {
            LogQueue& q = L();
            std::lock_guard lock(q.mutex);
            q.mode = config.sendLog ? 1 : -1;
            if (!config.sendLog)
            {
                q.lines.clear();
                q.dropped = 0;
            }
            else
                q.thread = std::thread(LogSender);
        }
        voice::Start({ config.voiceDevices });
        s.thread = std::thread([] {
            try
            {
                Run();
            }
            catch (const std::exception& e)
            {
                Fatal("Live: the client thread stopped: {}", e.what());
            }
        });
    }

    void Stop()
    {
        State& s = S();
        if (!s.thread.joinable())
            return;
        {
            std::lock_guard lock(s.mutex);
            s.stop = true;
            s.attempted.notify_all();
        }
        {
            std::lock_guard lock(s.sendMutex);
            if (s.socket != INVALID_SOCKET)
                shutdown(s.socket, SD_BOTH);
        }
        s.thread.join();
        if (L().thread.joinable())
            L().thread.join();
        // The voice thread (started by Start) too: a std::thread still joinable when the process returns from main
        // ends it with std::terminate (exit code 0xC0000409).
        voice::Stop();
    }

    void SetKey(const std::string& key)
    {
        State& s = S();
        {
            std::lock_guard lock(s.mutex);
            if (s.config.key == key)
                return;
            s.config.key = key;
        }
        {
            std::lock_guard lock(s.sendMutex);
            if (s.socket != INVALID_SOCKET)
                shutdown(s.socket, SD_BOTH); // the read loop ends and the users are held
        }
        for (int i = 0; i < 60 && Connected(); i++)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    bool Connected()
    {
        std::lock_guard lock(S().mutex);
        return S().connected;
    }

    std::string LastSecurityError()
    {
        std::lock_guard lock(S().mutex);
        return SecurityError();
    }

    bool Encrypted()
    {
        std::lock_guard lock(S().mutex);
        return S().connected && S().tls.active;
    }

    void SetEventHandler(std::function<void(const Event&)> handler)
    {
        std::lock_guard lock(S().mutex);
        S().handler = std::move(handler);
    }

    namespace
    {
        std::mutex g_signupMutex;
        std::optional<SignupLogin> g_signup;
    }

    void SetSignupLogin(std::optional<SignupLogin> login)
    {
        std::lock_guard lock(g_signupMutex);
        g_signup = std::move(login);
    }

    std::optional<std::string> CheckEmail(const std::string& email)
    {
        const auto reply = Request({ { "op", "email_check" }, { "email", email } });
        if (!reply)
            return std::string(Connected() ? "timeout" : "not connected");
        if (!Bool(*reply, "ok"))
            return Str(*reply, "error");
        return Bool(*reply, "free") ? std::nullopt : std::optional<std::string>("email in use");
    }

    std::optional<uint64_t> Register(const std::string& gamertag, const std::string& key, std::string* error)
    {
        json request = { { "op", "register" }, { "gamertag", gamertag }, { "key", key } };
        {
            std::lock_guard lock(g_signupMutex);
            if (g_signup)
            {
                request["login"] = { { "email", g_signup->email }, { "password", g_signup->password },
                                     { "first_name", g_signup->firstName }, { "last_name", g_signup->lastName },
                                     { "birthdate", g_signup->birthdate }, { "country", g_signup->country } };
            }
        }
        const auto reply = Request(request);
        std::string why;
        if (!reply)
            why = Connected() ? "timeout" : "not connected";
        else if (!Bool(*reply, "ok"))
            why = Str(*reply, "error");
        else if (const uint64_t xuid = ParseHex64(Get(Get(*reply, "account"), "xuid")); (xuid >> 48) == 0x0009)
        {
            if (request.contains("login")) // kept with the account: sent once
                SetSignupLogin(std::nullopt);
            return xuid;
        }
        else
            why = "bad reply";
        if (error)
            *error = why;
        return std::nullopt;
    }

    std::optional<std::string> GenerateGamertag(std::string* error)
    {
        const auto reply = Request({ { "op", "generate_gamertag" } });
        std::string why;
        if (!reply)
            why = Connected() ? "timeout" : "not connected";
        else if (!Bool(*reply, "ok"))
            why = Str(*reply, "error");
        else if (std::string tag = Str(*reply, "gamertag"); !tag.empty() && tag.size() <= 15)
            return tag;
        else
            why = "bad reply";
        if (error)
            *error = why;
        return std::nullopt;
    }

    std::optional<std::string> SignIn(uint32_t user, uint64_t xuid, const std::string& gamertag,
                                      const PublicProfile& profile)
    {
        if (user >= kMaxUsers)
            return "bad user";
        {
            std::lock_guard lock(S().mutex);
            UserState& u = S().users[user];
            if (u.wanted && u.signedIn && u.xuid == xuid)
                return std::nullopt;
            u.wanted = true;
            u.signedIn = false;
            u.held = false;
            u.pending = true;
            u.xuid = xuid;
            u.gamertag = gamertag;
            u.profile = profile;
            u.titleId = S().config.titleId;
            u.title = S().config.client;
            u.rich.clear();
        }
        // Not connected: the next connection attempt decides (now, not after the retry wait); without a server the
        // user stays offline until signed in again (Reconnect), as a console that found no network.
        const auto error = Connect() ? DoSignIn(user) : std::optional<std::string>("not connected");
        std::lock_guard lock(S().mutex);
        if (UserState& u = S().users[user]; u.xuid == xuid) // (not signed out meanwhile)
        {
            u.pending = false;
            u.held = error.has_value();
        }
        return error;
    }

    void SetOnlineKey(uint32_t user, const std::array<uint8_t, 16>& key)
    {
        std::lock_guard lock(S().mutex);
        if (user < kMaxUsers)
            S().users[user].onlineKey = key;
    }

    std::string ConsoleProof(const std::array<uint8_t, 16>& onlineKey, const std::array<uint8_t, 16>& nonce, uint64_t xuid)
    {
        static constexpr char kKeyLabel[] = "XLS-LINK-v1 key", kSignInLabel[] = "XLS-LINK-v1 signin";
        uint8_t linkKey[32], proof[32];
        if (!HmacSha256(onlineKey.data(), onlineKey.size(), std::vector<uint8_t>(kKeyLabel, kKeyLabel + sizeof(kKeyLabel) - 1), linkKey))
            return {};
        std::vector<uint8_t> message(kSignInLabel, kSignInLabel + sizeof(kSignInLabel) - 1);
        message.push_back(0);
        message.insert(message.end(), nonce.begin(), nonce.end());
        const std::string id = std::format("{:016X}", xuid);
        message.insert(message.end(), id.begin(), id.end());
        if (!HmacSha256(linkKey, sizeof(linkKey), message, proof))
            return {};
        std::string hex;
        for (uint8_t b : proof)
            hex += std::format("{:02x}", b);
        return hex;
    }

    bool Connect()
    {
        State& s = S();
        std::unique_lock lock(s.mutex);
        if (s.connected)
            return true;
        if (!s.thread.joinable())
            return false;
        // Every address may take kConnectTimeout; one attempt that started before this call counts too.
        const uint64_t before = s.attempts;
        s.retryNow = true;
        s.attempted.notify_all();
        const auto limit = kConnectTimeout * int(1 + s.config.fallbacks.size()) + std::chrono::seconds(2);
        s.attempted.wait_for(lock, limit, [&] { return s.connected || s.attempts > before || s.stop; });
        return s.connected;
    }

    void Hold(uint32_t user)
    {
        std::lock_guard lock(S().mutex);
        if (user < kMaxUsers)
            S().users[user].held = true;
    }

    bool Held(uint32_t user)
    {
        std::lock_guard lock(S().mutex);
        return user < kMaxUsers && S().users[user].held && !S().users[user].pending && !S().users[user].signedIn;
    }

    std::optional<std::string> Reconnect(uint32_t user)
    {
        if (user >= kMaxUsers)
            return "bad user";
        bool wanted;
        {
            std::lock_guard lock(S().mutex);
            UserState& u = S().users[user];
            if (u.signedIn)
                return std::nullopt;
            u.held = false;
            u.pending = true;
            wanted = u.wanted && u.xuid;
        }
        Log("Live: user {} connects to Xbox LIVE again", user);
        std::optional<std::string> error;
        if (!Connect())
            error = "not connected";
        else if (wanted)
            error = DoSignIn(user);
        {
            std::lock_guard lock(S().mutex);
            S().users[user].pending = false;
            S().users[user].held = error.has_value();
        }
        // A profile the runtime has not signed in yet (no Xbox LIVE account): the runtime does it on Connected.
        if (!error && !wanted)
            Notify({ EventKind::Connected });
        return error;
    }

    bool SigningIn(uint32_t user)
    {
        std::lock_guard lock(S().mutex);
        return user < kMaxUsers && S().users[user].pending;
    }

    void SignOut(uint32_t user)
    {
        if (user >= kMaxUsers)
            return;
        bool was;
        {
            std::lock_guard lock(S().mutex);
            UserState& u = S().users[user];
            was = u.signedIn;
            u = UserState{};
        }
        if (was)
            SendLine({ { "op", "signout" }, { "user", user } });
    }

    void SignOutAllForExit()
    {
        std::vector<uint32_t> users;
        {
            std::lock_guard lock(S().mutex);
            for (uint32_t user = 0; user < kMaxUsers; user++)
                if (S().users[user].signedIn)
                {
                    users.push_back(user);
                    S().users[user] = UserState{};
                }
        }
        for (uint32_t user : users)
        {
            Log("Live: user {} signs out (the program is closing)", user);
            Request({ { "op", "signout" }, { "user", user } });
        }
    }

    bool SignedIn(uint32_t user)
    {
        std::lock_guard lock(S().mutex);
        return user < kMaxUsers && S().users[user].signedIn;
    }

    void SetPresence(uint32_t user, uint32_t titleId, const std::string& title, const std::string& rich)
    {
        if (user >= kMaxUsers)
            return;
        bool signedIn;
        {
            std::lock_guard lock(S().mutex);
            UserState& u = S().users[user];
            u.titleId = titleId;
            u.title = title;
            u.rich = rich;
            signedIn = u.signedIn;
        }
        if (signedIn)
            SendLine({ { "op", "presence" }, { "user", user }, { "title_id", std::format("{:08X}", titleId) },
                       { "title", title }, { "rich", rich } });
    }

    namespace
    {
        json WsJson(const WsCallRequest& c)
        {
            json r = { { "url", c.url }, { "method", c.method }, { "flags", c.flags }, { "req_schema", c.reqSchema },
                       { "req", Base64(c.req) }, { "resp_schema", c.respSchema }, { "resp_size", c.respSize } };
            if (c.user >= 0 && c.user < 4)
                r["user"] = c.user;
            return r;
        }

        WsResult WsResultOf(const json& reply)
        {
            WsResult out;
            out.status = uint32_t(Number(reply, "status"));
            out.hr = uint32_t(int64_t(Number(reply, "hr")));
            out.resp = FromBase64(Str(reply, "resp"));
            if (const auto it = reply.find("length"); it != reply.end() && it->is_number())
                out.length = it->get<uint32_t>();
            return out;
        }
    }

    std::optional<WsResult> WsCall(const WsCallRequest& call)
    {
        json request = WsJson(call);
        request["op"] = "ws_call";
        const auto reply = Request(std::move(request));
        if (!reply || !Bool(*reply, "ok"))
            return std::nullopt;
        return WsResultOf(*reply);
    }

    std::optional<uint32_t> WsBegin(const WsCallRequest& call)
    {
        json request = WsJson(call);
        request["op"] = "ws_begin";
        const auto reply = Request(std::move(request));
        if (!reply || !Bool(*reply, "ok"))
            return std::nullopt;
        return uint32_t(Number(*reply, "handle"));
    }

    std::optional<WsResult> WsResponse(uint32_t handle, const std::string& respSchema, uint32_t respSize,
                                       uint32_t flags)
    {
        const auto reply = Request({ { "op", "ws_response" }, { "handle", handle }, { "resp_schema", respSchema },
                                     { "resp_size", respSize }, { "flags", flags } });
        if (!reply || !Bool(*reply, "ok"))
            return std::nullopt;
        return WsResultOf(*reply);
    }

    std::optional<std::vector<uint8_t>> WsRead(uint32_t handle, uint32_t offset, uint32_t size)
    {
        const auto reply = Request({ { "op", "ws_read" }, { "handle", handle }, { "offset", offset }, { "size", size } });
        if (!reply || !Bool(*reply, "ok"))
            return std::nullopt;
        return FromBase64(Str(*reply, "data"));
    }

    void WsClose(uint32_t handle)
    {
        SendLine({ { "op", "ws_close" }, { "handle", handle } });
    }

    std::optional<XonReply> XonTask(int user, const std::vector<uint8_t>& schema, uint32_t index,
                                    const std::vector<uint8_t>& wire, uint32_t userBase, uint32_t bufSize,
                                    uint32_t defaultCount)
    {
        bool sent;
        {
            std::lock_guard lock(S().mutex);
            sent = S().xonSchemaSent;
        }
        if (!sent)
        {
            const auto reply = Request({ { "op", "xon_schema" }, { "blob", Base64(schema) } });
            if (!reply || !Bool(*reply, "ok"))
                return std::nullopt;
            std::lock_guard lock(S().mutex);
            S().xonSchemaSent = true;
        }
        json request = { { "op", "xon" }, { "index", index }, { "wire", Base64(wire) }, { "user_base", userBase },
                         { "buf_size", bufSize }, { "default_count", defaultCount } };
        if (user >= 0)
            request["user"] = user;
        const auto reply = Request(std::move(request));
        if (!reply || !Bool(*reply, "ok"))
            return std::nullopt;
        XonReply out;
        out.hr = uint32_t(int64_t(Number(*reply, "hr")));
        out.path = Str(*reply, "path");
        out.native = FromBase64(Str(*reply, "native"));
        return out;
    }

    std::optional<WebReply> Web(int user, const std::string& method, const std::string& url,
                                const std::vector<std::pair<std::string, std::string>>& headers,
                                const std::vector<uint8_t>& body)
    {
        json h = json::object();
        for (const auto& [name, value] : headers)
            h[name] = value;
        json request = { { "op", "web" }, { "method", method }, { "url", url }, { "headers", h },
                         { "body", Base64(body) } };
        if (user >= 0)
            request["user"] = user;
        const auto reply = Request(std::move(request));
        if (!reply || !Bool(*reply, "ok"))
            return std::nullopt;
        WebReply out;
        out.status = int(Number(*reply, "status"));
        if (const auto it = reply->find("headers"); it != reply->end() && it->is_object())
            for (const auto& [name, value] : it->items())
                out.headers.emplace_back(name, value.is_string() ? value.get<std::string>() : value.dump());
        out.body = FromBase64(Str(*reply, "body"));
        return out;
    }

    std::vector<uint8_t> GetContent(const std::string& package, const std::string& file)
    {
        const std::string key = package + "/" + file;
        {
            std::lock_guard lock(S().mutex);
            if (const auto it = S().content.find(key); it != S().content.end())
                return it->second;
        }
        const auto reply = Request({ { "op", "content_get" }, { "package", package }, { "file", file } });
        std::vector<uint8_t> bytes;
        if (reply && Bool(*reply, "ok"))
            bytes = FromBase64(Str(*reply, "data"));
        std::lock_guard lock(S().mutex);
        S().content[key] = bytes; // cache even an empty result: do not re-ask the server every redraw
        return bytes;
    }

    std::optional<std::string> LiveHive(const std::string& key)
    {
        std::lock_guard lock(S().mutex);
        const auto it = S().livehive.find(key);
        return it != S().livehive.end() ? std::optional<std::string>(it->second) : std::nullopt;
    }

    std::optional<PublicProfile> GetProfile(uint32_t user, uint64_t xuid)
    {
        {
            std::lock_guard lock(S().mutex);
            if (const auto it = S().profiles.find(xuid); it != S().profiles.end())
                return it->second;
        }
        const auto reply = Request({ { "op", "profile" }, { "user", user }, { "xuid", Hex64(xuid) } });
        if (!reply || !Bool(*reply, "ok"))
            return std::nullopt;
        const json& p = Get(*reply, "profile");
        PublicProfile profile;
        profile.gamertag = Str(Get(*reply, "account"), "gamertag");
        profile.created = I64(Get(*reply, "account"), "created");
        profile.tenure = int(Number(Get(*reply, "account"), "tenure"));
        profile.gamerscore = U32(p, "gamerscore");
        profile.motto = Str(p, "motto");
        profile.zone = U32(p, "zone");
        profile.reputation = float(Number(p, "reputation"));
        profile.picture = FromBase64(Str(p, "picture"));
        profile.pictureSmall = FromBase64(Str(p, "picture_small"));
        profile.name = Str(p, "name");
        profile.location = Str(p, "location");
        profile.bio = Str(p, "bio");
        std::lock_guard lock(S().mutex);
        S().profiles[xuid] = profile;
        return profile;
    }

    std::optional<std::string> UpdateProfile(uint32_t user, const PublicProfile& profile)
    {
        if (user >= kMaxUsers)
            return "bad user";
        json p;
        {
            std::lock_guard lock(S().mutex);
            UserState& u = S().users[user];
            // Kept for signing in again after a reconnect (the pictures stay as they were).
            u.profile.gamerscore = profile.gamerscore;
            u.profile.motto = profile.motto;
            u.profile.zone = profile.zone;
            u.profile.reputation = profile.reputation;
            u.profile.name = profile.name;
            u.profile.location = profile.location;
            u.profile.bio = profile.bio;
            if (!u.signedIn)
                return std::string("not signed in");
            p = ProfileJson(u.profile);
        }
        const auto reply = Request({ { "op", "profile_update" }, { "user", user }, { "profile", p } });
        if (!reply)
            return Connected() ? std::string("timeout") : std::string("not connected");
        if (!Bool(*reply, "ok"))
            return Str(*reply, "error");
        return std::nullopt;
    }

    std::vector<Friend> FriendsOf(uint32_t user, uint64_t xuid)
    {
        std::vector<Friend> out;
        const auto reply = Request({ { "op", "friends_of" }, { "user", user }, { "xuid", Hex64(xuid) } });
        if (!reply || !Bool(*reply, "ok"))
            return out;
        if (const auto it = reply->find("friends"); it != reply->end() && it->is_array())
            for (const json& j : *it)
                out.push_back(ToFriend(j));
        return out;
    }

    std::vector<RecentPlayer> RecentPlayers(uint32_t user)
    {
        // One answer serves the Guide's redraws (every tab change asks for the strip's online count).
        static std::mutex mutex;
        static std::array<std::pair<std::chrono::steady_clock::time_point, std::vector<RecentPlayer>>, kMaxUsers> cache;
        if (user >= kMaxUsers)
            return {};
        {
            std::lock_guard lock(mutex);
            if (cache[user].first.time_since_epoch().count() != 0 &&
                std::chrono::steady_clock::now() - cache[user].first < std::chrono::seconds(3))
                return cache[user].second;
        }
        std::vector<RecentPlayer> out;
        const auto reply = Request({ { "op", "recent_players" }, { "user", user } });
        if (!reply || !Bool(*reply, "ok"))
            return out;
        for (const json& j : Get(*reply, "players"))
        {
            RecentPlayer p;
            p.xuid = ParseHex64(Get(j, "xuid"));
            p.gamertag = Str(j, "gamertag");
            p.titleId = ParseHex32(Get(j, "title_id"));
            p.title = Str(j, "title");
            p.met = I64(j, "met");
            p.online = Bool(j, "online");
            out.push_back(std::move(p));
        }
        std::lock_guard lock(mutex);
        cache[user] = { std::chrono::steady_clock::now(), out };
        return out;
    }

    std::vector<Friend> Friends(uint32_t user)
    {
        std::lock_guard lock(S().mutex);
        return user < kMaxUsers ? S().users[user].friends : std::vector<Friend>();
    }

    std::vector<Message> Messages(uint32_t user)
    {
        std::lock_guard lock(S().mutex);
        return user < kMaxUsers ? S().users[user].messages : std::vector<Message>();
    }

    std::optional<Party> CurrentParty(uint32_t user)
    {
        std::lock_guard lock(S().mutex);
        return user < kMaxUsers ? S().users[user].party : std::nullopt;
    }

    std::vector<Chat> Chats(uint32_t user)
    {
        std::lock_guard lock(S().mutex);
        return user < kMaxUsers ? S().users[user].chats : std::vector<Chat>();
    }

    std::string VoiceChannel(uint32_t user)
    {
        std::lock_guard lock(S().mutex);
        return user < kMaxUsers ? S().users[user].channel : std::string("party");
    }

    namespace
    {
        std::optional<std::string> ChatRequest(json request, uint32_t user)
        {
            const auto reply = Request(std::move(request));
            if (!reply)
                return Connected() ? std::string("timeout") : std::string("not connected");
            if (!Bool(*reply, "ok"))
                return Str(*reply, "error");
            if (const auto it = reply->find("chat"); it != reply->end() && it->is_object() && user < kMaxUsers)
            {
                std::lock_guard lock(S().mutex);
                PutChat(S().users[user], *it);
            }
            return std::nullopt;
        }
    }

    std::optional<std::string> InviteToChat(uint32_t user, uint64_t xuid, const std::string& chat)
    {
        json request = { { "op", "chat_invite" }, { "user", user }, { "xuid", Hex64(xuid) } };
        if (!chat.empty())
            request["chat"] = chat;
        return ChatRequest(std::move(request), user);
    }

    std::optional<std::string> JoinChat(uint32_t user, const std::string& chat)
    {
        return ChatRequest({ { "op", "chat_join" }, { "user", user }, { "chat", chat } }, user);
    }

    std::optional<std::string> LeaveChat(uint32_t user, const std::string& chat)
    {
        const auto error = Simple({ { "op", "chat_leave" }, { "user", user }, { "chat", chat } });
        if (!error && user < kMaxUsers)
        {
            // The leaver gets no push: the chat leaves its list here.
            std::lock_guard lock(S().mutex);
            UserState& u = S().users[user];
            std::erase_if(u.chats, [&](const Chat& c) { return c.id == chat; });
            if (u.channel == "chat:" + chat)
                u.channel = "party";
        }
        return error;
    }

    std::optional<std::string> SetVoiceChannel(uint32_t user, const std::string& channel)
    {
        const auto reply = Request({ { "op", "voice_channel" }, { "user", user }, { "channel", channel } });
        if (!reply)
            return Connected() ? std::string("timeout") : std::string("not connected");
        if (!Bool(*reply, "ok"))
            return Str(*reply, "error");
        std::lock_guard lock(S().mutex);
        if (user < kMaxUsers)
            S().users[user].channel = Str(*reply, "channel").empty() ? channel : Str(*reply, "channel");
        return std::nullopt;
    }

    namespace
    {
        // A request that changes the friends list: the reply's friend replaces or joins the cached one.
        std::optional<std::string> FriendRequest(json request, uint32_t user, uint64_t removed = 0)
        {
            const auto reply = Request(std::move(request));
            if (!reply)
                return Connected() ? std::string("timeout") : std::string("not connected");
            if (!Bool(*reply, "ok"))
                return Str(*reply, "error");
            std::lock_guard lock(S().mutex);
            UserState& u = S().users[user];
            if (removed)
                std::erase_if(u.friends, [&](const Friend& x) { return x.xuid == removed; });
            if (const auto it = reply->find("friend"); it != reply->end() && it->is_object())
            {
                const Friend f = ToFriend(*it);
                std::erase_if(u.friends, [&](const Friend& x) { return x.xuid == f.xuid; });
                u.friends.push_back(f);
            }
            return std::nullopt;
        }
    }

    std::optional<std::string> AddFriend(uint32_t user, const std::string& gamertag)
    {
        return FriendRequest({ { "op", "friend_add" }, { "user", user }, { "gamertag", gamertag } }, user);
    }

    std::optional<std::string> AcceptFriend(uint32_t user, uint64_t xuid)
    {
        return FriendRequest({ { "op", "friend_accept" }, { "user", user }, { "xuid", Hex64(xuid) } }, user);
    }

    std::optional<std::string> DeclineFriend(uint32_t user, uint64_t xuid)
    {
        return FriendRequest({ { "op", "friend_decline" }, { "user", user }, { "xuid", Hex64(xuid) } }, user, xuid);
    }

    std::optional<std::string> RemoveFriend(uint32_t user, uint64_t xuid)
    {
        return FriendRequest({ { "op", "friend_remove" }, { "user", user }, { "xuid", Hex64(xuid) } }, user, xuid);
    }

    std::optional<std::string> SendLiveMessage(uint32_t user, const std::vector<uint64_t>& to, const std::string& text,
                                               const std::string& kind, uint32_t titleId, uint64_t sessionId,
                                               const std::vector<uint8_t>* voice)
    {
        json list = json::array();
        for (const uint64_t x : to)
            list.push_back(Hex64(x));
        json request = { { "op", "message_send" }, { "user", user }, { "to", list }, { "text", text }, { "kind", kind },
                         { "title_id", titleId ? std::format("{:08X}", titleId) : std::string() } };
        if (sessionId)
            request["session_id"] = Hex64(sessionId);
        if (voice && !voice->empty())
            request["attachment"] = { { "type", "voice" }, { "format", "adpcm16k" }, { "data", Base64(*voice) } };
        return Simple(std::move(request));
    }

    std::optional<std::string> BlockCommunications(uint32_t user, uint64_t xuid, bool block)
    {
        return Simple({ { "op", block ? "mute" : "unmute" }, { "user", user }, { "xuid", Hex64(xuid) } });
    }

    std::optional<std::vector<uint8_t>> MessageVoice(uint32_t user, uint32_t id, std::string* error)
    {
        const auto reply = Request({ { "op", "message_attachment" }, { "user", user }, { "message", id } });
        if (!reply || !Bool(*reply, "ok") || Str(*reply, "type") != "voice")
        {
            if (error)
                *error = !reply ? (Connected() ? "timeout" : "not connected")
                                : !Bool(*reply, "ok") ? Str(*reply, "error") : "not a voice message";
            return std::nullopt;
        }
        return FromBase64(Str(*reply, "data"));
    }

    std::optional<std::string> UpdateTitles(uint32_t user, const std::vector<TitlePlayed>& titles)
    {
        json list = json::array();
        for (const TitlePlayed& t : titles)
            list.push_back({ { "title_id", std::format("{:08X}", t.titleId) }, { "name", t.name },
                             { "achievements", t.achievements }, { "achievements_total", t.achievementsTotal },
                             { "gamerscore", t.gamerscore }, { "gamerscore_total", t.gamerscoreTotal },
                             { "last_played", t.lastPlayed } });
        return Simple({ { "op", "titles_update" }, { "user", user }, { "titles", list } });
    }

    std::optional<std::string> UpdateAchievements(uint32_t user, uint32_t titleId,
                                                  const std::vector<AchievementInfo>& achievements)
    {
        json list = json::array();
        for (const AchievementInfo& a : achievements)
            list.push_back({ { "id", a.id }, { "image_id", a.imageId }, { "gamerscore", a.gamerscore },
                             { "flags", a.flags }, { "earned", a.earned }, { "label", a.label },
                             { "description", a.description }, { "unachieved", a.unachieved } });
        return Simple({ { "op", "achievements_update" }, { "user", user },
                        { "title_id", std::format("{:08X}", titleId) }, { "achievements", list } });
    }

    std::optional<std::vector<TitlePlayed>> Titles(uint32_t user, uint64_t xuid)
    {
        const auto reply = Request({ { "op", "titles" }, { "user", user }, { "xuid", Hex64(xuid) } });
        if (!reply || !Bool(*reply, "ok"))
            return std::nullopt;
        std::vector<TitlePlayed> out;
        if (const auto it = reply->find("titles"); it != reply->end() && it->is_array())
            for (const json& j : *it)
                out.push_back({ ParseHex32(Get(j, "title_id")), Str(j, "name"), U32(j, "achievements"),
                                U32(j, "achievements_total"), U32(j, "gamerscore"), U32(j, "gamerscore_total"),
                                I64(j, "last_played") });
        return out;
    }

    std::optional<std::vector<AchievementInfo>> Achievements(uint32_t user, uint64_t xuid, uint32_t titleId)
    {
        const auto reply = Request({ { "op", "achievements" }, { "user", user }, { "xuid", Hex64(xuid) },
                                     { "title_id", std::format("{:08X}", titleId) } });
        if (!reply || !Bool(*reply, "ok"))
            return std::nullopt;
        std::vector<AchievementInfo> out;
        if (const auto it = reply->find("achievements"); it != reply->end() && it->is_array())
            for (const json& j : *it)
                out.push_back({ U32(j, "id"), U32(j, "image_id"), U32(j, "gamerscore"), U32(j, "flags"),
                                I64(j, "earned"), Str(j, "label"), Str(j, "description"), Str(j, "unachieved") });
        return out;
    }

    namespace
    {
        std::vector<Beacon> ToBeacons(const json& list)
        {
            std::vector<Beacon> out;
            if (list.is_array())
                for (const json& j : list)
                    out.push_back({ ParseHex32(Get(j, "title_id")), Str(j, "title_type"), Str(j, "text"),
                                    I64(j, "updated") });
            return out;
        }
    }

    std::optional<std::string> SetBeacon(uint32_t user, uint32_t titleId, const std::string& titleType,
                                         const std::string& text)
    {
        return Simple({ { "op", "beacon_set" }, { "user", user }, { "title_id", std::format("{:08X}", titleId) },
                        { "title_type", titleType }, { "text", text } });
    }

    std::optional<std::string> DeleteBeacon(uint32_t user, uint32_t titleId)
    {
        return Simple({ { "op", "beacon_delete" }, { "user", user }, { "title_id", std::format("{:08X}", titleId) } });
    }

    std::optional<std::vector<Beacon>> Beacons(uint32_t user, uint64_t xuid)
    {
        const auto reply = Request({ { "op", "beacons" }, { "user", user }, { "xuid", Hex64(xuid) } });
        if (!reply || !Bool(*reply, "ok"))
            return std::nullopt;
        return ToBeacons(Get(*reply, "beacons"));
    }

    std::optional<std::vector<FriendBeacons>> FriendsWithBeacons(uint32_t user)
    {
        const auto reply = Request({ { "op", "friends_beacons" }, { "user", user } });
        if (!reply || !Bool(*reply, "ok"))
            return std::nullopt;
        std::vector<FriendBeacons> out;
        if (const json& list = Get(*reply, "friends"); list.is_array())
            for (const json& j : list)
                out.push_back({ ParseHex64(Get(j, "xuid")), Str(j, "gamertag"), ToBeacons(Get(j, "beacons")) });
        return out;
    }

    std::optional<GamertagCheck> CheckGamertag(uint32_t user, const std::string& gamertag)
    {
        const auto reply = Request({ { "op", "gamertag_check" }, { "user", user }, { "gamertag", gamertag } });
        if (!reply || !Bool(*reply, "ok"))
            return std::nullopt;
        GamertagCheck check{ Bool(*reply, "available"), Str(*reply, "reason") };
        if (const json& list = Get(*reply, "suggestions"); list.is_array())
            for (const json& j : list)
                if (j.is_string())
                    check.suggestions.push_back(j.get<std::string>());
        return check;
    }

    std::optional<std::string> ChangeGamertag(uint32_t user, const std::string& gamertag)
    {
        return Simple({ { "op", "gamertag_change" }, { "user", user }, { "gamertag", gamertag } });
    }

    namespace
    {
        // Sessions of linked servers that a federated search returned: session id -> the result as the search showed
        // it. Its `server` is what session_join needs; the rest answers XSessionSearchByIds while our server has no
        // copy of the session yet (it has one once the session is joined). Bounded.
        struct RemoteSessions
        {
            std::mutex mutex;
            std::map<uint64_t, GameSessionInfo> sessions;
        };

        RemoteSessions& Remote()
        {
            static RemoteSessions remote;
            return remote;
        }

        void RememberRemote(const GameSessionInfo& info)
        {
            if (!info.remote || info.server.empty() || !info.id)
                return;
            RemoteSessions& r = Remote();
            std::lock_guard lock(r.mutex);
            if (r.sessions.size() >= 512 && !r.sessions.contains(info.id))
                r.sessions.clear();
            r.sessions[info.id] = info;
        }

        void ForgetRemote(uint64_t sessionId)
        {
            RemoteSessions& r = Remote();
            std::lock_guard lock(r.mutex);
            r.sessions.erase(sessionId);
        }

        std::string RemoteServerOf(uint64_t sessionId)
        {
            RemoteSessions& r = Remote();
            std::lock_guard lock(r.mutex);
            const auto it = r.sessions.find(sessionId);
            return it == r.sessions.end() ? std::string() : it->second.server;
        }
    }

    std::optional<std::string> CreateGameSession(uint32_t user, uint64_t sessionId, uint32_t flags, uint32_t publicSlots,
                                                 uint32_t privateSlots, std::span<const uint8_t> key,
                                                 std::span<const uint8_t> xnaddr)
    {
        json request = { { "op", "session_create" }, { "user", user }, { "session_id", Hex64(sessionId) },
                         { "flags", flags }, { "public_slots", publicSlots }, { "private_slots", privateSlots } };
        if (key.size() == 16 && xnaddr.size() == 0x24)
        {
            request["key"] = HexBytes(key);
            request["xnaddr"] = HexBytes(xnaddr);
        }
        return Simple(std::move(request));
    }

    std::optional<std::string> DeleteGameSession(uint32_t user, uint64_t sessionId)
    {
        auto error = Simple({ { "op", "session_delete" }, { "user", user }, { "session_id", Hex64(sessionId) } });
        if (!error)
            ForgetRemote(sessionId);
        return error;
    }

    namespace
    {
        json XuidList(const std::vector<uint64_t>& xuids)
        {
            json list = json::array();
            for (const uint64_t x : xuids)
                list.push_back(Hex64(x));
            return list;
        }
    }

    std::optional<std::string> JoinGameSession(uint32_t user, uint64_t sessionId, const std::vector<uint64_t>& xuids)
    {
        json request = { { "op", "session_join" }, { "user", user }, { "session_id", Hex64(sessionId) },
                         { "xuids", XuidList(xuids) } };
        // A session found on a linked server is joined through ours, which asks that server ("server" is the name the
        // search result carried); a local session is joined as before.
        if (const std::string server = RemoteServerOf(sessionId); !server.empty())
            request["server"] = server;
        return Simple(std::move(request));
    }

    std::optional<std::string> LeaveGameSession(uint32_t user, uint64_t sessionId, const std::vector<uint64_t>& xuids)
    {
        return Simple({ { "op", "session_leave" }, { "user", user }, { "session_id", Hex64(sessionId) },
                        { "xuids", XuidList(xuids) } });
    }

    std::optional<std::string> ModifyGameSession(uint32_t user, uint64_t sessionId, uint32_t flags, uint32_t publicSlots,
                                                 uint32_t privateSlots)
    {
        return Simple({ { "op", "session_modify" }, { "user", user }, { "session_id", Hex64(sessionId) },
                        { "flags", flags }, { "public_slots", publicSlots }, { "private_slots", privateSlots } });
    }

    std::optional<std::string> SetGameSessionPlaying(uint32_t user, uint64_t sessionId, bool playing)
    {
        return Simple({ { "op", "session_state" }, { "user", user }, { "session_id", Hex64(sessionId) },
                        { "state", playing ? "playing" : "lobby" } });
    }

    namespace
    {
        GameSessionInfo ParseGameSession(const json& j)
        {
            GameSessionInfo info;
            info.id = ParseHex64(Get(j, "id"));
            info.host = ParseHex64(Get(j, "host"));
            info.titleId = ParseHex32(Get(j, "title_id"));
            info.flags = uint32_t(I64(j, "flags"));
            info.publicSlots = uint32_t(I64(j, "public_slots"));
            info.privateSlots = uint32_t(I64(j, "private_slots"));
            if (const json& members = Get(j, "members"); members.is_array())
                for (const json& m : members)
                    info.members.push_back(ParseHex64(Get(m, "xuid")));
            info.playing = Str(j, "state") == "playing";
            info.remote = Bool(j, "remote");
            if (info.remote)
                info.server = Str(j, "server");
            info.qos = FromBase64(Str(j, "qos"));
            auto hex = [](const std::string& s) {
                std::vector<uint8_t> out;
                for (size_t i = 0; i + 1 < s.size(); i += 2)
                    out.push_back(uint8_t(std::strtoul(s.substr(i, 2).c_str(), nullptr, 16)));
                return out;
            };
            info.xnaddr = hex(Str(j, "xnaddr"));
            info.key = hex(Str(j, "key"));
            if (info.xnaddr.size() != 0x24 || info.key.size() != 16)
                info.xnaddr.clear(), info.key.clear();
            if (const json& attributes = Get(j, "attributes"); attributes.is_object())
                for (const auto& [id, value] : attributes.items())
                    if (value.is_string())
                        info.attributes[uint32_t(std::strtoul(id.c_str(), nullptr, 16))] =
                            FromBase64(value.get<std::string>());
            return info;
        }

        json AttributeObject(const std::map<uint32_t, std::vector<uint8_t>>& attributes)
        {
            json out = json::object();
            for (const auto& [id, value] : attributes)
                out[std::format("{:08X}", id)] = Base64(value);
            return out;
        }
    }

    std::optional<GameSessionInfo> GameSession(uint32_t user, uint64_t sessionId)
    {
        const auto reply = Request({ { "op", "session" }, { "user", user }, { "session_id", Hex64(sessionId) } });
        if (!reply || !Bool(*reply, "ok") || !Get(*reply, "session").is_object())
        {
            // A result of a federated search that was not joined: our server has no copy of it, so it is answered as
            // the search showed it.
            if (reply)
            {
                RemoteSessions& r = Remote();
                std::lock_guard lock(r.mutex);
                if (const auto it = r.sessions.find(sessionId); it != r.sessions.end())
                    return it->second;
            }
            return std::nullopt;
        }
        return ParseGameSession(Get(*reply, "session"));
    }

    std::optional<std::string> SetGameSessionAttributes(uint32_t user, uint64_t sessionId,
                                                        const std::map<uint32_t, std::vector<uint8_t>>& attributes)
    {
        return Simple({ { "op", "session_attributes" }, { "user", user }, { "session_id", Hex64(sessionId) },
                        { "attributes", AttributeObject(attributes) } });
    }

    namespace
    {
        // The filters of a search or ticket: a plain value is the attribute's bytes (base64); an operator makes it
        // {"op", "value"} with the number (when given) or the bytes.
        json FilterObject(const std::map<uint32_t, std::vector<uint8_t>>& filters, const SessionQuery& query)
        {
            json out = json::object();
            for (const auto& [id, bytes] : filters)
            {
                const std::string key = std::format("{:08X}", id);
                const auto op = query.ops.find(id);
                if (op == query.ops.end() || op->second.op.empty())
                    out[key] = Base64(bytes);
                else if (op->second.number)
                    out[key] = { { "op", op->second.op }, { "value", *op->second.number } };
                else
                    out[key] = { { "op", op->second.op }, { "value", Base64(bytes) } };
            }
            for (const auto& [id, op] : query.ops)
                if (!filters.contains(id) && !op.op.empty() && op.number)
                    out[std::format("{:08X}", id)] = { { "op", op.op }, { "value", *op.number } };
            return out;
        }

        // rank, rank_by and rank_target of a search or ticket (left out when not set).
        void AddRank(json& request, const SessionQuery& query)
        {
            if (!query.rank.empty())
                request["rank"] = query.rank;
            if (query.rankBy)
                request["rank_by"] = std::format("{:08X}", *query.rankBy);
            if (query.rankTarget)
                request["rank_target"] = *query.rankTarget;
        }

        std::string ReplyError(const std::optional<json>& reply)
        {
            if (!reply)
                return Connected() ? std::string("timeout") : std::string("not connected");
            return Str(*reply, "error");
        }
    }

    std::optional<std::vector<GameSessionInfo>> SearchGameSessions(
        uint32_t user, const std::map<uint32_t, std::vector<uint8_t>>& filters, uint32_t players, uint32_t maxResults,
        const SessionQuery& query, std::string* error)
    {
        json request = { { "op", "session_search" }, { "user", user }, { "filters", FilterObject(filters, query) },
                         { "players", players }, { "max_results", maxResults },
                         { "federated", true } }; // the linked servers' sessions too (an older server ignores it)
        AddRank(request, query);
        const auto reply = Request(std::move(request));
        if (!reply || !Bool(*reply, "ok"))
        {
            if (error)
                *error = ReplyError(reply);
            return std::nullopt;
        }
        std::vector<GameSessionInfo> out;
        if (const json& list = Get(*reply, "sessions"); list.is_array())
            for (const json& j : list)
                if (j.is_object())
                {
                    out.push_back(ParseGameSession(j));
                    RememberRemote(out.back());
                }
        return out;
    }

    std::optional<uint64_t> QueueMatch(uint32_t user, const MatchRequest& match, std::string* error)
    {
        json request = { { "op", "match_queue" }, { "user", user }, { "filters", FilterObject(match.filters, match.query) },
                         { "players", match.players }, { "min_players", match.minPlayers },
                         { "max_players", match.maxPlayers }, { "timeout_s", match.timeoutSeconds } };
        AddRank(request, match.query);
        const auto reply = Request(std::move(request));
        const json& ticket = reply ? Get(*reply, "ticket") : Get(json(), "ticket");
        if (!reply || !Bool(*reply, "ok") || !ticket.is_number_integer())
        {
            if (error)
                *error = ReplyError(reply);
            return std::nullopt;
        }
        return ticket.get<uint64_t>();
    }

    std::optional<std::string> CancelMatch(uint32_t user, uint64_t ticket)
    {
        return Simple({ { "op", "match_cancel" }, { "user", user }, { "ticket", ticket } });
    }

    std::optional<std::string> SetGameSessionQos(uint32_t user, uint64_t sessionId, const std::vector<uint8_t>& data)
    {
        return Simple({ { "op", "session_qos" }, { "user", user }, { "session_id", Hex64(sessionId) },
                        { "qos", Base64(data) } });
    }

    namespace
    {
        json StatsValueJson(const StatsValue& v)
        {
            json j = { { "id", v.id }, { "type", v.type } };
            if (v.type == 3 || v.type == 5)
                j["value"] = v.real;
            else
                j["value"] = v.integer;
            return j;
        }

        json StatsSpecsJson(const std::vector<StatsSpec>& specs)
        {
            json list = json::array();
            for (const StatsSpec& s : specs)
                list.push_back({ { "view", s.view }, { "columns", s.columns } });
            return list;
        }

        std::optional<std::vector<StatsView>> ToStatsViews(const std::optional<json>& reply)
        {
            if (!reply || !Bool(*reply, "ok"))
                return std::nullopt;
            std::vector<StatsView> out;
            if (const json& views = Get(*reply, "views"); views.is_array())
                for (const json& v : views)
                {
                    StatsView view{ U32(v, "view"), U32(v, "total"), {} };
                    if (const json& rows = Get(v, "rows"); rows.is_array())
                        for (const json& r : rows)
                        {
                            StatsRow row{ ParseHex64(Get(r, "xuid")), Str(r, "gamertag"), U32(r, "rank"),
                                          I64(r, "rating"), {} };
                            if (const json& cols = Get(r, "columns"); cols.is_array())
                                for (const json& c : cols)
                                {
                                    StatsValue value{ uint16_t(U32(c, "id")), uint8_t(U32(c, "type")), 0, 0 };
                                    if (value.type == 3 || value.type == 5)
                                        value.real = Number(c, "value");
                                    else
                                        value.integer = I64(c, "value");
                                    row.columns.push_back(value);
                                }
                            view.rows.push_back(std::move(row));
                        }
                    out.push_back(std::move(view));
                }
            return out;
        }
    }

    std::optional<std::string> WriteStats(uint32_t user, uint32_t titleId, uint64_t xuid,
                                          const std::vector<StatsViewWrite>& views)
    {
        json list = json::array();
        for (const StatsViewWrite& v : views)
        {
            json columns = json::array();
            for (const StatsWrite& c : v.columns)
            {
                json j = StatsValueJson(c.value);
                j["aggregation"] = c.aggregation;
                columns.push_back(std::move(j));
            }
            list.push_back({ { "view", v.view }, { "columns", std::move(columns) } });
        }
        return Simple({ { "op", "stats_write" }, { "user", user }, { "title_id", std::format("{:08X}", titleId) },
                        { "xuid", Hex64(xuid) }, { "views", std::move(list) } });
    }

    std::optional<std::vector<StatsView>> ReadStats(uint32_t user, uint32_t titleId, const std::vector<uint64_t>& xuids,
                                                    const std::vector<StatsSpec>& specs)
    {
        json list = json::array();
        for (const uint64_t x : xuids)
            list.push_back(Hex64(x));
        return ToStatsViews(Request({ { "op", "stats_read" }, { "user", user },
                                      { "title_id", std::format("{:08X}", titleId) }, { "xuids", std::move(list) },
                                      { "views", StatsSpecsJson(specs) } }));
    }

    std::optional<std::vector<StatsView>> EnumerateStats(uint32_t user, uint32_t titleId, const std::string& by,
                                                         int64_t pivot, uint32_t rows,
                                                         const std::vector<StatsSpec>& specs)
    {
        json request = { { "op", "stats_enumerate" }, { "user", user }, { "title_id", std::format("{:08X}", titleId) },
                         { "by", by }, { "rows", rows }, { "views", StatsSpecsJson(specs) } };
        if (by == "xuid")
            request["xuid"] = Hex64(uint64_t(pivot));
        else
            request[by] = pivot;
        return ToStatsViews(Request(std::move(request)));
    }

    std::optional<std::string> ResetStats(uint32_t user, uint32_t titleId, uint32_t view)
    {
        return Simple({ { "op", "stats_reset" }, { "user", user }, { "title_id", std::format("{:08X}", titleId) },
                        { "view", view } });
    }

    namespace
    {
        StorageEntry ToStorageEntry(const json& j)
        {
            StorageEntry e;
            e.path = Str(j, "path");
            e.name = Str(j, "name");
            e.size = uint64_t(I64(j, "size"));
            e.owner = ParseHex64(Get(j, "owner"));
            e.titleId = uint32_t(ParseHex64(Get(j, "title_id")));
            e.created = I64(j, "created");
            e.modified = I64(j, "modified");
            e.sha256 = Str(j, "sha256");
            return e;
        }
    }

    std::optional<std::string> StorageUpload(uint32_t user, uint32_t titleId, const std::string& path,
                                             const std::vector<uint8_t>& data)
    {
        const std::string title = std::format("{:08X}", titleId);
        std::string upload;
        size_t offset = 0;
        for (;;)
        {
            const size_t n = std::min<size_t>(kStorageChunk, data.size() - offset);
            const std::vector<uint8_t> part(data.begin() + offset, data.begin() + offset + n);
            json request = { { "op", "storage_put" }, { "user", user }, { "title_id", title }, { "offset", offset },
                             { "data", Base64(part) } };
            if (upload.empty())
            {
                request["path"] = path;
                request["size"] = data.size();
            }
            else
                request["upload"] = upload;
            const auto reply = Request(std::move(request));
            if (!reply || !Bool(*reply, "ok"))
            {
                if (!upload.empty()) // an upload the server did not end: let it go
                    Simple({ { "op", "storage_put" }, { "user", user }, { "title_id", title }, { "upload", upload },
                             { "abort", true } });
                return ReplyError(reply);
            }
            offset += n;
            if (Bool(*reply, "complete"))
                return std::nullopt;
            upload = Str(*reply, "upload");
            if (upload.empty() || (n == 0 && offset < data.size()))
                return std::string("bad upload");
        }
    }

    std::optional<StorageFile> StorageDownload(uint32_t user, uint32_t titleId, const std::string& path,
                                               uint32_t limit, std::string* error)
    {
        const std::string title = std::format("{:08X}", titleId);
        StorageFile file;
        for (;;)
        {
            const auto reply = Request({ { "op", "storage_get" }, { "user", user }, { "title_id", title },
                                         { "path", path }, { "offset", file.data.size() },
                                         { "length", kStorageChunk } });
            if (!reply || !Bool(*reply, "ok"))
            {
                if (error)
                    *error = ReplyError(reply);
                return std::nullopt;
            }
            if (file.data.empty())
            {
                file.info = ToStorageEntry(*reply);
                file.info.size = uint64_t(I64(*reply, "size"));
                file.info.path = path;
                if (file.info.size > limit)
                {
                    if (error)
                        *error = "too large";
                    return std::nullopt;
                }
            }
            const std::vector<uint8_t> part = FromBase64(Str(*reply, "data"));
            file.data.insert(file.data.end(), part.begin(), part.end());
            if (Bool(*reply, "eof"))
                return file;
            if (part.empty() || file.data.size() > limit)
            {
                if (error)
                    *error = "bad reply";
                return std::nullopt;
            }
        }
    }

    std::optional<StorageList> StorageEnumerate(uint32_t user, uint32_t titleId, const std::string& path,
                                                uint32_t start, uint32_t max, std::string* error)
    {
        const auto reply = Request({ { "op", "storage_list" }, { "user", user },
                                     { "title_id", std::format("{:08X}", titleId) }, { "path", path },
                                     { "start", start }, { "max", max } });
        if (!reply || !Bool(*reply, "ok"))
        {
            if (error)
                *error = ReplyError(reply);
            return std::nullopt;
        }
        StorageList list;
        list.total = U32(*reply, "total");
        list.used = uint64_t(I64(*reply, "used"));
        list.quota = uint64_t(I64(*reply, "quota"));
        for (const json& i : Get(*reply, "items"))
            list.items.push_back(ToStorageEntry(i));
        return list;
    }

    std::optional<std::string> StorageDelete(uint32_t user, uint32_t titleId, const std::string& path)
    {
        return Simple({ { "op", "storage_delete" }, { "user", user }, { "title_id", std::format("{:08X}", titleId) },
                        { "path", path } });
    }

    namespace
    {
        ContentOffer ToContentOffer(const json& j)
        {
            ContentOffer o;
            o.offer = ParseHex64(Get(j, "offer"));
            o.kind = Str(j, "kind");
            o.titleId = ParseHex32(Get(j, "title_id"));
            o.mediaId = ParseHex32(Get(j, "media_id"));
            o.version = U32(j, "version");
            o.baseVersion = U32(j, "base_version");
            o.name = Str(j, "name");
            o.description = Str(j, "description");
            o.publisher = Str(j, "publisher");
            o.titleName = Str(j, "title_name");
            o.size = uint64_t(I64(j, "size"));
            o.points = U32(j, "points");
            o.contentId = Str(j, "content_id");
            o.sha1 = Str(j, "sha1");
            o.sha256 = Str(j, "sha256");
            o.file = Str(j, "file");
            o.required = Bool(j, "required");
            o.owned = Bool(j, "owned");
            o.port = uint16_t(U32(j, "port"));
            o.path = Str(j, "path");
            return o;
        }

        std::optional<json> ContentRequest(json request, std::string* error)
        {
            auto reply = Request(std::move(request));
            if (!reply || !Bool(*reply, "ok"))
            {
                if (error)
                    *error = ReplyError(reply);
                return std::nullopt;
            }
            if (error)
                error->clear();
            return reply;
        }
    }

    std::optional<ContentLink> ContentLinkOf(const ContentOffer& o)
    {
        if (o.path.empty() || o.port == 0)
            return std::nullopt;
        ContentLink l;
        l.offer = o.offer;
        l.port = o.port;
        l.path = o.path;
        l.size = o.size;
        l.sha256 = o.sha256;
        l.titleId = o.titleId;
        l.name = o.name;
        l.kind = o.kind;
        std::string host;
        {
            std::lock_guard lock(S().mutex);
            host = S().server.first;
        }
        if (host.empty())
            return std::nullopt;
        if (host.find(':') != std::string::npos && host.front() != '[')
            host = "[" + host + "]";
        l.url = std::format("http://{}:{}{}", host, o.port, o.path);
        return l;
    }

    std::optional<ContentOffer> ContentTitleUpdate(uint32_t user, uint32_t titleId, uint32_t mediaId, uint32_t version,
                                                   uint32_t baseVersion, std::string* error)
    {
        json request = { { "op", "content_tu" }, { "user", user }, { "title_id", std::format("{:08X}", titleId) },
                         { "version", version } };
        if (mediaId)
            request["media_id"] = std::format("{:08X}", mediaId);
        if (baseVersion != 0xFFFFFFFF)
            request["base_version"] = baseVersion;
        const auto reply = ContentRequest(std::move(request), error);
        if (!reply)
            return std::nullopt;
        const json& update = Get(*reply, "update");
        if (!update.is_object())
            return std::nullopt; // up to date (*error is empty)
        return ToContentOffer(update);
    }

    std::optional<std::vector<ContentOffer>> ContentOffers(uint32_t user, uint32_t titleId, const std::string& kind,
                                                           std::string* error)
    {
        const auto reply = ContentRequest({ { "op", "content_offers" }, { "user", user },
                                            { "title_id", std::format("{:08X}", titleId) }, { "kind", kind } },
                                          error);
        if (!reply)
            return std::nullopt;
        std::vector<ContentOffer> offers;
        for (const json& j : Get(*reply, "offers"))
            offers.push_back(ToContentOffer(j));
        return offers;
    }

    std::optional<ContentOffer> ContentOfferInfo(uint32_t user, uint64_t offer, std::vector<uint8_t>* thumbnail,
                                                 std::string* error)
    {
        const auto reply =
            ContentRequest({ { "op", "content_offer" }, { "user", user }, { "offer", Hex64(offer) } }, error);
        if (!reply)
            return std::nullopt;
        if (thumbnail)
            *thumbnail = FromBase64(Str(*reply, "thumbnail"));
        return ToContentOffer(*reply);
    }

    std::optional<ContentOffer> ContentPurchase(uint32_t user, uint64_t offer, bool* purchased, std::string* error)
    {
        const auto reply =
            ContentRequest({ { "op", "content_purchase" }, { "user", user }, { "offer", Hex64(offer) } }, error);
        if (!reply)
            return std::nullopt;
        if (purchased)
            *purchased = Bool(*reply, "purchased");
        return ToContentOffer(Get(*reply, "offer"));
    }

    std::optional<ContentLink> ContentGetLink(uint32_t user, uint64_t offer, std::string* error)
    {
        const auto reply =
            ContentRequest({ { "op", "content_link" }, { "user", user }, { "offer", Hex64(offer) } }, error);
        if (!reply)
            return std::nullopt;
        ContentOffer o = ToContentOffer(Get(*reply, "offer"));
        o.path = Str(*reply, "path");
        o.port = uint16_t(U32(*reply, "port"));
        const auto link = ContentLinkOf(o);
        if (!link && error)
            *error = "no link";
        return link;
    }

    std::optional<std::vector<ContentLicense>> ContentLicenses(uint32_t user, std::string* error)
    {
        const auto reply = ContentRequest({ { "op", "content_licenses" }, { "user", user } }, error);
        if (!reply)
            return std::nullopt;
        std::vector<ContentLicense> licenses;
        for (const json& j : Get(*reply, "licenses"))
        {
            ContentLicense l;
            l.offer = ParseHex64(Get(j, "offer"));
            l.titleId = ParseHex32(Get(j, "title_id"));
            l.at = I64(j, "at");
            l.name = Str(j, "name");
            l.available = Bool(j, "available");
            licenses.push_back(std::move(l));
        }
        return licenses;
    }

    std::optional<std::string> MarkMessageRead(uint32_t user, uint32_t id)
    {
        const auto error = Simple({ { "op", "message_read" }, { "user", user }, { "message", id } });
        if (!error)
        {
            std::lock_guard lock(S().mutex);
            for (Message& m : S().users[user].messages)
                if (m.id == id)
                    m.read = true;
        }
        return error;
    }

    std::optional<std::string> DeleteMessage(uint32_t user, uint32_t id)
    {
        const auto error = Simple({ { "op", "message_delete" }, { "user", user }, { "message", id } });
        if (!error)
        {
            std::lock_guard lock(S().mutex);
            std::erase_if(S().users[user].messages, [&](const Message& m) { return m.id == id; });
        }
        return error;
    }

    namespace
    {
        std::optional<std::string> PartyRequest(json request, uint32_t user)
        {
            const auto reply = Request(std::move(request));
            if (!reply)
                return Connected() ? std::string("timeout") : std::string("not connected");
            if (!Bool(*reply, "ok"))
                return Str(*reply, "error");
            if (const auto it = reply->find("party"); it != reply->end())
            {
                std::lock_guard lock(S().mutex);
                S().users[user].party = ToParty(*it);
            }
            return std::nullopt;
        }
    }

    std::optional<std::string> CreateParty(uint32_t user)
    {
        return PartyRequest({ { "op", "party_create" }, { "user", user } }, user);
    }

    std::optional<std::string> InviteToParty(uint32_t user, uint64_t xuid)
    {
        return Simple({ { "op", "party_invite" }, { "user", user }, { "xuid", Hex64(xuid) } });
    }

    std::optional<std::string> JoinParty(uint32_t user, const std::string& party)
    {
        return PartyRequest({ { "op", "party_join" }, { "user", user }, { "party", party } }, user);
    }

    namespace
    {
        InviteInfo ToInviteInfo(const json& j)
        {
            InviteInfo info;
            info.sessionId = ParseHex64(Get(j, "session_id"));
            info.titleId = ParseHex32(Get(j, "title_id"));
            info.fromInvite = Bool(j, "from_invite");
            if (const auto host = j.find("host"); host != j.end() && host->is_object())
            {
                info.host = ParseHex64(Get(*host, "xuid"));
                info.hostGamertag = Str(*host, "gamertag");
            }
            if (const auto inviter = j.find("inviter"); inviter != j.end() && inviter->is_object())
            {
                info.inviter = ParseHex64(Get(*inviter, "xuid"));
                info.inviterGamertag = Str(*inviter, "gamertag");
            }
            return info;
        }

        // A request whose reply is an InviteInfo: nullopt on success, else the error text.
        std::optional<std::string> InviteRequest(json request, InviteInfo& info)
        {
            const auto reply = Request(std::move(request));
            if (!reply)
                return Connected() ? std::string("timeout") : std::string("not connected");
            if (!Bool(*reply, "ok"))
                return Str(*reply, "error");
            info = ToInviteInfo(*reply);
            return std::nullopt;
        }

        // A request whose reply lists what became of each invitee.
        std::optional<std::string> InviteResults(json request, std::vector<InviteResult>* results)
        {
            const auto reply = Request(std::move(request));
            if (!reply)
                return Connected() ? std::string("timeout") : std::string("not connected");
            if (!Bool(*reply, "ok"))
                return Str(*reply, "error");
            if (results)
            {
                results->clear();
                for (const json& r : Get(*reply, "results"))
                    results->push_back({ ParseHex64(Get(r, "xuid")), Bool(r, "ok"), Str(r, "error") });
            }
            return std::nullopt;
        }
    }

    std::optional<std::string> SendGameInvites(uint32_t user, const std::vector<uint64_t>& to, uint64_t sessionId,
                                               const std::string& text, std::vector<InviteResult>* results)
    {
        json list = json::array();
        for (const uint64_t x : to)
            list.push_back(Hex64(x));
        json request = { { "op", "invite_send" }, { "user", user }, { "to", list }, { "text", text } };
        if (sessionId)
            request["session_id"] = Hex64(sessionId);
        return InviteResults(std::move(request), results);
    }

    std::optional<std::string> InvitePartyToGame(uint32_t user, std::vector<InviteResult>* results)
    {
        return InviteResults({ { "op", "party_invite_game" }, { "user", user } }, results);
    }

    // The invite is used up on the server: it leaves the cached messages too.
    namespace
    {
        void ForgetMessage(uint32_t user, uint32_t id)
        {
            std::lock_guard lock(S().mutex);
            std::erase_if(S().users[user].messages, [&](const Message& m) { return m.id == id; });
        }
    }

    std::optional<std::string> AcceptGameInvite(uint32_t user, uint32_t messageId, InviteInfo& info)
    {
        const auto error = InviteRequest({ { "op", "invite_accept" }, { "user", user }, { "message", messageId } }, info);
        if (!error)
            ForgetMessage(user, messageId);
        return error;
    }

    std::optional<std::string> DeclineGameInvite(uint32_t user, uint32_t messageId)
    {
        const auto error = Simple({ { "op", "invite_decline" }, { "user", user }, { "message", messageId } });
        if (!error)
            ForgetMessage(user, messageId);
        return error;
    }

    std::optional<std::string> JoinFriendsGame(uint32_t user, uint64_t friendXuid, InviteInfo& info)
    {
        return InviteRequest({ { "op", "join_game" }, { "user", user }, { "xuid", Hex64(friendXuid) } }, info);
    }

    void SetPlayedTitles(uint32_t user, std::vector<TitleSummary> titles)
    {
        if (user >= kMaxUsers)
            return;
        bool signedIn;
        {
            std::lock_guard lock(S().mutex);
            S().users[user].titles = std::move(titles);
            signedIn = S().users[user].signedIn;
        }
        if (signedIn)
            SendTitles(user);
    }

    std::vector<TitleSummary> TitlesOf(uint32_t user, uint64_t xuid)
    {
        std::vector<TitleSummary> out;
        const auto reply = Request({ { "op", "titles_of" }, { "user", user }, { "xuid", Hex64(xuid) } });
        if (!reply || !Bool(*reply, "ok"))
            return out;
        for (const json& j : Get(*reply, "titles"))
        {
            TitleSummary t;
            t.titleId = uint32_t(std::strtoul(Str(j, "id").c_str(), nullptr, 16));
            t.name = Str(j, "name");
            t.achievements = U32(j, "achievements");
            t.earned = U32(j, "earned");
            t.gamerscore = U32(j, "gamerscore");
            t.tile = FromBase64(Str(j, "tile"));
            out.push_back(std::move(t));
        }
        return out;
    }

    std::optional<std::string> OnlineStatus(uint32_t user, const std::string& status)
    {
        json request = { { "op", "status" }, { "user", user } };
        if (!status.empty())
            request["status"] = status;
        const auto reply = Request(std::move(request));
        if (!reply || !Bool(*reply, "ok"))
            return std::nullopt;
        return Str(*reply, "status");
    }

    std::optional<std::string> SendFeedback(uint32_t user, uint64_t xuid, const std::string& kind,
                                            const std::string& category, const std::string& reason)
    {
        return Simple({ { "op", "feedback" }, { "user", user }, { "xuid", Hex64(xuid) }, { "kind", kind },
                        { "category", category }, { "reason", reason } });
    }

    std::vector<AchievementSummary> TitleAchievementsOf(uint32_t user, uint64_t xuid, uint32_t titleId)
    {
        std::vector<AchievementSummary> out;
        const auto reply = Request({ { "op", "title_achievements_of" }, { "user", user }, { "xuid", Hex64(xuid) },
                                     { "title_id", std::format("{:08X}", titleId) } });
        if (!reply || !Bool(*reply, "ok"))
            return out;
        for (const json& j : Get(*reply, "achievements"))
        {
            AchievementSummary a;
            a.name = Str(j, "name");
            a.description = Str(j, "description");
            a.unachieved = Str(j, "unachieved");
            a.gamerscore = U32(j, "gamerscore");
            a.earned = Bool(j, "earned");
            a.shown = Bool(j, "shown");
            const json& time = Get(j, "time");
            a.time = time.is_number_unsigned() ? time.get<uint64_t>() : 0;
            out.push_back(std::move(a));
        }
        return out;
    }

    std::optional<std::string> JoinFriendsParty(uint32_t user, uint64_t friendXuid)
    {
        return PartyRequest({ { "op", "party_join" }, { "user", user }, { "friend", Hex64(friendXuid) } }, user);
    }

    std::optional<std::string> KickFromParty(uint32_t user, uint64_t xuid)
    {
        return PartyRequest({ { "op", "party_kick" }, { "user", user }, { "xuid", Hex64(xuid) } }, user);
    }

    std::optional<std::string> SetPartyInviteOnly(uint32_t user, bool inviteOnly)
    {
        return PartyRequest({ { "op", "party_settings" }, { "user", user }, { "invite_only", inviteOnly } }, user);
    }

    std::optional<std::string> LeaveParty(uint32_t user)
    {
        const auto error = Simple({ { "op", "party_leave" }, { "user", user } });
        if (!error)
        {
            std::lock_guard lock(S().mutex);
            S().users[user].party.reset();
        }
        return error;
    }
}

namespace live::detail
{
    struct VoiceTarget
    {
        bool active = false;
        std::string host;
        uint16_t port = 0;
        std::array<uint8_t, 8> token{};
    };

    // The first signed-in user who is in a party (voice.cpp).
    VoiceTarget CurrentVoiceTarget()
    {
        std::lock_guard lock(S().mutex);
        VoiceTarget t;
        if (!S().connected)
            return t;
        for (const UserState& u : S().users)
            if (u.signedIn && u.channel != "game" &&
                (u.channel.starts_with("chat:") ? std::any_of(u.chats.begin(), u.chats.end(), [&](const Chat& c) {
                     return "chat:" + c.id == u.channel; }) : bool(u.party)))
            {
                t.active = true;
                t.host = S().server.first;
                t.port = S().server.second;
                t.token = u.voiceToken;
                break;
            }
        return t;
    }

    struct GameTarget
    {
        bool connected = false;
        std::string host;
        uint16_t port = 0;
        std::array<bool, 4> signedIn{};
        std::array<std::array<uint8_t, 8>, 4> token{};
        std::array<uint64_t, 4> xuid{};
    };

    // A request of an extension as its JSON text (without "id"), answered with the reply's JSON text; nullopt when not
    // connected or no reply in time (titleserver.cpp).
    std::optional<std::string> RawRequest(const std::string& request)
    {
        json j = json::parse(request, nullptr, false);
        if (!j.is_object())
            return std::nullopt;
        const auto reply = Request(std::move(j));
        if (!reply)
            return std::nullopt;
        return reply->dump();
    }

    void SetRawEventHandler(std::function<void(const std::string&)> handler)
    {
        std::lock_guard lock(g_rawMutex);
        g_rawHandler = std::move(handler);
    }

    // The server's address and each signed-in user's token and XUID (game.cpp).
    GameTarget CurrentGameTarget()
    {
        std::lock_guard lock(S().mutex);
        GameTarget t;
        if (!S().connected)
            return t;
        t.connected = true;
        t.host = S().server.first;
        t.port = S().server.second;
        for (size_t user = 0; user < 4 && user < S().users.size(); user++)
        {
            t.signedIn[user] = S().users[user].signedIn;
            t.token[user] = S().users[user].voiceToken;
            t.xuid[user] = S().users[user].xuid;
        }
        return t;
    }
}
