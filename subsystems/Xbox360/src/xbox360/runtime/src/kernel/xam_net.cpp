// XAM network stack (NetDll_*): XNet and Winsock as the title's statically linked XNet library sees them.
//
// Network model: the console's Ethernet cable goes to this PC's network. Its address is the PC's (the IPv4 adapter
// Windows routes the internet through), so other consoles on the LAN reach it directly (system link) and the
// internet through the PC's gateway; each guest socket is a socket on the PC (TCP, or UDP for UDP and VDP), bound to
// the same port numbers. XAM's own checks before the PC's follow XAM 17559's code (addresses below); errors are the
// PC's Winsock errors, whose numbers the console's Winsock shares. MC_NO_NETWORK=1 unplugs the cable (no link, no
// address); the sockets still work on the PC, as XAM's socket() never checks the link.
//
// NetDll_* take the caller type first (XNCALLER_TITLE 1, XNCALLER_SYSAPP 2; XAM rejects others with WSAEINVAL),
// except inet_addr, WSAGetLastError / WSASetLastError, the WSA*Event functions and __WSAFDIsSet.
//
// The title's XNet calls NetDll_XNetStartupEx (xam 80) and NetDll_WSAStartupEx (xam 36) through
// XexGetProcedureAddress when the kernel is 2.0.12800 or newer, passing its library version (0x20530800 =
// 2.0.21256) as the extra argument; otherwise it calls the plain imports. Behaviour cross-checked against Xenia
// Canary and its netplay fork (AdrianCassar/xenia-canary, BSD-3).

#include "kernel/dash_xnet.h"
#include "kernel/kernel.h"
#include "kernel/objects.h"
#include "kernel/users.h"
#include "kernel/xam_titleserver_core.h"
#include "live/client.h"
#include "live/game.h"
#include "pool.h"
#include "settings.h"

#include "crypto/crypto.h"
#include "platform/platform.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace kernel
{
    uint32_t WriteTitleXnAddr(uint32_t address); // also kernel/xam_msg.cpp
}

namespace
{
    constexpr uint32_t kXNetStartupParamsSize = 0x0D;
    constexpr uint32_t kWsaDataSize = 0x190;
    constexpr uint32_t kWsaNotInitialised = 10093;
    constexpr uint32_t kWsaEInval = 10022;
    constexpr uint32_t kWsaENotSock = 10038;
    constexpr uint32_t kWsaEAddrNotAvail = 10049;
    constexpr uint32_t kWsaEAfNoSupport = 10047;
    constexpr uint32_t kWsaESocktNoSupport = 10044;
    constexpr uint32_t kWsaEProtoNoSupport = 10043;
    constexpr uint32_t kWsaEFault = 10014;
    constexpr uint32_t kWsaEMsgSize = 10040;
    constexpr uint32_t kWsaENoProtoOpt = 10042;
    constexpr uint32_t kSocketError = 0xFFFFFFFF;

    namespace net = platform::net;
    using HostSocketHandle = net::Socket;
    constexpr net::Socket kNoHostSocket = net::kNoSocket;
    constexpr uint32_t kLoopback = 0x7F000001;

    // A guest sockaddr_in's address and port, host byte order.
    struct Endpoint
    {
        uint32_t address = 0;
        uint16_t port = 0;
    };

    // XNetStartupParams as last passed (13 bytes: size, flags, socket and QoS limits).
    std::mutex g_netMutex;
    bool g_xnetStarted = false;
    uint32_t g_winsockReferences[3] = {}; // per caller type (XAM keeps a count per caller)
    uint32_t g_xhttpReferences[3] = {};
    uint8_t g_startupParams[kXNetStartupParamsSize] = {};

    // The defaults winsockx.h documents for each XNetStartupParams field left 0 (cfgFlags' default is 0).
    constexpr uint8_t kStartupDefaults[kXNetStartupParamsSize] = {
        kXNetStartupParamsSize, 0, 8, 32, 16, 16, 8, 32, 64, 2, 3, 8, 2,
    };

    uint32_t XNetStartup(uint32_t params)
    {
        std::lock_guard lock(g_netMutex);
        if (g_xnetStarted)
            return 0;
        if (params)
        {
            auto& mem = guest::g_memory;
            const uint8_t size = mem.Read8(params);
            if (size != kXNetStartupParamsSize)
                Fatal("XNetStartup: XNetStartupParams size {} (expected {})", size, kXNetStartupParamsSize);
            std::memcpy(g_startupParams, mem.Translate(params), kXNetStartupParamsSize);
        }
        // Kept as the values in use, i.e. with defaults for fields left 0 (XNetGetOpt returns these).
        for (uint32_t i = 0; i < kXNetStartupParamsSize; i++)
            if (g_startupParams[i] == 0)
                g_startupParams[i] = kStartupDefaults[i];
        Log("XNet: started ({} parameters: flags {:02X}, dgram sockets {}, stream sockets {}, QoS data limit {})",
            params ? "title" : "default", g_startupParams[1], g_startupParams[2], g_startupParams[3],
            g_startupParams[8] * 4);
        g_xnetStarted = true;
        return 0;
    }

    bool ValidCaller(uint32_t caller)
    {
        return caller == 1 || caller == 2;
    }

    void SetLastError(const PPCContext& ctx, uint32_t error)
    {
        const uint32_t thread = guest::g_memory.Read32(ctx.r13.u32 + kernel::pcr::kCurrentThread);
        guest::g_memory.Write32(thread + kernel::kthread::kLastError, error);
    }

    // int WSAStartup(WORD VersionRequested, LPWSADATA Data) (XAM 0x81742010). WSADATA (0x190 bytes): wVersion,
    // wHighVersion, szDescription[257], szSystemStatus[129], iMaxSockets, iMaxUdpDg, lpVendorInfo. XAM returns the
    // requested version unchanged with wHighVersion 2.2, and zero strings and limits. Starting Winsock also starts
    // XNet.
    uint32_t WSAStartup(uint32_t caller, uint16_t requested, uint32_t data)
    {
        if (!ValidCaller(caller))
            return kWsaEInval;
        {
            std::lock_guard lock(g_netMutex);
            g_winsockReferences[caller]++;
        }
        XNetStartup(0);
        if (data)
        {
            auto& mem = guest::g_memory;
            std::memset(mem.Translate(data), 0, kWsaDataSize);
            mem.Write16(data + 0, requested);
            mem.Write16(data + 2, 0x0202);
        }
        return 0;
    }

    uint32_t WSACleanup(uint32_t caller)
    {
        std::lock_guard lock(g_netMutex);
        if (!ValidCaller(caller) || g_winsockReferences[caller] == 0)
            return kWsaNotInitialised;
        g_winsockReferences[caller]--;
        return 0;
    }

    bool WinsockStarted(uint32_t caller)
    {
        std::lock_guard lock(g_netMutex);
        return ValidCaller(caller) && g_winsockReferences[caller] != 0;
    }

    // This PC's network as the console's: the first IPv4 adapter that is up and has a gateway (read once).
    // MC_NO_NETWORK=1 unplugs the cable. Addresses are in network byte order.
    struct HostNetwork
    {
        bool connected = false;
        uint32_t address = 0;
        uint32_t mask = 0;
        bool dhcp = false;
        bool dns = false;
        std::array<uint32_t, 4> gateways = {}; // IPv4 only, in the adapter's order
        std::array<uint32_t, 4> dnsServers = {};
    };

    HostNetwork FindHostNetwork()
    {
        HostNetwork network;
        if (std::getenv("MC_NO_NETWORK"))
            return network;
        // The adapter the internet is routed through, so a VPN adapter that also has a gateway is not taken for the LAN.
        net::Adapter adapter;
        if (!net::PrimaryAdapter(adapter))
        {
            Log("XNet: this PC has no connected network adapter; the console's cable is unplugged");
            return network;
        }
        // Kept in network byte order as the guest's structures hold it (the bytes of a.b.c.d in order).
        auto bytes = [](uint32_t a) { uint32_t v; const uint8_t b[4] = { uint8_t(a >> 24), uint8_t(a >> 16), uint8_t(a >> 8), uint8_t(a) };
                                      std::memcpy(&v, b, 4); return v; };
        network.connected = true;
        network.address = bytes(adapter.address);
        network.mask = bytes(adapter.mask);
        network.dhcp = adapter.dhcp;
        network.dns = adapter.hasDns;
        for (size_t i = 0; i < 4; i++)
        {
            network.gateways[i] = adapter.gateways[i] ? bytes(adapter.gateways[i]) : 0;
            network.dnsServers[i] = adapter.dnsServers[i] ? bytes(adapter.dnsServers[i]) : 0;
        }
        Log("XNet: the console's network is this PC's adapter {} ({}.{}.{}.{})", adapter.name, adapter.address >> 24,
            adapter.address >> 16 & 0xFF, adapter.address >> 8 & 0xFF, adapter.address & 0xFF);
        return network;
    }

    const HostNetwork& Network()
    {
        static const HostNetwork network = FindHostNetwork();
        return network;
    }

    // Sockets: each guest handle is a socket on this PC.
    struct Socket
    {
        HostSocketHandle host = kNoHostSocket;
        uint32_t type = 0;           // SOCK_STREAM 1, SOCK_DGRAM 2
        bool multicastSend = false;  // option 0x5801 (XAM socket flag 0x20000000)
        uint16_t portOffset = 0;     // CB_NET_PORT_OFFSET added to the port the title bound (below)
        bool vdp = false;            // protocol IPPROTO_VDP (0xFE)
        uint16_t dashPort = 0;       // the title's port, bound on the dashboard's XNet too (kernel/dash_xnet.h)
    };

    // CB_NET_PORT_OFFSET=<n> (testing only: two copies on one PC): a socket the title binds to port p is bound to p + n
    // on the PC, and the title still sees p (getsockname, the ports of our Xbox LIVE's game data). Without it a second
    // copy cannot bind the port the first one holds (Minecraft's QNet socket). A console has its own address.
    uint16_t PortOffset()
    {
        static const uint16_t offset = [] {
            const char* v = std::getenv("CB_NET_PORT_OFFSET");
            return uint16_t(v ? std::atoi(v) : 0);
        }();
        return offset;
    }

    // The port the title sees for a socket's port on the PC.
    uint16_t GuestPort(HostSocketHandle host, uint16_t hostPort);
    std::map<uint32_t, Socket> g_sockets;
    uint32_t g_nextSocket = 0x100;

    Socket* FindSocket(uint32_t handle)
    {
        auto it = g_sockets.find(handle);
        return it == g_sockets.end() ? nullptr : &it->second;
    }

    uint32_t AddSocket(HostSocketHandle host, uint32_t type)
    {
        std::lock_guard lock(g_netMutex);
        const uint32_t handle = g_nextSocket;
        g_nextSocket += 4;
        g_sockets[handle] = { host, type };
        return handle;
    }

    HostSocketHandle HostSocket(uint32_t handle)
    {
        std::lock_guard lock(g_netMutex);
        const Socket* socket = FindSocket(handle);
        return socket ? socket->host : kNoHostSocket;
    }

    uint16_t GuestPort(HostSocketHandle host, uint16_t hostPort)
    {
        std::lock_guard lock(g_netMutex);
        for (const auto& [guest, socket] : g_sockets)
            if (socket.host == host)
                return uint16_t(hostPort - socket.portOffset);
        return hostPort;
    }

    bool MulticastSend(uint32_t handle)
    {
        std::lock_guard lock(g_netMutex);
        const Socket* socket = FindSocket(handle);
        return socket && socket->multicastSend;
    }

    // A failed Winsock call: the error (the console's Winsock numbers are the PC's) and SOCKET_ERROR.
    void Fail(PPCContext& ctx, uint32_t error)
    {
        SetLastError(ctx, error);
        ctx.r3.u64 = kSocketError;
    }

    void Finish(PPCContext& ctx, bool ok)
    {
        if (!ok)
            Fail(ctx, uint32_t(net::LastError()));
        else
            ctx.r3.u64 = 0;
    }

    // sockaddr_in in guest memory (16 bytes): sin_family, sin_port, sin_addr, big-endian (network order is the
    // console's own).
    constexpr uint32_t kSockaddrSize = 16;

    bool ReadAddress(uint32_t guestAddress, uint32_t length, Endpoint& address)
    {
        auto& mem = guest::g_memory;
        if (guestAddress == 0 || int32_t(length) < int32_t(kSockaddrSize))
            return false;
        address.port = mem.Read16(guestAddress + 2);
        address.address = mem.Read32(guestAddress + 4);
        return true;
    }

    void WriteAddress(const Endpoint& address, uint32_t guestAddress, uint32_t lengthPtr)
    {
        auto& mem = guest::g_memory;
        if (guestAddress == 0)
            return;
        std::memset(mem.Translate(guestAddress), 0, kSockaddrSize);
        mem.Write16(guestAddress, 2); // AF_INET
        mem.Write16(guestAddress + 2, address.port);
        mem.Write32(guestAddress + 4, address.address);
        if (lengthPtr)
            mem.Write32(lengthPtr, kSockaddrSize);
    }

    // ---- Game data through our Xbox LIVE server (docs "Game data", "Direct connections (P2P)") ----
    // A console of the LIVE server is addressed by a handle 10.x.y.z (its online XUID's low 24 bits: the ina of the
    // XNADDR a search result carries). A datagram a title sends to such an address does not go out on the PC's network:
    // it goes through live::game::Send, which sends it straight to that console when a direct path was punched
    // (live/game.cpp) and through the server otherwise. Datagrams that come back are handed to the title's socket
    // bound to the destination port, with the sender's handle and port as the source address.
    //
    // Only handles the title has registered (XNetXnAddrToInAddr of an XNADDR whose abOnline holds the XUID that
    // the handle is made of) or has heard from count: another 10.x.y.z is a real address on the PC's LAN (system
    // link) and is sent to as before.
    std::set<uint32_t> g_liveHandles; // host order; guarded by g_netMutex
    struct Injector
    {
        HostSocketHandle socket = kNoHostSocket;
        uint16_t port = 0;       // its loopback port
        uint32_t handle = 0;     // the source it stands for
        uint16_t sourcePort = 0;
    };
    std::map<uint64_t, Injector> g_injectors;          // handle << 16 | source port
    std::map<uint16_t, uint64_t> g_injectorByPort;     // loopback port -> key
    constexpr size_t kInjectorsMax = 256;

    bool LiveHandle(uint32_t address)
    {
        std::lock_guard lock(g_netMutex);
        return g_liveHandles.count(address) != 0;
    }

    // A datagram to a LIVE console: false when the destination is not one (or no user is on LIVE).
    uint16_t BoundPort(HostSocketHandle host);

    bool SendThroughLive(HostSocketHandle host, const Endpoint& to, const uint8_t* data, size_t size)
    {
        if ((to.address >> 24) != 10 || !LiveHandle(to.address))
            return false;
        const uint16_t bound = BoundPort(host); // an unbound socket: the PC picks a port
        if (bound == 0)
            return false;
        for (uint32_t user = 0; user < 4; user++)
            if (live::game::Send(user, to.address, to.port, GuestPort(host, bound), data, size))
                return true;
        return false;
    }

    // live::game's receiver (its thread): the datagram goes to the title's socket on `toPort` from a loopback socket
    // that stands for the sender; recvfrom turns that source back into the sender's handle address.
    // `handle` is the sender's address as the title sees it: a console's handle (liveConsole: the title may send back to
    // it through live::game) or a title server's address (kernel/xam_titleserver_core.h).
    void InjectDatagram(uint32_t handle, uint16_t fromPort, uint16_t toPort, const std::vector<uint8_t>& data,
                        bool liveConsole)
    {
        HostSocketHandle injector = kNoHostSocket;
        uint16_t hostPort = toPort;
        {
            std::lock_guard lock(g_netMutex);
            if (liveConsole)
                g_liveHandles.insert(handle);
            bool listening = false;
            for (const auto& [guest, socket] : g_sockets)
            {
                uint32_t boundAddress = 0;
                uint16_t boundPort = 0;
                if (socket.type == 2 && net::LocalAddress(socket.host, boundAddress, boundPort) &&
                    boundPort - socket.portOffset == toPort)
                {
                    listening = true;
                    hostPort = boundPort;
                    break;
                }
            }
            if (!listening)
                return; // nobody is bound there: as on a console, the datagram is lost
            const uint64_t key = uint64_t(handle) << 16 | fromPort;
            auto it = g_injectors.find(key);
            if (it == g_injectors.end())
            {
                if (g_injectors.size() >= kInjectorsMax)
                    return;
                Injector made;
                made.socket = net::OpenUdp();
                uint32_t localAddress = 0;
                uint16_t localPort = 0;
                if (made.socket == kNoHostSocket || !net::Bind(made.socket, kLoopback, 0) ||
                    !net::LocalAddress(made.socket, localAddress, localPort))
                {
                    net::Close(made.socket);
                    return;
                }
                made.port = localPort;
                made.handle = handle;
                made.sourcePort = fromPort;
                g_injectorByPort[made.port] = key;
                it = g_injectors.emplace(key, made).first;
            }
            injector = it->second.socket;
        }
        net::SendTo(injector, data.data(), data.size(), 0, kLoopback, hostPort);
    }

    void LiveGameReceived(uint64_t, uint64_t fromXuid, uint16_t fromPort, uint16_t toPort,
                          const std::vector<uint8_t>& data)
    {
        InjectDatagram(live::game::AddressHandle(fromXuid), fromPort, toPort, data, true);
    }

    // The first signed-in LIVE user (title servers are asked for as that user), or 0.
    uint32_t LiveUser()
    {
        for (uint32_t user = 0; user < 4; user++)
            if (kernel::UserOnLive(user))
                return user;
        return 0;
    }

    // The port a socket is bound to; an unbound socket is bound to a port the PC picks.
    uint16_t BoundPort(HostSocketHandle host)
    {
        uint32_t address = 0;
        uint16_t port = 0;
        if (!net::LocalAddress(host, address, port) || port == 0)
        {
            net::Bind(host, 0, 0);
            if (!net::LocalAddress(host, address, port))
                return 0;
        }
        return port;
    }

    // recvfrom's source: a datagram that LiveGameReceived injected comes from its sender's handle address and port.
    void TranslateInjectedSource(Endpoint& from)
    {
        if (from.address != kLoopback)
            return;
        std::lock_guard lock(g_netMutex);
        const auto port = g_injectorByPort.find(from.port);
        if (port == g_injectorByPort.end())
            return;
        const Injector& injector = g_injectors.at(port->second);
        from.address = injector.handle;
        from.port = injector.sourcePort;
    }

    void StartLiveGame()
    {
        static std::once_flag once;
        std::call_once(once, [] { live::game::Start(LiveGameReceived); });
    }

    // The dashboard's XNet (kernel/dash_xnet.h): what arrives for a port the title bound there goes to its socket
    // from the sender's association address (0.x.y.z), as LiveGameReceived does for live::game.
    void StartDashReceiver()
    {
        static std::once_flag once;
        std::call_once(once, [] {
            std::thread([] {
                for (;;)
                {
                    std::vector<uint16_t> ports;
                    {
                        std::lock_guard lock(g_netMutex);
                        for (const auto& [guest, socket] : g_sockets)
                            if (socket.dashPort)
                                ports.push_back(socket.dashPort);
                    }
                    bool any = false;
                    kernel::dashxnet::Datagram d;
                    for (const uint16_t port : ports)
                        while (kernel::dashxnet::Receive(port, d))
                        {
                            any = true;
                            InjectDatagram(d.ina, d.sourcePort, port, d.data, false);
                        }
                    if (!any)
                        std::this_thread::sleep_for(std::chrono::milliseconds(2));
                }
            }).detach();
        });
    }

    // A datagram to an association of the dashboard's XNet: false when the destination is not one.
    bool SendThroughDash(uint32_t handle, HostSocketHandle host, const Endpoint& to, const uint8_t* data, size_t size,
                         int& error)
    {
        const uint32_t address = to.address;
        if (!kernel::dashxnet::IsAssociation(address))
            return false;
        const uint16_t source = GuestPort(host, BoundPort(host));
        bool vdp = false, bind = false;
        {
            std::lock_guard lock(g_netMutex);
            if (Socket* s = FindSocket(handle))
            {
                vdp = s->vdp;
                bind = !s->dashPort;
                if (bind)
                    s->dashPort = source;   // the answers come back to this port
            }
        }
        if (bind)
        {
            kernel::dashxnet::Bind(source, vdp);
            StartDashReceiver();
        }
        error = kernel::dashxnet::SendTo(address, source, to.port, data, size, vdp);
        return true;
    }
}

// INT NetDll_XNetStartup(XNCALLER_TYPE Caller, const XNetStartupParams* Params)
GUEST_IMPORT(NetDll_XNetStartup)
{
    StartLiveGame(); // (idle until the live client is connected and a user is signed in)
    ctx.r3.u64 = XNetStartup(ctx.r4.u32);
}

// INT NetDll_XNetStartupEx(XNCALLER_TYPE Caller, const XNetStartupParams* Params, DWORD VersionRequested)
GUEST_EXPORT("xam.xex", 80, NetDll_XNetStartupEx)
{
    StartLiveGame();
    ctx.r3.u64 = XNetStartup(ctx.r4.u32);
}

// VOID XNetLogonGetDnsString(DWORD Service, LPSTR Buffer, DWORD Size) (ordinal 313; XAM 0x81739750): the host name of
// one of XAM's LIVE services, strncpy'd into Buffer. XAM formats its table (0x815FF298, 0x817352C0) with its
// environment's prefix, none for "PROD" (this console's): 0 XEMACS, 1 XEAS, 2 XETGS, 3 XEXDS, 4 NOTICE (xbox.com),
// 5 PIFLC, 6 SIFLC. 1888's Network Settings test (0x9218CA60) reads 0-4 and looks the names up.
GUEST_IMPORT(XNetLogonGetDnsString)
{
    static constexpr const char* kNames[] = { "XEMACS.XBOXLIVE.COM", "XEAS.XBOXLIVE.COM", "XETGS.XBOXLIVE.COM",
                                              "XEXDS.XBOXLIVE.COM", "NOTICE.XBOX.COM", "PIFLC.XBOXLIVE.COM",
                                              "SIFLC.XBOXLIVE.COM" };
    auto& mem = guest::g_memory;
    const uint32_t service = ctx.r3.u32, buffer = ctx.r4.u32, size = ctx.r5.u32;
    if (service >= std::size(kNames))
        Fatal("XNetLogonGetDnsString: service {} is past XAM's table (7 names)", service);
    const std::string_view name = kNames[service];
    for (uint32_t i = 0; i < size; i++)
        mem.Write8(buffer + i, i < name.size() ? uint8_t(name[i]) : 0);
}

// INT NetDll_XNetGetOpt(XNCALLER_TYPE Caller, DWORD OptId, BYTE* Value, DWORD* ValueSize)
// XNET_OPTID_STARTUP_PARAMS (1): "the XNetStartupParams values that were used at initialization time" (winsockx.h),
// i.e. defaults included; the title's QNet derives its QoS data limit from cfgQosDataLimitDiv4. Returns 0 or a
// Winsock error (WSAEMSGSIZE with the needed size when the buffer is too small).
GUEST_IMPORT(NetDll_XNetGetOpt)
{
    constexpr uint32_t kOptStartupParams = 1;
    constexpr uint32_t kOptNicWirelessStatus = 11004;
    constexpr uint32_t kOptNicLinkState = 11001;
    auto& mem = guest::g_memory;
    const uint32_t option = ctx.r4.u32;
    const uint32_t value = ctx.r5.u32;
    const uint32_t sizePtr = ctx.r6.u32;
    std::lock_guard lock(g_netMutex);
    if (!g_xnetStarted)
    {
        ctx.r3.u64 = kWsaNotInitialised;
        return;
    }
    if (option == kOptNicWirelessStatus)
    {
        // XAM (0x81740090) hands options 11000-11100 to the kernel's network adapter (NicGetOpt) and turns its
        // failures into WSAEINVAL. 11004 is the built-in wireless adapter's status (0x28 bytes; the dash reads it
        // before offering wireless set-up). This console has a wired adapter only: the adapter rejects the option.
        ctx.r3.u64 = kWsaEInval;
        return;
    }
    if (option == kOptNicLinkState && sizePtr != 0)
    {
        // 11001 (the adapter's link state, 4 bytes; the dash's network settings test bit 0 = link up and otherwise
        // report 0x8016048F), as NetDll_XNetGetEthernetLinkStatus says.
        if (mem.Read32(sizePtr) < 4 || value == 0)
        {
            mem.Write32(sizePtr, 4);
            ctx.r3.u64 = kWsaEMsgSize;
            return;
        }
        mem.Write32(value, Network().connected ? 1 : 0);
        mem.Write32(sizePtr, 4);
        ctx.r3.u64 = 0;
        return;
    }
    if (option >= 2 && option <= 9 && sizePtr != 0)
    {
        // XNET_OPTID_NIC_XMIT_BYTES (2) ... XNET_OPTID_CALLER_RECV_FRAMES (9): the adapter's and the caller's sent /
        // received byte and frame counts, ULONGLONGs (the 1888 dash's Network Settings page reads 4). The host's
        // sockets keep no guest-adapter counts: 0.
        if (mem.Read32(sizePtr) < 8 || value == 0)
        {
            mem.Write32(sizePtr, 8);
            ctx.r3.u64 = kWsaEMsgSize;
            return;
        }
        mem.Write64(value, 0);
        mem.Write32(sizePtr, 8);
        ctx.r3.u64 = 0;
        return;
    }
    if (option != kOptStartupParams || sizePtr == 0)
        Fatal("NetDll_XNetGetOpt: option {} (size pointer {:08X}) is not implemented", option, sizePtr);
    if (mem.Read32(sizePtr) < kXNetStartupParamsSize || value == 0)
    {
        mem.Write32(sizePtr, kXNetStartupParamsSize);
        ctx.r3.u64 = kWsaEMsgSize;
        return;
    }
    std::memcpy(mem.Translate(value), g_startupParams, kXNetStartupParamsSize);
    mem.Write32(sizePtr, kXNetStartupParamsSize);
    ctx.r3.u64 = 0;
}

// INT NetDll_XNetCleanup(XNCALLER_TYPE Caller)
GUEST_IMPORT(NetDll_XNetCleanup)
{
    std::lock_guard lock(g_netMutex);
    if (!g_xnetStarted)
    {
        ctx.r3.u64 = kWsaNotInitialised;
        return;
    }
    g_xnetStarted = false;
    ctx.r3.u64 = 0;
}

// INT NetDll_WSAStartup(XNCALLER_TYPE Caller, WORD VersionRequested, LPWSADATA Data)
GUEST_IMPORT(NetDll_WSAStartup)
{
    ctx.r3.u64 = WSAStartup(ctx.r3.u32, uint16_t(ctx.r4.u32), ctx.r5.u32);
}

// INT NetDll_WSAStartupEx(XNCALLER_TYPE Caller, WORD VersionRequested, LPWSADATA Data, DWORD VersionRequired)
GUEST_EXPORT("xam.xex", 36, NetDll_WSAStartupEx)
{
    ctx.r3.u64 = WSAStartup(ctx.r3.u32, uint16_t(ctx.r4.u32), ctx.r5.u32);
}

// INT NetDll_WSACleanup(XNCALLER_TYPE Caller): SOCKET_ERROR with WSANOTINITIALISED if not started.
GUEST_IMPORT(NetDll_WSACleanup)
{
    const uint32_t error = WSACleanup(ctx.r3.u32);
    if (error)
        SetLastError(ctx, error);
    ctx.r3.u64 = error ? kSocketError : 0;
}

// INT NetDll_WSAGetLastError(): the thread's last error (KTHREAD +0x160, shared with GetLastError; XAM 0x8173FE70).
GUEST_IMPORT(NetDll_WSAGetLastError)
{
    const uint32_t thread = guest::g_memory.Read32(ctx.r13.u32 + kernel::pcr::kCurrentThread);
    ctx.r3.u64 = guest::g_memory.Read32(thread + kernel::kthread::kLastError);
}

// VOID NetDll_WSASetLastError(INT Error)
GUEST_IMPORT(NetDll_WSASetLastError)
{
    SetLastError(ctx, ctx.r3.u32);
}

// ULONG NetDll_inet_addr(const char* String) (XAM 0x81742700): BSD inet_addr. One to four parts separated by dots,
// each decimal, octal (leading 0) or hex (0x); the last part fills the remaining bytes. An empty string gives 0, a
// malformed one INADDR_NONE. The result is in network byte order, which on the console is the integer itself.
GUEST_IMPORT(NetDll_inet_addr)
{
    const uint32_t str = ctx.r3.u32;
    auto& mem = guest::g_memory;
    uint32_t parts[4] = {};
    int count = 0;
    uint32_t p = str;
    while (mem.Read8(p) == ' ')
        p++;
    if (mem.Read8(p) == 0)
    {
        ctx.r3.u64 = 0;
        return;
    }
    for (;;)
    {
        char c = char(mem.Read8(p));
        if (c < '0' || c > '9' || count == 4)
        {
            ctx.r3.u64 = 0xFFFFFFFF;
            return;
        }
        uint32_t base = 10;
        if (c == '0')
        {
            p++;
            c = char(mem.Read8(p));
            base = (c == 'x' || c == 'X') ? 16 : 8;
            if (base == 16)
                p++;
        }
        uint64_t value = 0;
        for (;; p++)
        {
            c = char(mem.Read8(p));
            uint32_t digit;
            if (c >= '0' && c <= '9')
                digit = uint32_t(c - '0');
            else if (base == 16 && ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
                digit = uint32_t((c | 0x20) - 'a' + 10);
            else
                break;
            if (digit >= base)
            {
                ctx.r3.u64 = 0xFFFFFFFF;
                return;
            }
            value = value * base + digit;
            if (value > 0xFFFFFFFF)
            {
                ctx.r3.u64 = 0xFFFFFFFF;
                return;
            }
        }
        parts[count++] = uint32_t(value);
        if (c == '.')
        {
            p++;
            continue;
        }
        if (c != 0 && c != ' ')
        {
            ctx.r3.u64 = 0xFFFFFFFF;
            return;
        }
        break;
    }
    uint32_t address = 0;
    switch (count)
    {
    case 1: address = parts[0]; break;
    case 2: if (parts[0] > 0xFF || parts[1] > 0xFFFFFF) address = 0xFFFFFFFF;
            else address = parts[0] << 24 | parts[1]; break;
    case 3: if (parts[0] > 0xFF || parts[1] > 0xFF || parts[2] > 0xFFFF) address = 0xFFFFFFFF;
            else address = parts[0] << 24 | parts[1] << 16 | parts[2]; break;
    default: if (parts[0] > 0xFF || parts[1] > 0xFF || parts[2] > 0xFF || parts[3] > 0xFF) address = 0xFFFFFFFF;
             else address = parts[0] << 24 | parts[1] << 16 | parts[2] << 8 | parts[3]; break;
    }
    ctx.r3.u64 = address;
}

// SOCKET NetDll_socket(XNCALLER_TYPE Caller, int af, int type, int protocol) (XAM 0x81747878): needs Winsock started
// by the caller (else WSANOTINITIALISED); AF_INET (or 0) only; SOCK_STREAM 1 / SOCK_DGRAM 2 (or 0); protocol 0,
// TCP 6, UDP 17 or VDP 0xFE matching the type. The PC socket behind it is TCP or UDP (VDP travels as UDP).
GUEST_IMPORT(NetDll_socket)
{
    const uint32_t caller = ctx.r3.u32, af = ctx.r4.u32, type = ctx.r5.u32, protocol = ctx.r6.u32;
    uint32_t error = 0;
    if (!WinsockStarted(caller))
        error = kWsaNotInitialised;
    else if (af != 0 && af != 2)
        error = kWsaEAfNoSupport;
    else if (type > 2)
        error = kWsaESocktNoSupport;
    else if (!(protocol == 0 || (protocol == 6 && type != 2) || ((protocol == 17 || protocol == 0xFE) && type != 1)))
        error = kWsaEProtoNoSupport;
    if (error)
        return Fail(ctx, error);
    const uint32_t kind = type == 0 ? (protocol == 6 ? 1u : 2u) : type;
    const HostSocketHandle host = kind == 1 ? net::OpenTcp() : net::OpenUdp();
    if (host == kNoHostSocket)
        return Fail(ctx, uint32_t(net::LastError()));
    const uint32_t handle = AddSocket(host, kind);
    if (protocol == 0xFE)
    {
        std::lock_guard lock(g_netMutex);
        if (Socket* s = FindSocket(handle))
            s->vdp = true;
    }
    ctx.r3.u64 = handle;
}

// INT NetDll_setsockopt(XNCALLER_TYPE Caller, SOCKET s, int level, int optname, const char* optval, int optlen)
// The SOL_SOCKET and TCP options both stacks share go to the PC socket (values are big-endian in guest memory; XAM
// accepts one-byte BOOLs). 0x5801 (lets a datagram socket send to multicast addresses; XAM socket flag 0x20000000)
// is kept for sendto's check. Any other option stops so it gets researched.
GUEST_IMPORT(NetDll_setsockopt)
{
    constexpr uint32_t kSolSocket = 0xFFFF, kIpProtoTcp = 6;
    auto& mem = guest::g_memory;
    const uint32_t handle = ctx.r4.u32, level = ctx.r5.u32, option = ctx.r6.u32, value = ctx.r7.u32;
    const uint32_t length = ctx.r8.u32;
    const HostSocketHandle host = HostSocket(handle);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    if (value == 0 || length < 1)
        return Fail(ctx, kWsaEFault);
    const uint32_t number = length >= 4 ? mem.Read32(value) : mem.Read8(value);
    bool result = true;
    if (level == kSolSocket && option == 0x80) // SO_LINGER: struct linger { u_short l_onoff, l_linger; }
        result = net::SetLinger(host, mem.Read16(value) != 0, mem.Read16(value + 2));
    else if ((level == kSolSocket && (option == 0x4 || option == 0x20 || option == 0xFFFFFFFB || option == 0xFFFFFF7F ||
                                      option == 0x1001 || option == 0x1002 || option == 0x1005 || option == 0x1006)) ||
             (level == kIpProtoTcp && option == 1))
    {
        // SO_REUSEADDR, SO_BROADCAST, SO_EXCLUSIVEADDRUSE, SO_DONTLINGER, SO_SNDBUF, SO_RCVBUF, SO_SNDTIMEO,
        // SO_RCVTIMEO; TCP_NODELAY.
        result = net::SetOption(host, int(level), int(option), number);
    }
    else if (level == kSolSocket && option == 0x5801)
    {
        std::lock_guard lock(g_netMutex);
        if (Socket* socket = FindSocket(handle))
            socket->multicastSend = number != 0;
    }
    else
        Fatal("NetDll_setsockopt: level {:X} option {:X} is not implemented", level, option);
    Finish(ctx, result);
}

// INT NetDll_getsockopt(XNCALLER_TYPE Caller, SOCKET s, int level, int optname, char* optval, int* optlen)
GUEST_IMPORT(NetDll_getsockopt)
{
    constexpr uint32_t kSolSocket = 0xFFFF, kIpProtoTcp = 6;
    auto& mem = guest::g_memory;
    const uint32_t level = ctx.r5.u32, option = ctx.r6.u32, value = ctx.r7.u32, lengthPtr = ctx.r8.u32;
    const HostSocketHandle host = HostSocket(ctx.r4.u32);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    // SO_ACCEPTCONN, SO_REUSEADDR, SO_BROADCAST, SO_SNDBUF, SO_RCVBUF, SO_SNDTIMEO, SO_RCVTIMEO, SO_ERROR, SO_TYPE;
    // TCP_NODELAY.
    if (!((level == kSolSocket && (option == 0x2 || option == 0x4 || option == 0x20 || option == 0x1001 ||
                                   option == 0x1002 || option == 0x1005 || option == 0x1006 || option == 0x1007 ||
                                   option == 0x1008)) ||
          (level == kIpProtoTcp && option == 1)))
        Fatal("NetDll_getsockopt: level {:X} option {:X} is not implemented", level, option);
    if (value == 0 || lengthPtr == 0 || int32_t(mem.Read32(lengthPtr)) < 4)
        return Fail(ctx, kWsaEFault);
    uint32_t result = 0;
    if (!net::GetOption(host, int(level), int(option), result))
        return Fail(ctx, uint32_t(net::LastError()));
    mem.Write32(value, result);
    mem.Write32(lengthPtr, 4);
    ctx.r3.u64 = 0;
}

// INT NetDll_bind(XNCALLER_TYPE Caller, SOCKET s, const sockaddr* name, int namelen): the PC's port of the same number
// (3074 stays 3074, system link's port too).
GUEST_IMPORT(NetDll_bind)
{
    Endpoint address;
    const HostSocketHandle host = HostSocket(ctx.r4.u32);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    if (!ReadAddress(ctx.r5.u32, ctx.r6.u32, address))
        return Fail(ctx, kWsaEFault);
    uint16_t offset = 0;
    if (PortOffset() && address.port != 0)
    {
        offset = PortOffset();
        address.port = uint16_t(address.port + offset);
    }
    const bool result = net::Bind(host, address.address, address.port);
    if (result && offset)
    {
        std::lock_guard lock(g_netMutex);
        if (Socket* socket = FindSocket(ctx.r4.u32))
            socket->portOffset = offset;
    }
    if (result && address.port != 0 && kernel::dashxnet::Available())
    {
        // A datagram socket on a port: the dashboard's XNet delivers its peers' datagrams for it (kernel/dash_xnet.h).
        const uint16_t guestPort = uint16_t(address.port - offset);
        bool vdp = false, datagram = false;
        {
            std::lock_guard lock(g_netMutex);
            if (const Socket* socket = FindSocket(ctx.r4.u32))
                vdp = socket->vdp, datagram = socket->type == 2;
        }
        if (datagram && kernel::dashxnet::Bind(guestPort, vdp))
        {
            {
                std::lock_guard lock(g_netMutex);
                if (Socket* socket = FindSocket(ctx.r4.u32))
                    socket->dashPort = guestPort;
            }
            StartDashReceiver();
        }
    }
    Finish(ctx, result);
}

// INT NetDll_connect(XNCALLER_TYPE Caller, SOCKET s, const sockaddr* name, int namelen)
GUEST_IMPORT(NetDll_connect)
{
    Endpoint address;
    const HostSocketHandle host = HostSocket(ctx.r4.u32);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    if (!ReadAddress(ctx.r5.u32, ctx.r6.u32, address))
        return Fail(ctx, kWsaEFault);
    if (kernel::titleserver::ServiceOf(address.address))
    {
        // A title server (XNetServerToInAddr's address): a stream of our Xbox LIVE server, bridged through the loopback.
        uint16_t bridge = 0;
        const uint16_t source = BoundPort(host);
        const int error = kernel::titleserver::PrepareConnect(address.address, address.port, source, LiveUser(),
                                                              kernel::TitleId(), bridge);
        if (error)
            return Fail(ctx, uint32_t(error));
        address.address = kLoopback;
        address.port = bridge;
    }
    Finish(ctx, net::Connect(host, address.address, address.port));
}

// INT NetDll_listen(XNCALLER_TYPE Caller, SOCKET s, int backlog)
GUEST_IMPORT(NetDll_listen)
{
    const HostSocketHandle host = HostSocket(ctx.r4.u32);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    Finish(ctx, net::Listen(host, int(ctx.r5.u32)));
}

// SOCKET NetDll_accept(XNCALLER_TYPE Caller, SOCKET s, sockaddr* addr, int* addrlen)
GUEST_IMPORT(NetDll_accept)
{
    const HostSocketHandle host = HostSocket(ctx.r4.u32);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    Endpoint address;
    const HostSocketHandle accepted = net::Accept(host, &address.address, &address.port);
    if (accepted == kNoHostSocket)
        return Fail(ctx, uint32_t(net::LastError()));
    WriteAddress(address, ctx.r5.u32, ctx.r6.u32);
    ctx.r3.u64 = AddSocket(accepted, 1);
}

// INT NetDll_getsockname / NetDll_getpeername(XNCALLER_TYPE Caller, SOCKET s, sockaddr* name, int* namelen)
GUEST_IMPORT(NetDll_getsockname)
{
    const HostSocketHandle host = HostSocket(ctx.r4.u32);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    Endpoint address;
    if (!net::LocalAddress(host, address.address, address.port))
        return Fail(ctx, uint32_t(net::LastError()));
    address.port = GuestPort(host, address.port);
    WriteAddress(address, ctx.r5.u32, ctx.r6.u32);
    ctx.r3.u64 = 0;
}

GUEST_IMPORT(NetDll_getpeername)
{
    const HostSocketHandle host = HostSocket(ctx.r4.u32);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    Endpoint address;
    if (!net::PeerAddress(host, address.address, address.port))
        return Fail(ctx, uint32_t(net::LastError()));
    if (address.address == kLoopback)
        if (const auto peer = kernel::titleserver::PeerOfBridge(address.port)) // a title server's stream
        {
            address.address = peer->first;
            address.port = peer->second;
        }
    WriteAddress(address, ctx.r5.u32, ctx.r6.u32);
    ctx.r3.u64 = 0;
}

// INT NetDll_send(XNCALLER_TYPE Caller, SOCKET s, const char* buf, int len, int flags)
GUEST_IMPORT(NetDll_send)
{
    const HostSocketHandle host = HostSocket(ctx.r4.u32);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    const int sent = net::Send(host, guest::g_memory.Translate(ctx.r5.u32), ctx.r6.u32, int(ctx.r7.u32));
    if (sent < 0)
        return Fail(ctx, uint32_t(net::LastError()));
    ctx.r3.u64 = uint32_t(sent);
}

// INT NetDll_sendto(XNCALLER_TYPE Caller, SOCKET s, const char* buf, int len, int flags, const sockaddr* to,
//                   int tolen) (XAM 0x81746900 -> 0x81746100): XAM's own checks first (no address or port; a multicast
// destination needs option 0x5801), then the PC socket sends it (and checks SO_BROADCAST itself).
GUEST_IMPORT(NetDll_sendto)
{
    auto& mem = guest::g_memory;
    const uint32_t caller = ctx.r3.u32, handle = ctx.r4.u32, buffer = ctx.r5.u32, length = ctx.r6.u32;
    const uint32_t flags = ctx.r7.u32, to = ctx.r8.u32, toLength = ctx.r9.u32;
    if (!WinsockStarted(caller))
        return Fail(ctx, kWsaNotInitialised);
    const HostSocketHandle host = HostSocket(handle);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    int sent;
    if (to == 0)
        sent = net::Send(host, mem.Translate(buffer), length, int(flags));
    else
    {
        Endpoint address;
        if (!ReadAddress(to, toLength, address))
            return Fail(ctx, kWsaEFault);
        if (address.address == 0 || address.port == 0)
            return Fail(ctx, kWsaEAddrNotAvail);
        if ((address.address >> 28) == 0xE && !MulticastSend(handle))
            return Fail(ctx, kWsaEAddrNotAvail);
        int dashError = 0;
        if (SendThroughDash(handle, host, address, reinterpret_cast<const uint8_t*>(mem.Translate(buffer)), length, dashError))
        {
            if (dashError)
                return Fail(ctx, uint32_t(dashError));
            ctx.r3.u64 = length; // a peer association of the dashboard's XNet
            return;
        }
        if (SendThroughLive(host, address, reinterpret_cast<const uint8_t*>(mem.Translate(buffer)), length))
        {
            ctx.r3.u64 = length; // a console of our Xbox LIVE server: relayed or direct (live/game.cpp)
            return;
        }
        {
            // A title server (XNetServerToInAddr's address): a datagram through our Xbox LIVE server.
            static std::once_flag injector;
            std::call_once(injector, [] {
                kernel::titleserver::SetInjector([](uint32_t from, uint16_t fromPort, uint16_t toPort,
                                                    const std::vector<uint8_t>& data) {
                    InjectDatagram(from, fromPort, toPort, data, false);
                });
            });
            int error = 0;
            if (kernel::titleserver::SendDatagram(address.address, address.port, GuestPort(host, BoundPort(host)),
                                                  LiveUser(), kernel::TitleId(),
                                                  reinterpret_cast<const uint8_t*>(mem.Translate(buffer)), length, error))
            {
                if (error)
                    return Fail(ctx, uint32_t(error));
                ctx.r3.u64 = length;
                return;
            }
        }
        sent = net::SendTo(host, mem.Translate(buffer), length, int(flags), address.address, address.port);
    }
    if (sent < 0)
        return Fail(ctx, uint32_t(net::LastError()));
    ctx.r3.u64 = uint32_t(sent);
}

// INT NetDll_recv(XNCALLER_TYPE Caller, SOCKET s, char* buf, int len, int flags)
GUEST_IMPORT(NetDll_recv)
{
    if (!WinsockStarted(ctx.r3.u32))
        return Fail(ctx, kWsaNotInitialised);
    const HostSocketHandle host = HostSocket(ctx.r4.u32);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    guest::PrepareHostWrite(ctx.r5.u32, ctx.r6.u32); // the socket writes from kernel mode
    const int received = net::Receive(host, guest::g_memory.Translate(ctx.r5.u32), ctx.r6.u32, int(ctx.r7.u32));
    if (received < 0)
        return Fail(ctx, uint32_t(net::LastError()));
    ctx.r3.u64 = uint32_t(received);
}

// INT NetDll_recvfrom(XNCALLER_TYPE Caller, SOCKET s, char* buf, int len, int flags, sockaddr* from, int* fromlen)
// (XAM 0x81746610): Winsock started, the socket, then the receive; the source as an AF_INET sockaddr_in (16 bytes).
GUEST_IMPORT(NetDll_recvfrom)
{
    if (!WinsockStarted(ctx.r3.u32))
        return Fail(ctx, kWsaNotInitialised);
    const HostSocketHandle host = HostSocket(ctx.r4.u32);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    Endpoint address;
    guest::PrepareHostWrite(ctx.r5.u32, ctx.r6.u32); // the socket writes from kernel mode
    const int received = net::ReceiveFrom(host, guest::g_memory.Translate(ctx.r5.u32), ctx.r6.u32, int(ctx.r7.u32),
                                          &address.address, &address.port);
    if (received < 0)
        return Fail(ctx, uint32_t(net::LastError()));
    TranslateInjectedSource(address);
    WriteAddress(address, ctx.r9.u32, ctx.r10.u32);
    ctx.r3.u64 = uint32_t(received);
}

// INT NetDll_ioctlsocket(XNCALLER_TYPE Caller, SOCKET s, long cmd, u_long* argp) (XAM 0x81743180): FIONBIO
// (0x8004667E) and FIONREAD (0x4004667F), as on the PC; any other command is WSAENOPROTOOPT as in XAM.
GUEST_IMPORT(NetDll_ioctlsocket)
{
    auto& mem = guest::g_memory;
    const uint32_t command = ctx.r5.u32, argument = ctx.r6.u32;
    if (!WinsockStarted(ctx.r3.u32))
        return Fail(ctx, kWsaNotInitialised);
    const HostSocketHandle host = HostSocket(ctx.r4.u32);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    if (command != 0x8004667E && command != 0x4004667F)
        return Fail(ctx, kWsaENoProtoOpt);
    if (argument == 0)
        return Fail(ctx, kWsaEFault);
    uint32_t value = mem.Read32(argument);
    const bool ok = command == 0x8004667E ? net::SetBlocking(host, value == 0) : net::Pending(host, value);
    if (!ok)
        return Fail(ctx, uint32_t(net::LastError()));
    mem.Write32(argument, value);
    ctx.r3.u64 = 0;
}

// INT NetDll_select(XNCALLER_TYPE Caller, int nfds, fd_set* readfds, fd_set* writefds, fd_set* exceptfds,
//                   const timeval* timeout): fd_set = { u_int fd_count; SOCKET fd_array[64]; }, timeval = { long
// tv_sec, tv_usec; }. The PC's select waits on the sockets behind the handles; the sets are rewritten with the guest
// handles that are ready.
GUEST_IMPORT(NetDll_select)
{
    auto& mem = guest::g_memory;
    if (!WinsockStarted(ctx.r3.u32))
        return Fail(ctx, kWsaNotInitialised);
    const uint32_t guestSets[3] = { ctx.r5.u32, ctx.r6.u32, ctx.r7.u32 };
    const uint32_t timeoutPtr = ctx.r8.u32;
    constexpr uint32_t kFdSetSize = 64; // the console's FD_SETSIZE
    std::vector<HostSocketHandle> sets[3];
    std::vector<std::pair<uint32_t, HostSocketHandle>> members[3];
    for (int i = 0; i < 3; i++)
    {
        if (guestSets[i] == 0)
            continue;
        const uint32_t count = std::min<uint32_t>(mem.Read32(guestSets[i]), kFdSetSize);
        for (uint32_t j = 0; j < count; j++)
        {
            const uint32_t handle = mem.Read32(guestSets[i] + 4 + j * 4);
            const HostSocketHandle host = HostSocket(handle);
            if (host == kNoHostSocket)
                return Fail(ctx, kWsaENotSock);
            sets[i].push_back(host);
            members[i].push_back({ handle, host });
        }
    }
    int64_t timeout = -1;
    if (timeoutPtr)
        timeout = int64_t(int32_t(mem.Read32(timeoutPtr))) * 1000000 + int32_t(mem.Read32(timeoutPtr + 4));
    const int ready = net::Select(guestSets[0] ? &sets[0] : nullptr, guestSets[1] ? &sets[1] : nullptr,
                                  guestSets[2] ? &sets[2] : nullptr, timeout);
    if (ready < 0)
        return Fail(ctx, uint32_t(net::LastError()));
    for (int i = 0; i < 3; i++)
    {
        if (guestSets[i] == 0)
            continue;
        uint32_t count = 0;
        for (const auto& [handle, host] : members[i])
            if (std::find(sets[i].begin(), sets[i].end(), host) != sets[i].end())
                mem.Write32(guestSets[i] + 4 + count++ * 4, handle);
        mem.Write32(guestSets[i], count);
    }
    ctx.r3.u64 = uint32_t(ready);
}

// INT NetDll_shutdown(XNCALLER_TYPE Caller, SOCKET s, int how)
GUEST_IMPORT(NetDll_shutdown)
{
    const HostSocketHandle host = HostSocket(ctx.r4.u32);
    if (host == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    Finish(ctx, net::Shutdown(host, int(ctx.r5.u32)));
}

// INT NetDll_closesocket(XNCALLER_TYPE Caller, SOCKET s)
GUEST_IMPORT(NetDll_closesocket)
{
    HostSocketHandle host;
    uint16_t dashPort = 0;
    {
        std::lock_guard lock(g_netMutex);
        auto it = g_sockets.find(ctx.r4.u32);
        if (it == g_sockets.end())
            return Fail(ctx, kWsaENotSock);
        host = it->second.host;
        dashPort = it->second.dashPort;
        g_sockets.erase(it);
    }
    if (dashPort)
        kernel::dashxnet::Unbind(dashPort);
    net::Close(host);
    ctx.r3.u64 = 0;
}

// BOOL NetDll_XHttpStartup(XNCALLER_TYPE Caller, DWORD Reserved, XHTTP_STARTUP_PARAMS* Params) (XAM 0x8176BEF8): a
// reference-counted HTTP session per caller that starts Winsock 2.0 for it. Needs no network.
GUEST_IMPORT(NetDll_XHttpStartup)
{
    const uint32_t caller = ctx.r3.u32;
    if (!ValidCaller(caller))
    {
        SetLastError(ctx, kWsaEInval);
        ctx.r3.u64 = 0;
        return;
    }
    bool first;
    {
        std::lock_guard lock(g_netMutex);
        first = g_xhttpReferences[caller]++ == 0;
    }
    if (first)
        WSAStartup(caller, 0x0002, 0);
    SetLastError(ctx, 0);
    ctx.r3.u64 = 1;
}

// BOOL NetDll_XHttpShutdown(XNCALLER_TYPE Caller) (XAM 0x8176C020): the last reference cleans up Winsock;
// ERROR_XHTTP_NOT_INITIALIZED (12172) if not started.
GUEST_IMPORT(NetDll_XHttpShutdown)
{
    const uint32_t caller = ctx.r3.u32;
    bool last;
    {
        std::lock_guard lock(g_netMutex);
        if (!ValidCaller(caller) || g_xhttpReferences[caller] == 0)
        {
            SetLastError(ctx, 12172);
            ctx.r3.u64 = 0;
            return;
        }
        last = --g_xhttpReferences[caller] == 0;
    }
    if (last)
        WSACleanup(caller);
    ctx.r3.u64 = 1;
}

// DWORD NetDll_XNetGetEthernetLinkStatus(XNCALLER_TYPE Caller): XNET_ETHERNET_LINK_* flags: ACTIVE | 100MBPS |
// FULL_DUPLEX (0x0B) for the wired adapter on the PC's network, as the adapter driver reports it (NicGetLinkState);
// 0 = no link (no cable).
GUEST_IMPORT(NetDll_XNetGetEthernetLinkStatus)
{
    ctx.r3.u64 = Network().connected ? 0x0B : 0;
}

// DWORD NetDll_XNetGetTitleXnAddr(XNCALLER_TYPE Caller, XNADDR* Address)
// XNADDR (36 bytes): ina +0, inaOnline +4, wPortOnline +8, abEnet[6] +10, abOnline[20] +16.
// The MAC address and byte +0x20 = 1 (XNET_XNADDR_PLATFORM_XBOX360) always. On the PC's network: its IP address with
// XNET_GET_XNADDR_ETHERNET | DHCP or STATIC | GATEWAY | DNS (0x02 | 0x08 / 0x04 | 0x20 | 0x40). Without a link XAM
// 17559 (0x81741280 -> 0x8174AC90), once link detection has finished, returns XNET_GET_XNADDR_ETHERNET |
// XNET_GET_XNADDR_TROUBLESHOOT (0x8002) and no IP address. (ONLINE, with inaOnline / abOnline, needs the LIVE
// service's security gateway: not modelled.)
GUEST_IMPORT(NetDll_XNetGetTitleXnAddr)
{
    ctx.r3.u64 = kernel::WriteTitleXnAddr(ctx.r4.u32);
}

// The XNADDR above at `address`; returns its XNET_GET_XNADDR_* flags (also XSessionCreate's host address,
// kernel/xam_msg.cpp).
uint32_t kernel::WriteTitleXnAddr(uint32_t address)
{
    auto& mem = guest::g_memory;
    const HostNetwork& network = Network();
    std::memset(mem.Translate(address), 0, 36);
    std::memcpy(mem.Translate(address + 10), Settings().macAddress.data(), 6);
    mem.Write8(address + 0x20, 1);
    if (!network.connected)
    {
        return 0x00008002;
    }
    std::memcpy(mem.Translate(address), &network.address, 4);
    uint32_t status = 0x02 | (network.dhcp ? 0x08 : 0x04) | 0x20 | (network.dns ? 0x40 : 0);
    // Inside Native Dashboard on its Xbox LIVE: the console's own XNADDR (its gateway's inaOnline / abOnline,
    // kernel/dash_xnet.h), which other consoles reach through their security associations.
    if (uint8_t own[0x24]; kernel::dashxnet::TitleXnAddr(own))
    {
        std::memcpy(mem.Translate(address), own, sizeof(own));
        return status | 0x80; // XNET_GET_XNADDR_ONLINE
    }
    // Signed in to our Xbox LIVE: the online address is the console's handle 10.x.y.z (what XNetXnAddrToInAddr registers
    // for other consoles), abOnline starts with its XUID. ina stays the LAN address: on a console ina is the address
    // system link (XNKID kinds 0x00 / 0x40) uses and inaOnline the one the security gateway knows, which online
    // sessions (kind 0x80) use (XAM 0x817543C8), so a title that sends its own XNADDR to its peers works across
    // networks, and on one LAN as before.
    for (uint32_t user = 0; user < 4; user++)
        if (live::SignedIn(user))
            if (const auto profile = kernel::users::SignedIn(user); profile && profile->onlineXuid != 0)
            {
                mem.Write32(address + 4, live::game::AddressHandle(profile->onlineXuid));
                mem.Write64(address + 16, profile->onlineXuid);
                status |= 0x80; // XNET_GET_XNADDR_ONLINE
                break;
            }
    return status;
}

// XNet's secure addressing on the PC's network. On a console XNetXnAddrToInAddr gives an address that XNet's secure
// layer maps to the peer (after a key exchange under the session key); here every console is a PC on the LAN, so a
// peer's address is the IP address in its XNADDR, and the reverse lookup finds the XNADDR it came with.
namespace
{
    std::mutex g_peerMutex;
    std::map<uint32_t, std::array<uint8_t, 36>> g_peers; // IP address (as stored: network order) -> its XNADDR
    std::map<uint64_t, std::array<uint8_t, 16>> g_keys;   // registered XNKID -> XNKEY
    uint64_t g_lastKey = 0;
}

// INT NetDll_XNetXnAddrToInAddr(XNCALLER_TYPE Caller, const XNADDR* pxna, const XNKID* pxnkid, IN_ADDR* pina)
GUEST_IMPORT(NetDll_XNetXnAddrToInAddr)
{
    auto& mem = guest::g_memory;
    const uint32_t xnaddr = ctx.r4.u32, out = ctx.r6.u32;
    if (xnaddr == 0 || out == 0)
    {
        ctx.r3.u64 = kWsaEInval;
        return;
    }
    // XAM 0x817543C8: an online peer session's XNKID (top bits 0x80) is reached at inaOnline, anything else (system
    // link) at ina. Here inaOnline counts when it is the handle of the XUID in abOnline (a console of our Xbox LIVE,
    // which is reached through live::game wherever it is); a TSADDR-less XNADDR with only a handle works too.
    const uint32_t kind = ctx.r5.u32 ? mem.Read8(ctx.r5.u32) & 0xE0u : 0u;
    if (kind == 0x80 && kernel::dashxnet::Available())
    {
        // An online session inside Native Dashboard: the dashboard's security association (kernel/dash_xnet.h).
        uint32_t ina = 0;
        const int error = kernel::dashxnet::XnAddrToInAddr(static_cast<const uint8_t*>(mem.Translate(xnaddr)),
                                                           static_cast<const uint8_t*>(mem.Translate(ctx.r5.u32)), ina);
        if (error == 0)
            mem.Write32(out, ina);
        ctx.r3.u64 = uint32_t(error);
        return;
    }
    const uint32_t inaValue = mem.Read32(xnaddr), onlineValue = mem.Read32(xnaddr + 4);
    const uint64_t onlineXuid = mem.Read64(xnaddr + 16);
    const bool liveHandle = (onlineValue >> 24) == 10 && onlineXuid != 0 && live::game::AddressHandle(onlineXuid) == onlineValue;
    const uint32_t offset = (liveHandle && (kind == 0x80 || inaValue == 0)) ? 4 : 0;
    if (mem.Read32(xnaddr + offset) == 0)
    {
        ctx.r3.u64 = kWsaEInval;
        return;
    }
    uint32_t address;
    std::memcpy(&address, mem.Translate(xnaddr + offset), 4);
    {
        std::lock_guard lock(g_peerMutex);
        std::memcpy(g_peers[address].data(), mem.Translate(xnaddr), 36);
    }
    {
        // A console of our Xbox LIVE server (a search result's XNADDR: ina is the handle 10.x.y.z, abOnline starts
        // with the XUID the handle is made of): datagrams to it go through live::game (SendThroughLive).
        const uint32_t handle = _byteswap_ulong(address);
        const uint64_t xuid = mem.Read64(xnaddr + 16);
        if ((handle >> 24) == 10 && xuid != 0 && live::game::AddressHandle(xuid) == handle)
        {
            std::lock_guard lock(g_netMutex);
            g_liveHandles.insert(handle);
        }
    }
    std::memcpy(mem.Translate(out), &address, 4);
    ctx.r3.u64 = 0;
}

// INT NetDll_XNetXnAddrToMachineId(XNCALLER_TYPE Caller, const XNADDR* pxnaddr, ULONGLONG* pqwMachineId): the machine
// ID of the console behind an online XNADDR. INFER: the first 8 bytes of abOnline (+16), where a console's XNADDR
// carries its online identity; ours hold the player's online XUID (XNetGetTitleXnAddr above, search results), so
// every console of our Xbox LIVE has its own. An XNADDR without one (not online) is WSAEINVAL. Minecraft asks it of
// its own address once the profile is on Xbox LIVE.
GUEST_IMPORT(NetDll_XNetXnAddrToMachineId)
{
    auto& mem = guest::g_memory;
    const uint32_t xnaddr = ctx.r4.u32, out = ctx.r5.u32;
    if (xnaddr == 0 || out == 0 || mem.Read64(xnaddr + 16) == 0)
    {
        ctx.r3.u64 = kWsaEInval;
        return;
    }
    mem.Write64(out, mem.Read64(xnaddr + 16));
    ctx.r3.u64 = 0;
}

// INT NetDll_XNetInAddrToXnAddr(XNCALLER_TYPE Caller, IN_ADDR ina, XNADDR* pxna, XNKID* pxnkid): the XNADDR an address
// came with (else only the address) and the session key registered last. IN_ADDR arrives in a register as guest
// memory holds it.
GUEST_IMPORT(NetDll_XNetInAddrToXnAddr)
{
    auto& mem = guest::g_memory;
    const uint32_t xnaddr = ctx.r5.u32, keyId = ctx.r6.u32;
    if (xnaddr == 0)
    {
        ctx.r3.u64 = kWsaEInval;
        return;
    }
    if (kernel::dashxnet::IsAssociation(ctx.r4.u32))
    {
        uint8_t kid[8];
        if (!kernel::dashxnet::InAddrToXnAddr(ctx.r4.u32, static_cast<uint8_t*>(mem.Translate(xnaddr)), kid))
        {
            ctx.r3.u64 = kWsaEInval;
            return;
        }
        if (keyId)
            std::memcpy(mem.Translate(keyId), kid, 8);
        ctx.r3.u64 = 0;
        return;
    }
    mem.Write32(xnaddr, ctx.r4.u32);
    uint32_t address;
    std::memcpy(&address, mem.Translate(xnaddr), 4);
    std::lock_guard lock(g_peerMutex);
    if (auto it = g_peers.find(address); it != g_peers.end())
        std::memcpy(mem.Translate(xnaddr), it->second.data(), 36);
    else
        std::memset(mem.Translate(xnaddr + 4), 0, 32);
    if (keyId)
        mem.Write64(keyId, g_lastKey);
    ctx.r3.u64 = 0;
}

// INT NetDll_XNetServerToInAddr(XNCALLER_TYPE Caller, IN_ADDR ina, DWORD ServiceId, IN_ADDR* pina) (XAM 0x81740FC0 ->
// 0x81754770), INT NetDll_XNetTsAddrToInAddr(Caller, const TSADDR* ptsa, DWORD ServiceId, const XNKID* pxnkid, IN_ADDR*
// pina) (0x81740FF0 -> 0x817548A8) and INT NetDll_XNetInAddrToServer(Caller, IN_ADDR ina, IN_ADDR* pina) (0x81741058 ->
// 0x8174DB50): title servers (XLSP), kernel/xam_titleserver_core.h. XNet not started is WSANOTINITIALISED (0x276D).
GUEST_IMPORT(NetDll_XNetServerToInAddr)
{
    auto& mem = guest::g_memory;
    if (!g_xnetStarted)
    {
        ctx.r3.u64 = 0x276D;
        return;
    }
    uint32_t address = 0;
    const int error = ValidCaller(ctx.r3.u32) && ctx.r6.u32
                          ? kernel::titleserver::ServerToInAddr(ctx.r4.u32, ctx.r5.u32, LiveUser(), kernel::TitleId(), address)
                          : int(kWsaEInval);
    if (error == 0)
        mem.Write32(ctx.r6.u32, address);
    ctx.r3.u64 = uint32_t(error);
}

GUEST_IMPORT(NetDll_XNetTsAddrToInAddr)
{
    auto& mem = guest::g_memory;
    if (!g_xnetStarted)
    {
        ctx.r3.u64 = 0x276D;
        return;
    }
    const uint32_t tsaddr = ctx.r4.u32, key = ctx.r6.u32, out = ctx.r7.u32;
    uint32_t address = 0;
    const int error = ValidCaller(ctx.r3.u32) && tsaddr && key && out
                          ? kernel::titleserver::TsAddrToInAddr(mem.Read32(tsaddr), mem.Read32(tsaddr + 4), mem.Read8(key),
                                                                ctx.r5.u32, LiveUser(), kernel::TitleId(), address)
                          : int(kWsaEInval);
    if (error == 0)
        mem.Write32(out, address);
    ctx.r3.u64 = uint32_t(error);
}

GUEST_IMPORT(NetDll_XNetInAddrToServer)
{
    if (!g_xnetStarted)
    {
        ctx.r3.u64 = 0x276D;
        return;
    }
    uint32_t gateway = 0;
    const int error = ValidCaller(ctx.r3.u32) && ctx.r5.u32 ? kernel::titleserver::InAddrToServer(ctx.r4.u32, gateway)
                                                            : int(kWsaEInval);
    if (error == 0)
        guest::g_memory.Write32(ctx.r5.u32, gateway);
    ctx.r3.u64 = uint32_t(error);
}

// INT NetDll_XNetUnregisterInAddr(XNCALLER_TYPE Caller, IN_ADDR ina)
GUEST_IMPORT(NetDll_XNetUnregisterInAddr)
{
    if (kernel::dashxnet::IsAssociation(ctx.r4.u32))
    {
        ctx.r3.u64 = uint32_t(kernel::dashxnet::UnregisterInAddr(ctx.r4.u32));
        return;
    }
    const uint32_t address = _byteswap_ulong(ctx.r4.u32); // as memory holds it
    std::lock_guard lock(g_peerMutex);
    ctx.r3.u64 = g_peers.erase(address) ? 0 : kWsaEInval;
}

// INT NetDll_XNetRegisterKey(XNCALLER_TYPE Caller, const XNKID* pxnkid, const XNKEY* pxnkey): XNKID 8 bytes, XNKEY
// 16. Registering one twice is WSAEALREADY.
GUEST_IMPORT(NetDll_XNetRegisterKey)
{
    auto& mem = guest::g_memory;
    if (ctx.r4.u32 == 0 || ctx.r5.u32 == 0)
    {
        ctx.r3.u64 = kWsaEInval;
        return;
    }
    const uint64_t id = mem.Read64(ctx.r4.u32);
    std::lock_guard lock(g_peerMutex);
    auto [it, added] = g_keys.try_emplace(id);
    if (!added)
    {
        ctx.r3.u64 = 10037; // WSAEALREADY
        return;
    }
    std::memcpy(it->second.data(), mem.Translate(ctx.r5.u32), 16);
    g_lastKey = id;
    // An online session's key inside Native Dashboard: registered with the dashboard's XNet too (its key exchange and
    // QoS use it). INFER: its answer is logged only; the title gets this list's.
    if ((id >> 56 & 0xE0) == 0x80 && kernel::dashxnet::Available())
        if (const int r = kernel::dashxnet::RegisterKey(static_cast<const uint8_t*>(mem.Translate(ctx.r4.u32)),
                                                        static_cast<const uint8_t*>(mem.Translate(ctx.r5.u32)));
            r && r != 0x2735)   // (0x2735: XSessionCreate registered it already, kernel/xam_msg.cpp)
            Log("XNet: the dashboard refused session key {:016X} ({:X})", id, r);
    ctx.r3.u64 = 0;
}

// INT NetDll_XNetUnregisterKey(XNCALLER_TYPE Caller, const XNKID* pxnkid)
GUEST_IMPORT(NetDll_XNetUnregisterKey)
{
    const uint64_t id = ctx.r4.u32 ? guest::g_memory.Read64(ctx.r4.u32) : 0;
    if ((id >> 56 & 0xE0) == 0x80 && kernel::dashxnet::Available())
        kernel::dashxnet::UnregisterKey(static_cast<const uint8_t*>(guest::g_memory.Translate(ctx.r4.u32)));
    std::lock_guard lock(g_peerMutex);
    if (g_keys.erase(id) == 0)
    {
        ctx.r3.u64 = kWsaEInval;
        return;
    }
    if (g_lastKey == id)
        g_lastKey = g_keys.empty() ? 0 : g_keys.rbegin()->first;
    ctx.r3.u64 = 0;
}

// INT NetDll_XNetConnect(XNCALLER_TYPE Caller, IN_ADDR ina) / DWORD NetDll_XNetGetConnectStatus(XNCALLER_TYPE Caller,
// IN_ADDR ina): XNet's key exchange with the peer; on the LAN there is nothing to exchange: CONNECTED (2) at once.
// An association of the dashboard's XNet (kernel/dash_xnet.h) runs its key exchange there.
GUEST_IMPORT(NetDll_XNetConnect)
{
    ctx.r3.u64 = kernel::dashxnet::IsAssociation(ctx.r4.u32) ? uint32_t(kernel::dashxnet::Connect(ctx.r4.u32)) : 0;
}

GUEST_IMPORT(NetDll_XNetGetConnectStatus)
{
    ctx.r3.u64 = kernel::dashxnet::IsAssociation(ctx.r4.u32) ? kernel::dashxnet::GetConnectStatus(ctx.r4.u32) : 2;
}

// INT NetDll_XNetInAddrToString(XNCALLER_TYPE Caller, IN_ADDR ina, char* pchBuf, INT cchBuf): dotted decimal;
// WSAEMSGSIZE when it does not fit.
GUEST_IMPORT(NetDll_XNetInAddrToString)
{
    auto& mem = guest::g_memory;
    const uint32_t address = ctx.r4.u32, buffer = ctx.r5.u32, size = ctx.r6.u32;
    const std::string text = std::to_string(address >> 24) + "." + std::to_string(address >> 16 & 0xFF) + "." +
                             std::to_string(address >> 8 & 0xFF) + "." + std::to_string(address & 0xFF);
    if (buffer == 0 || int32_t(size) <= int32_t(text.size()))
    {
        ctx.r3.u64 = kWsaEMsgSize;
        return;
    }
    std::memcpy(mem.Translate(buffer), text.c_str(), text.size() + 1);
    ctx.r3.u64 = 0;
}

// INT NetDll_XNetRandom(XNCALLER_TYPE Caller, BYTE* Buffer, UINT Length): cryptographically random bytes.
GUEST_IMPORT(NetDll_XNetRandom)
{
    if (ctx.r4.u32 && ctx.r5.u32)
        platform::RandomBytes(guest::g_memory.Translate(ctx.r4.u32), ctx.r5.u32);
    ctx.r3.u64 = 0;
}

// Background downloads (marketplace content queued from Xbox LIVE). Nothing downloads without a network; the mode is
// remembered so a later XamBackgroundDownloadGetMode returns what the title set (default XBACKGROUND_DOWNLOAD_MODE_AUTO).
namespace
{
    std::atomic<uint32_t> g_backgroundDownloadMode = 2; // XBACKGROUND_DOWNLOAD_MODE_AUTO
}

// DWORD XamBackgroundDownloadSetMode(XBACKGROUND_DOWNLOAD_MODE Mode): ALWAYS_ALLOW = 1, AUTO = 2.
GUEST_IMPORT(XamBackgroundDownloadSetMode)
{
    g_backgroundDownloadMode = ctx.r3.u32;
    ctx.r3.u64 = 0;
}

// DWORD XamBackgroundDownloadGetActiveItem(PDWORD State, PVOID Item) (XAM 0x81710080 -> 0x81712B80): with both
// pointers set, the downloader's current state (+0x72C) and its 0x380-byte active item (+0x738, the package path at
// +0x164) under its lock; returns 0 always. Nothing ever downloads here, so the downloader is as XAM starts it: zeros.
// System Settings > Storage compares the path with a package's before deleting it (dash 0x928A9810).
GUEST_IMPORT(XamBackgroundDownloadGetActiveItem)
{
    auto& mem = guest::g_memory;
    if (ctx.r3.u32 && ctx.r4.u32)
    {
        mem.Write32(ctx.r3.u32, 0);
        std::memset(mem.Translate(ctx.r4.u32), 0, 0x380);
    }
    ctx.r3.u64 = 0;
}

// BOOL XamDoesOmniNeedConfiguration() (XAM 0x816E27F8): TRUE when the network adapter reports a built-in wireless
// adapter (NIC option 11001, bit 0) whose settings (option 0x0D010102) are empty. This console has a wired adapter
// only (see NetDll_XNetGetOpt 11004): FALSE.
GUEST_IMPORT(XamDoesOmniNeedConfiguration)
{
    ctx.r3.u64 = 0;
}

// Ethernet interception: raw frames past XNet's IP stack. The dash uses it for its LAN diagnostics protocol
// (EtherType 0x886F, "XBOX" magic; dash 0x92365118 receives, 0x92365230 builds; Network Settings' PC connection
// tests). A PC socket cannot put raw Ethernet frames on the LAN, so frames sent go nowhere, as on a LAN where no PC
// answers that protocol: the dash's tests time out. Registrations are kept as XAM keeps them.
namespace
{
    struct InterceptSlot
    {
        uint32_t callback = 0, context = 0, owner = 0;
    };
    std::mutex g_interceptMutex;
    InterceptSlot g_interceptSlots[3];
}

// INT NetDll_XnpEthernetInterceptSetExtendedReceiveCallback(XNCALLER_TYPE Caller, PVOID Callback, PVOID Context,
// DWORD* Index) (XAM 0x817606C8): a callback registers in the first of three free slots (*Index; WSAEALREADY when
// none is free); a null callback releases slot *Index if this caller holds it (else WSASYSNOTREADY). A null Index is
// WSAEINVAL.
GUEST_IMPORT(NetDll_XnpEthernetInterceptSetExtendedReceiveCallback)
{
    auto& mem = guest::g_memory;
    const uint32_t caller = ctx.r3.u32, callback = ctx.r4.u32, context = ctx.r5.u32, index = ctx.r6.u32;
    if (index == 0)
    {
        ctx.r3.u64 = kWsaEInval;
        return;
    }
    std::lock_guard lock(g_interceptMutex);
    if (callback == 0)
    {
        const uint32_t slot = mem.Read32(index);
        if (slot >= std::size(g_interceptSlots) || g_interceptSlots[slot].owner != caller)
        {
            ctx.r3.u64 = 10091; // WSASYSNOTREADY
            return;
        }
        g_interceptSlots[slot] = {};
        ctx.r3.u64 = 0;
        return;
    }
    for (uint32_t slot = 0; slot < std::size(g_interceptSlots); slot++)
        if (g_interceptSlots[slot].callback == 0)
        {
            g_interceptSlots[slot] = { callback, context, caller };
            mem.Write32(index, slot);
            ctx.r3.u64 = 0;
            return;
        }
    ctx.r3.u64 = 10037; // WSAEALREADY
}

// INT NetDll_XnpEthernetInterceptSetCallbacks(XNCALLER_TYPE Caller, PVOID Context, PVOID ReceiveCallback, PVOID
// Other) (ordinal 109): the older single-registration form 1888's Media Center uses (0x923F1FE0 registers its receive
// callback 0x923F0CD0 in r5; 0x923F0C44 clears it with all zero). INFER from those two calls (no XAM of that time to
// read): kept as the caller's registration and 0; no frames arrive from the PC's network (above), as for the
// extended form.
GUEST_IMPORT(NetDll_XnpEthernetInterceptSetCallbacks)
{
    static InterceptSlot legacy;
    std::lock_guard lock(g_interceptMutex);
    legacy = ctx.r5.u32 ? InterceptSlot{ ctx.r5.u32, ctx.r4.u32, ctx.r3.u32 } : InterceptSlot{};
    ctx.r3.u64 = 0;
}

// INT NetDll_XnpEthernetInterceptXmit(XNCALLER_TYPE Caller, const BYTE* Frame, DWORD Length) (XAM 0x81760C50 copies
// the frame into a packet for the adapter): no raw frames on the PC's network (above).
GUEST_IMPORT(NetDll_XnpEthernetInterceptXmit)
{
    ctx.r3.u64 = 0;
}

// INT NetDll_XnpConfig(XNCALLER_TYPE Caller, const XNP_CONFIG* Config, DWORD Flags) (ordinal 104; XAM 0x81741478 ->
// 0x8175E098): XNet not started is WSANOTINITIALISED (0x276D); a NULL Config ends a test configuration (clears its
// flag, XNP +0x9A4 bit 2); else XAM restarts its IP stack with the settings in Config (static or DHCP address, DNS,
// PPPoE...; Flags 1 / 2 / 4 mark it a test configuration). 1888's Network Settings test (0x9218863C with Flags 3,
// 0x92187F74 with NULL) applies the console's settings before it tests them. Here the console's network is this PC's
// adapter as Windows configures it (above): nothing is applied, so both calls succeed.
GUEST_IMPORT(NetDll_XnpConfig)
{
    std::lock_guard lock(g_netMutex);
    ctx.r3.u64 = g_xnetStarted ? 0 : kWsaNotInitialised;
}

// INT NetDll_XnpGetConfigStatus(XNCALLER_TYPE Caller, XNP_CONFIG_STATUS* Status) (XAM 0x8175C450): the IP stack's
// configuration (0x3A bytes, cleared first): +0 its state flags (XNP +0x1230), +4 the address, +8 the subnet mask,
// +0xC four gateways, +0x1C four DNS servers (all in network order), +0x2C / +0x30 the PPPoE service name (length,
// pointer) and +0x34 / +0x38 the port mapped on the router (UPnP), both only when in use. Flags, from XAM's DHCP and
// configuration code (0x8175C598, 0x8175D7xx, 0x8175E098): 1 configuration done (addresses valid), 4 static address,
// 8 static DNS, bits 12-15 the DHCP phase (0x3000 bound), 0x80000000 with a reason bit on failure. Here: this PC's
// adapter as it is configured (DHCP bound or static); nothing when the cable is unplugged. The dash reads it for its
// network test and status pages (0x922DF5B8, 0x922DFA68: done, and DNS servers present). Returns 0.
GUEST_IMPORT(NetDll_XnpGetConfigStatus)
{
    auto& mem = guest::g_memory;
    const uint32_t status = ctx.r4.u32;
    if (status == 0)
    {
        ctx.r3.u64 = kWsaEFault;
        return;
    }
    std::memset(mem.Translate(status), 0, 0x3A);
    const HostNetwork& network = Network();
    if (network.connected)
    {
        mem.Write32(status, 1 | (network.dhcp ? 0x3000 : 4));
        std::memcpy(mem.Translate(status + 4), &network.address, 4);
        std::memcpy(mem.Translate(status + 8), &network.mask, 4);
        std::memcpy(mem.Translate(status + 0xC), network.gateways.data(), 16);
        std::memcpy(mem.Translate(status + 0x1C), network.dnsServers.data(), 16);
    }
    ctx.r3.u64 = 0;
}

// INT NetDll_XnpLoadConfigParams(XNCALLER_TYPE Caller, PXNP_CONFIG_PARAMS Params): the network settings saved in
// XConfig 5 / 1 (0x1EC bytes, RC4-encrypted and checked with an HMAC under console key 0x17; XAM 0x81763A30), else
// zeroed defaults (automatic addressing). This console has no saved network settings: the defaults. The dash ignores
// the result (and zeroes its copy itself, 0x922DF490); 0 = nothing was loaded.
GUEST_IMPORT(NetDll_XnpLoadConfigParams)
{
    if (ctx.r4.u32)
        std::memset(guest::g_memory.Translate(ctx.r4.u32), 0, 0x1EC);
    ctx.r3.u64 = 0;
}

// UPnP (NetDll_UpnpStartup / NetDll_UpnpCleanup): XAM (17559) keeps one reference-counted context per caller type
// (XNCALLER_*), created by the first startup (its own Winsock and XHTTP sessions) and freed by the last cleanup;
// startup returns 0, cleanup returns nothing meaningful. Nothing else is created here: the UPnP operations that would
// use the context (search, port mapping) need a network this console does not have.
namespace
{
    std::mutex g_upnpMutex;
    uint32_t g_upnpReferences[4] = {};
}

// INT NetDll_UpnpStartup(XNCALLER_TYPE Caller)
GUEST_IMPORT(NetDll_UpnpStartup)
{
    std::lock_guard lock(g_upnpMutex);
    if (ctx.r3.u32 < std::size(g_upnpReferences))
        g_upnpReferences[ctx.r3.u32]++;
    ctx.r3.u64 = 0;
}

// INT NetDll_UpnpCleanup(XNCALLER_TYPE Caller)
GUEST_IMPORT(NetDll_UpnpCleanup)
{
    std::lock_guard lock(g_upnpMutex);
    if (ctx.r3.u32 < std::size(g_upnpReferences) && g_upnpReferences[ctx.r3.u32] > 0)
        g_upnpReferences[ctx.r3.u32]--;
    ctx.r3.u64 = 0;
}

// ---- Overlapped Winsock (WSARecvFrom / WSARecv / WSASendTo / WSASend, WSAGetOverlappedResult) and WSA events ----
// A title's XNet library (Minecraft's QNet) keeps an overlapped receive pending on its game socket and waits on the
// WSAOVERLAPPED's event. WSAOVERLAPPED (0x14): Internal +0, InternalHigh +4, Offset +8, OffsetHigh +0xC, hEvent +0x10;
// WSABUF (8): len +0, buf +4. As Windows Winsock (the console's follows it): an operation that completes at once returns
// 0 (and still sets the event); one that cannot returns SOCKET_ERROR with WSA_IO_PENDING (997) and completes later, from
// a host thread that waits for the socket, writing the bytes and the source, then Internal (0 or the Winsock error),
// InternalHigh (bytes) and the event. Internal is STATUS_PENDING (0x103) meanwhile (XHasOverlappedIoCompleted).
// INFER: the console's XNet stores the same fields (not read in XAM); completion routines are not written (stop).
// The WSA*Event functions take no caller type (see the top of this file); the event is a manual-reset KEVENT as
// Windows' WSACreateEvent makes.
namespace
{
    constexpr uint32_t kStatusPending = 0x103;
    constexpr uint32_t kWsaIoPending = 997, kWsaIoIncomplete = 996, kWsaOperationAborted = 995;
    constexpr uint32_t kWsaInvalidHandle = 6;

    struct PendingIo
    {
        std::atomic<bool> cancel = false;
        uint32_t socket = 0;
    };
    std::mutex g_ioMutex;
    std::map<uint32_t, std::shared_ptr<PendingIo>> g_pendingIo; // by the guest WSAOVERLAPPED

    void SetGuestEvent(uint32_t handle, bool signalled)
    {
        if (handle == 0)
            return;
        const uint32_t object = kernel::LookupHandle(handle);
        if (object == 0)
            return;
        auto lock = kernel::LockDispatcher();
        guest::g_memory.Write32(object + kernel::header::kSignalState, signalled ? 1 : 0);
        if (signalled)
            kernel::NotifyDispatcherChange(object);
    }

    void CompleteIo(uint32_t overlapped, uint32_t error, uint32_t bytes, uint32_t flags)
    {
        auto& mem = guest::g_memory;
        mem.Write32(overlapped + 4, bytes);
        mem.Write32(overlapped + 0xC, flags);
        mem.Write32(overlapped + 0, error); // last: says the operation is over
        SetGuestEvent(mem.Read32(overlapped + 0x10), true);
    }

    // The WSABUF array, checked.
    struct Buffers
    {
        std::vector<std::pair<uint32_t, uint32_t>> list; // guest address, length
        uint32_t total = 0;
    };
    bool ReadBuffers(uint32_t array, uint32_t count, Buffers& out)
    {
        auto& mem = guest::g_memory;
        if (array == 0 || count == 0 || count > 64)
            return false;
        for (uint32_t i = 0; i < count; i++)
        {
            const uint32_t length = mem.Read32(array + i * 8), address = mem.Read32(array + i * 8 + 4);
            if (length && address == 0)
                return false;
            out.list.push_back({ address, length });
            out.total += length;
        }
        return true;
    }

    void Scatter(const Buffers& b, const uint8_t* data, uint32_t size)
    {
        auto& mem = guest::g_memory;
        uint32_t at = 0;
        for (const auto& [address, length] : b.list)
        {
            if (at >= size)
                break;
            const uint32_t n = std::min(length, size - at);
            guest::PrepareHostWrite(address, n);
            std::memcpy(mem.Translate(address), data + at, n);
            at += n;
        }
    }

    std::vector<uint8_t> Gather(const Buffers& b)
    {
        auto& mem = guest::g_memory;
        std::vector<uint8_t> data;
        data.reserve(b.total);
        for (const auto& [address, length] : b.list)
            data.insert(data.end(), mem.Translate(address), mem.Translate(address) + length);
        return data;
    }

    bool Readable(HostSocketHandle host, int milliseconds)
    {
        return net::Readable(host, milliseconds);
    }

    // One receive: the bytes into the buffers, the source (datagrams) into from / fromlen. Returns the Winsock error.
    uint32_t ReceiveNow(HostSocketHandle host, const Buffers& b, uint32_t flags, bool datagram, uint32_t from,
                        uint32_t fromLength, uint32_t& bytes)
    {
        std::vector<uint8_t> data(std::max<uint32_t>(b.total, 1));
        Endpoint address;
        const int received = datagram
                                 ? net::ReceiveFrom(host, data.data(), b.total, int(flags), &address.address, &address.port)
                                 : net::Receive(host, data.data(), b.total, int(flags));
        if (received < 0)
            return uint32_t(net::LastError());
        Scatter(b, data.data(), uint32_t(received));
        if (datagram)
        {
            TranslateInjectedSource(address);
            WriteAddress(address, from, fromLength);
        }
        bytes = uint32_t(received);
        return 0;
    }

    // WSARecvFrom / WSARecv: r3 caller, r4 socket, r5 WSABUF*, r6 count, r7 bytes received*, r8 flags*, then (from)
    // r9 from*, r10 fromlen*, stack +0x54 overlapped, +0x5C completion routine; (WSARecv) r9 overlapped, r10 routine.
    void Receive(PPCContext& ctx, bool datagram)
    {
        auto& mem = guest::g_memory;
        const uint32_t caller = ctx.r3.u32, handle = ctx.r4.u32, array = ctx.r5.u32, count = ctx.r6.u32;
        const uint32_t bytesPtr = ctx.r7.u32, flagsPtr = ctx.r8.u32;
        const uint32_t from = datagram ? ctx.r9.u32 : 0, fromLength = datagram ? ctx.r10.u32 : 0;
        const uint32_t overlapped = datagram ? mem.Read32(ctx.r1.u32 + 0x54) : ctx.r9.u32;
        const uint32_t routine = datagram ? mem.Read32(ctx.r1.u32 + 0x5C) : ctx.r10.u32;
        if (!WinsockStarted(caller))
            return Fail(ctx, kWsaNotInitialised);
        const HostSocketHandle host = HostSocket(handle);
        if (host == kNoHostSocket)
            return Fail(ctx, kWsaENotSock);
        Buffers b;
        if (!ReadBuffers(array, count, b) || flagsPtr == 0)
            return Fail(ctx, kWsaEFault);
        if (routine)
            Fatal("NetDll_WSARecv{}: a completion routine ({:08X}) is not implemented", datagram ? "From" : "", routine);
        const uint32_t flags = mem.Read32(flagsPtr);
        if (overlapped == 0 || Readable(host, 0))
        {
            uint32_t bytes = 0;
            const uint32_t error = ReceiveNow(host, b, flags, datagram, from, fromLength, bytes);
            if (error)
                return Fail(ctx, error);
            if (bytesPtr)
                mem.Write32(bytesPtr, bytes);
            mem.Write32(flagsPtr, 0);
            if (overlapped)
                CompleteIo(overlapped, 0, bytes, 0);
            ctx.r3.u64 = 0;
            return;
        }
        // Pending: a host thread waits for the socket and completes it.
        auto io = std::make_shared<PendingIo>();
        io->socket = handle;
        {
            std::lock_guard lock(g_ioMutex);
            if (g_pendingIo.count(overlapped))
                Fatal("NetDll_WSARecv{}: overlapped {:08X} is already in use", datagram ? "From" : "", overlapped);
            g_pendingIo[overlapped] = io;
        }
        mem.Write32(overlapped, kStatusPending);
        mem.Write32(overlapped + 4, 0);
        SetGuestEvent(mem.Read32(overlapped + 0x10), false);
        std::thread([=] {
            uint32_t error = kWsaOperationAborted, bytes = 0;
            while (!io->cancel)
            {
                if (HostSocket(handle) != host)
                    break; // closed: aborted
                if (!Readable(host, 20))
                    continue;
                error = ReceiveNow(host, b, flags, datagram, from, fromLength, bytes);
                if (error == uint32_t(net::kWouldBlock))
                {
                    error = kWsaOperationAborted;
                    continue;
                }
                break;
            }
            {
                std::lock_guard lock(g_ioMutex);
                g_pendingIo.erase(overlapped);
            }
            CompleteIo(overlapped, error, error ? 0 : bytes, 0);
        }).detach();
        SetLastError(ctx, kWsaIoPending);
        ctx.r3.u64 = kSocketError;
    }

    // WSASendTo / WSASend: r3 caller, r4 socket, r5 WSABUF*, r6 count, r7 bytes sent*, r8 flags, then (to) r9 to*,
    // r10 tolen, stack +0x54 overlapped, +0x5C routine; (WSASend) r9 overlapped, r10 routine. A send completes at once.
    void Send(PPCContext& ctx, bool datagram)
    {
        auto& mem = guest::g_memory;
        const uint32_t caller = ctx.r3.u32, handle = ctx.r4.u32, array = ctx.r5.u32, count = ctx.r6.u32;
        const uint32_t bytesPtr = ctx.r7.u32, flags = ctx.r8.u32;
        const uint32_t to = datagram ? ctx.r9.u32 : 0, toLength = datagram ? ctx.r10.u32 : 0;
        const uint32_t overlapped = datagram ? mem.Read32(ctx.r1.u32 + 0x54) : ctx.r9.u32;
        const uint32_t routine = datagram ? mem.Read32(ctx.r1.u32 + 0x5C) : ctx.r10.u32;
        if (!WinsockStarted(caller))
            return Fail(ctx, kWsaNotInitialised);
        const HostSocketHandle host = HostSocket(handle);
        if (host == kNoHostSocket)
            return Fail(ctx, kWsaENotSock);
        Buffers b;
        if (!ReadBuffers(array, count, b))
            return Fail(ctx, kWsaEFault);
        if (routine)
            Fatal("NetDll_WSASend{}: a completion routine ({:08X}) is not implemented", datagram ? "To" : "", routine);
        const std::vector<uint8_t> data = Gather(b);
        int sent;
        if (to == 0)
            sent = net::Send(host, data.data(), data.size(), int(flags));
        else
        {
            Endpoint address;
            if (!ReadAddress(to, toLength, address))
                return Fail(ctx, kWsaEFault);
            if (address.address == 0 || address.port == 0)
                return Fail(ctx, kWsaEAddrNotAvail);
            if ((address.address >> 28) == 0xE && !MulticastSend(handle))
                return Fail(ctx, kWsaEAddrNotAvail);
            int dashError = 0;
            if (SendThroughDash(handle, host, address, data.data(), data.size(), dashError))
            {
                if (dashError)
                    return Fail(ctx, uint32_t(dashError));
                sent = int(data.size()); // a peer association of the dashboard's XNet
            }
            else if (SendThroughLive(host, address, data.data(), data.size()))
                sent = int(data.size()); // a console of our Xbox LIVE server: relayed or direct (live/game.cpp)
            else
                sent = net::SendTo(host, data.data(), data.size(), int(flags), address.address, address.port);
        }
        if (sent < 0)
            return Fail(ctx, uint32_t(net::LastError()));
        if (bytesPtr)
            mem.Write32(bytesPtr, uint32_t(sent));
        if (overlapped)
            CompleteIo(overlapped, 0, uint32_t(sent), 0);
        ctx.r3.u64 = 0;
    }
}

GUEST_IMPORT(NetDll_WSARecvFrom)
{
    Receive(ctx, true);
}

GUEST_IMPORT(NetDll_WSARecv)
{
    Receive(ctx, false);
}

GUEST_IMPORT(NetDll_WSASendTo)
{
    Send(ctx, true);
}

GUEST_IMPORT(NetDll_WSASend)
{
    Send(ctx, false);
}

// BOOL NetDll_WSAGetOverlappedResult(XNCALLER_TYPE Caller, SOCKET s, LPWSAOVERLAPPED lpOverlapped, LPDWORD lpcbTransfer,
// BOOL fWait, LPDWORD lpdwFlags)
GUEST_IMPORT(NetDll_WSAGetOverlappedResult)
{
    auto& mem = guest::g_memory;
    const uint32_t overlapped = ctx.r5.u32, transfer = ctx.r6.u32, wait = ctx.r7.u32, flags = ctx.r8.u32;
    if (!WinsockStarted(ctx.r3.u32))
    {
        SetLastError(ctx, kWsaNotInitialised);
        ctx.r3.u64 = 0;
        return;
    }
    if (overlapped == 0 || transfer == 0 || flags == 0)
    {
        SetLastError(ctx, kWsaEFault);
        ctx.r3.u64 = 0;
        return;
    }
    while (mem.Read32(overlapped) == kStatusPending)
    {
        if (!wait)
        {
            SetLastError(ctx, kWsaIoIncomplete);
            ctx.r3.u64 = 0;
            return;
        }
        platform::SleepMs(1);
    }
    mem.Write32(transfer, mem.Read32(overlapped + 4));
    mem.Write32(flags, mem.Read32(overlapped + 0xC));
    const uint32_t error = mem.Read32(overlapped);
    if (error)
    {
        SetLastError(ctx, error);
        ctx.r3.u64 = 0;
        return;
    }
    ctx.r3.u64 = 1;
}

// INT NetDll_WSACancelOverlappedIO(XNCALLER_TYPE Caller, SOCKET s): the socket's pending operations end with
// WSA_OPERATION_ABORTED.
GUEST_IMPORT(NetDll_WSACancelOverlappedIO)
{
    if (!WinsockStarted(ctx.r3.u32))
        return Fail(ctx, kWsaNotInitialised);
    if (HostSocket(ctx.r4.u32) == kNoHostSocket)
        return Fail(ctx, kWsaENotSock);
    std::lock_guard lock(g_ioMutex);
    for (auto& [overlapped, io] : g_pendingIo)
        if (io->socket == ctx.r4.u32)
            io->cancel = true;
    ctx.r3.u64 = 0;
}

// WSAEVENT NetDll_WSACreateEvent(): a manual-reset event, not signalled (0 = WSA_INVALID_EVENT).
GUEST_IMPORT(NetDll_WSACreateEvent)
{
    const uint32_t object = kernel::CreateOwnedObject(kernel::kKEventSize);
    kernel::InitializeDispatcherHeader(object, 0, 0); // NotificationEvent
    ctx.r3.u64 = kernel::CreateHandle(object);
}

// BOOL NetDll_WSACloseEvent(WSAEVENT hEvent)
GUEST_IMPORT(NetDll_WSACloseEvent)
{
    if (!kernel::CloseHandle(ctx.r3.u32))
    {
        SetLastError(ctx, kWsaInvalidHandle);
        ctx.r3.u64 = 0;
        return;
    }
    ctx.r3.u64 = 1;
}

// BOOL NetDll_WSASetEvent(WSAEVENT hEvent) / NetDll_WSAResetEvent(WSAEVENT hEvent)
GUEST_IMPORT(NetDll_WSASetEvent)
{
    if (kernel::LookupHandle(ctx.r3.u32) == 0)
    {
        SetLastError(ctx, kWsaInvalidHandle);
        ctx.r3.u64 = 0;
        return;
    }
    SetGuestEvent(ctx.r3.u32, true);
    ctx.r3.u64 = 1;
}

GUEST_IMPORT(NetDll_WSAResetEvent)
{
    if (kernel::LookupHandle(ctx.r3.u32) == 0)
    {
        SetLastError(ctx, kWsaInvalidHandle);
        ctx.r3.u64 = 0;
        return;
    }
    SetGuestEvent(ctx.r3.u32, false);
    ctx.r3.u64 = 1;
}

// DWORD NetDll_WSAWaitForMultipleEvents(DWORD cEvents, const WSAEVENT* lphEvents, BOOL fWaitAll, DWORD dwTimeout,
// BOOL fAlertable): WSA_WAIT_EVENT_0 + index, WSA_WAIT_TIMEOUT (0x102), WSA_WAIT_IO_COMPLETION (0xC0) or
// WSA_WAIT_FAILED (0xFFFFFFFF); the kernel's wait (its NTSTATUS values are these numbers).
GUEST_IMPORT(NetDll_WSAWaitForMultipleEvents)
{
    auto& mem = guest::g_memory;
    const uint32_t count = ctx.r3.u32, events = ctx.r4.u32, all = ctx.r5.u32, timeout = ctx.r6.u32;
    const bool alertable = ctx.r7.u32 != 0;
    if (count == 0 || count > 64 || events == 0)
    {
        SetLastError(ctx, kWsaEInval);
        ctx.r3.u64 = 0xFFFFFFFF;
        return;
    }
    std::vector<uint32_t> objects;
    for (uint32_t i = 0; i < count; i++)
    {
        const uint32_t object = kernel::LookupHandle(mem.Read32(events + i * 4));
        if (object == 0)
        {
            SetLastError(ctx, kWsaInvalidHandle);
            ctx.r3.u64 = 0xFFFFFFFF;
            return;
        }
        objects.push_back(object);
    }
    uint32_t timeoutPtr = 0;
    if (timeout != 0xFFFFFFFF)
    {
        timeoutPtr = mem.SystemAlloc(8);
        mem.Write64(timeoutPtr, uint64_t(-int64_t(timeout) * 10000));
    }
    const uint32_t status = kernel::WaitForObjects(objects.data(), count, all != 0, timeoutPtr, alertable);
    if (timeoutPtr)
        mem.SystemFree(timeoutPtr);
    if (status == 0xC0)
        kernel::DeliverUserApcs(ctx);
    ctx.r3.u64 = status;
}

// ---- DNS (XNetDnsLookup), the XNET key calls and the XNP logon wrappers -------------------------------------------------

// INT NetDll_XNetDnsLookup(XNCALLER_TYPE Caller, const char* Host, WSAEVENT Event, XNDNS** Result)
// The XDK's XNDNS (40 bytes): INT iStatus, UINT cina, IN_ADDR aina[8]. The lookup is asynchronous: *Result is a new
// XNDNS at once with iStatus XNET_DNS_LOOKUP_PENDING (WSAEINPROGRESS); the host resolver (getaddrinfo, IPv4 only, up
// to 8 addresses) then fills cina / aina, sets iStatus to 0 (found) or WSAHOST_NOT_FOUND (11001) and signals Event
// (when given). The caller frees the structure with XNetDnsRelease. Returns 0, or WSAEINVAL for a missing host or
// result, WSAENOBUFS when the pool is exhausted.
namespace
{
    constexpr uint32_t kXndnsSize = 0x28, kXndnsMaxAddresses = 8;
    constexpr uint32_t kWsaEInProgress = 10036, kWsaHostNotFound = 11001, kWsaENoBufs = 10055;
    std::mutex g_dnsMutex;
    std::set<uint32_t> g_dnsLookups; // the live XNDNS structures (released ones are gone: a late answer is dropped)
}

GUEST_IMPORT(NetDll_XNetDnsLookup)
{
    auto& mem = guest::g_memory;
    const uint32_t hostPtr = ctx.r4.u32, event = ctx.r5.u32, resultPtr = ctx.r6.u32;
    if (hostPtr == 0 || resultPtr == 0)
    {
        ctx.r3.u64 = kWsaEInval;
        return;
    }
    std::string host;
    for (uint32_t i = 0; i < 256; i++)
    {
        const char c = char(mem.Read8(hostPtr + i));
        if (c == 0)
            break;
        host += c;
    }
    const uint32_t xndns = KernelPool().Allocate(kXndnsSize); // zero-filled
    if (xndns == 0)
    {
        ctx.r3.u64 = kWsaENoBufs;
        return;
    }
    mem.Write32(xndns, kWsaEInProgress);
    {
        std::lock_guard lock(g_dnsMutex);
        g_dnsLookups.insert(xndns);
    }
    mem.Write32(resultPtr, xndns);
    Log("XNetDnsLookup(\"{}\"): XNDNS {:08X}", host, xndns);
    std::thread([host, xndns, event] {
        std::vector<uint32_t> addresses; // host order
        std::vector<uint32_t> found;
        if (net::Resolve(host, found))
            for (const uint32_t address : found)
                if (addresses.size() < kXndnsMaxAddresses &&
                    std::find(addresses.begin(), addresses.end(), address) == addresses.end())
                    addresses.push_back(address);
        {
            std::lock_guard lock(g_dnsMutex);
            if (!g_dnsLookups.count(xndns))
                return; // released before the answer
            auto& mem = guest::g_memory;
            mem.Write32(xndns + 4, uint32_t(addresses.size()));
            for (size_t i = 0; i < addresses.size(); i++)
                mem.Write32(xndns + 8 + uint32_t(i) * 4, addresses[i]);
            mem.Write32(xndns, addresses.empty() ? kWsaHostNotFound : 0); // last: says the lookup is over
        }
        Log("XNetDnsLookup(\"{}\"): {} addresses", host, addresses.size());
        SetGuestEvent(event, true);
    }).detach();
    ctx.r3.u64 = 0;
}

// INT NetDll_XNetDnsRelease(XNCALLER_TYPE Caller, XNDNS* Dns): frees the structure (a lookup still running drops its
// answer). WSAEINVAL for a null or unknown one.
GUEST_IMPORT(NetDll_XNetDnsRelease)
{
    const uint32_t xndns = ctx.r4.u32;
    {
        std::lock_guard lock(g_dnsMutex);
        if (xndns == 0 || g_dnsLookups.erase(xndns) == 0)
        {
            ctx.r3.u64 = kWsaEInval;
            return;
        }
    }
    KernelPool().Free(xndns);
    ctx.r3.u64 = 0;
}

// DWORD XNetLogonGetTitleID(): the title ID the console reports to Xbox LIVE: the running title's.
GUEST_IMPORT(XNetLogonGetTitleID)
{
    ctx.r3.u64 = kernel::TitleId();
}

// INT NetDll_XNetReplaceKey(XNCALLER_TYPE Caller, const XNKID* Unregister, const XNKID* Replace): swaps a key-exchange
// key id for another one in XNet's key registry. Nothing here is keyed (the PC's sockets carry the traffic as it is),
// so there is nothing to replace: 0.
GUEST_IMPORT(NetDll_XNetReplaceKey)
{
    ctx.r3.u64 = 0;
}

// NetDll_XnpLogon*: the thin wrappers of XNet's logon queue (xnp), which XAM's logon machine owns. The runtime's
// Xbox LIVE logon is the ports' own LIVE (kernel::UserOnLive) and has no such queue, so they keep what a caller sets
// (flags and values per queue, the event) and answer 0. INFER: the argument roles (queue id first after the caller type);
// no code in TU46's own paths calls them (only xnet.lib's wrappers reach the imports).
namespace
{
    struct XnpQueue
    {
        uint32_t flags = 0, event = 0;
        uint32_t values[2] = {};
    };
    std::mutex g_xnpMutex;
    std::map<uint32_t, XnpQueue> g_xnpQueues;
}

GUEST_IMPORT(NetDll_XnpLogonGetStatus)
{
    ctx.r3.u64 = 0;
}

GUEST_IMPORT(NetDll_XnpLogonSetPState)
{
    ctx.r3.u64 = 0;
}

GUEST_IMPORT(NetDll_XnpLogonGetQFlags)
{
    std::lock_guard lock(g_xnpMutex);
    ctx.r3.u64 = g_xnpQueues[ctx.r4.u32].flags;
}

GUEST_IMPORT(NetDll_XnpLogonSetQFlags)
{
    std::lock_guard lock(g_xnpMutex);
    g_xnpQueues[ctx.r4.u32].flags = ctx.r5.u32;
    ctx.r3.u64 = 0;
}

GUEST_IMPORT(NetDll_XnpLogonGetQVals)
{
    std::lock_guard lock(g_xnpMutex);
    const XnpQueue& q = g_xnpQueues[ctx.r4.u32];
    ctx.r3.u64 = q.values[0];
}

GUEST_IMPORT(NetDll_XnpLogonSetQVals)
{
    std::lock_guard lock(g_xnpMutex);
    g_xnpQueues[ctx.r4.u32].values[0] = ctx.r5.u32;
    g_xnpQueues[ctx.r4.u32].values[1] = ctx.r6.u32;
    ctx.r3.u64 = 0;
}

GUEST_IMPORT(NetDll_XnpLogonSetQEvent)
{
    std::lock_guard lock(g_xnpMutex);
    g_xnpQueues[ctx.r4.u32].event = ctx.r5.u32;
    ctx.r3.u64 = 0;
}

GUEST_IMPORT(NetDll_XnpLogonClearQEvent)
{
    std::lock_guard lock(g_xnpMutex);
    g_xnpQueues[ctx.r4.u32].event = 0;
    ctx.r3.u64 = 0;
}

// Whether this PC has a network adapter that is up: the console's cable.
bool kernel::NetworkConnected()
{
    return Network().connected;
}

// INT XNetSetSystemLinkPort(XNCALLER_TYPE Caller, WORD Port): the UDP port of system link sessions. The port a title binds
// is used as it is here, so there is nothing to change.
GUEST_IMPORT(NetDll_XNetSetSystemLinkPort)
{
    ctx.r3.u64 = 0;
}
