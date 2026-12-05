// platform.h's network on Windows: Winsock and the IP helper.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <windows.h>

#include "platform/platform.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")

namespace platform::net
{
    namespace
    {
        void Start()
        {
            static std::once_flag once;
            std::call_once(once, [] {
                WSADATA data;
                if (::WSAStartup(MAKEWORD(2, 2), &data) != 0)
                    std::abort();
            });
        }

        SOCKET S(Socket s) { return SOCKET(s); }

        sockaddr_in Make(uint32_t address, uint16_t port)
        {
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_addr.s_addr = htonl(address);
            a.sin_port = htons(port);
            return a;
        }

        void Take(const sockaddr_in& a, uint32_t* address, uint16_t* port)
        {
            if (address)
                *address = ntohl(a.sin_addr.s_addr);
            if (port)
                *port = ntohs(a.sin_port);
        }

        std::string Narrow(const wchar_t* text)
        {
            const int size = ::WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
            std::string result(size > 0 ? size - 1 : 0, '\0');
            if (size > 1)
                ::WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr);
            return result;
        }

        uint32_t Ipv4(const SOCKET_ADDRESS& a)
        {
            return ntohl(reinterpret_cast<const sockaddr_in*>(a.lpSockaddr)->sin_addr.s_addr);
        }
    }

    bool PrimaryAdapter(Adapter& out)
    {
        constexpr ULONG kFlags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST;
        ULONG size = 16384;
        std::vector<uint8_t> buffer(size);
        ULONG result = ::GetAdaptersAddresses(AF_INET, kFlags, nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()),
                                              &size);
        if (result == ERROR_BUFFER_OVERFLOW)
        {
            buffer.resize(size);
            result = ::GetAdaptersAddresses(AF_INET, kFlags, nullptr,
                                            reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
        }
        if (result != NO_ERROR)
            return false;
        sockaddr_in publicAddress = Make(0x01010101, 0);
        DWORD routeIndex = 0;
        const bool routed = ::GetBestInterfaceEx(reinterpret_cast<sockaddr*>(&publicAddress), &routeIndex) == NO_ERROR;
        for (auto* adapter = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter; adapter = adapter->Next)
        {
            if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK ||
                adapter->FirstGatewayAddress == nullptr || (routed && adapter->IfIndex != routeIndex))
                continue;
            for (auto* unicast = adapter->FirstUnicastAddress; unicast; unicast = unicast->Next)
                if (unicast->Address.lpSockaddr->sa_family == AF_INET)
                {
                    out = {};
                    out.address = Ipv4(unicast->Address);
                    out.dhcp = (adapter->Flags & IP_ADAPTER_DHCP_ENABLED) != 0;
                    out.hasDns = adapter->FirstDnsServerAddress != nullptr;
                    ULONG mask = 0;
                    ::ConvertLengthToIpv4Mask(unicast->OnLinkPrefixLength, &mask);
                    out.mask = ntohl(mask);
                    size_t count = 0;
                    for (auto* gateway = adapter->FirstGatewayAddress; gateway && count < 4; gateway = gateway->Next)
                        if (gateway->Address.lpSockaddr->sa_family == AF_INET)
                            out.gateways[count++] = Ipv4(gateway->Address);
                    count = 0;
                    for (auto* dns = adapter->FirstDnsServerAddress; dns && count < 4; dns = dns->Next)
                        if (dns->Address.lpSockaddr->sa_family == AF_INET)
                            out.dnsServers[count++] = Ipv4(dns->Address);
                    out.name = Narrow(adapter->FriendlyName);
                    return true;
                }
        }
        return false;
    }

    bool Resolve(const std::string& host, std::vector<uint32_t>& addresses)
    {
        Start();
        addresses.clear();
        addrinfo hints{};
        hints.ai_family = AF_INET;
        addrinfo* found = nullptr;
        if (::getaddrinfo(host.c_str(), nullptr, &hints, &found) != 0)
            return false;
        for (addrinfo* a = found; a; a = a->ai_next)
            if (a->ai_family == AF_INET)
                addresses.push_back(ntohl(reinterpret_cast<const sockaddr_in*>(a->ai_addr)->sin_addr.s_addr));
        ::freeaddrinfo(found);
        return !addresses.empty();
    }

    int LastError() { return ::WSAGetLastError(); }

    Socket OpenTcp()
    {
        Start();
        const SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        return s == INVALID_SOCKET ? kNoSocket : Socket(s);
    }

    Socket OpenUdp()
    {
        Start();
        const SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        return s == INVALID_SOCKET ? kNoSocket : Socket(s);
    }

    void Close(Socket s)
    {
        if (s != kNoSocket)
            ::closesocket(S(s));
    }

    bool Bind(Socket s, uint32_t address, uint16_t port)
    {
        const sockaddr_in a = Make(address, port);
        return ::bind(S(s), reinterpret_cast<const sockaddr*>(&a), sizeof(a)) == 0;
    }

    bool Connect(Socket s, uint32_t address, uint16_t port)
    {
        const sockaddr_in a = Make(address, port);
        return ::connect(S(s), reinterpret_cast<const sockaddr*>(&a), sizeof(a)) == 0;
    }

    bool Listen(Socket s, int backlog) { return ::listen(S(s), backlog) == 0; }

    Socket Accept(Socket s, uint32_t* address, uint16_t* port)
    {
        sockaddr_in a{};
        int size = sizeof(a);
        const SOCKET accepted = ::accept(S(s), reinterpret_cast<sockaddr*>(&a), &size);
        if (accepted == INVALID_SOCKET)
            return kNoSocket;
        Take(a, address, port);
        return Socket(accepted);
    }

    bool Shutdown(Socket s, int how) { return ::shutdown(S(s), how) == 0; }

    int Send(Socket s, const void* data, size_t size, int flags)
    {
        return ::send(S(s), static_cast<const char*>(data), int(size), flags);
    }

    int Receive(Socket s, void* data, size_t size, int flags)
    {
        return ::recv(S(s), static_cast<char*>(data), int(size), flags);
    }

    int SendTo(Socket s, const void* data, size_t size, int flags, uint32_t address, uint16_t port)
    {
        const sockaddr_in a = Make(address, port);
        return ::sendto(S(s), static_cast<const char*>(data), int(size), flags, reinterpret_cast<const sockaddr*>(&a),
                        sizeof(a));
    }

    int ReceiveFrom(Socket s, void* data, size_t size, int flags, uint32_t* address, uint16_t* port)
    {
        sockaddr_in a{};
        int length = sizeof(a);
        const int received = ::recvfrom(S(s), static_cast<char*>(data), int(size), flags, reinterpret_cast<sockaddr*>(&a),
                                        &length);
        if (received >= 0)
            Take(a, address, port);
        return received;
    }

    bool SetOption(Socket s, int level, int option, uint32_t value)
    {
        const DWORD v = value;
        return ::setsockopt(S(s), level, option, reinterpret_cast<const char*>(&v), sizeof(v)) == 0;
    }

    bool GetOption(Socket s, int level, int option, uint32_t& value)
    {
        DWORD v = 0;
        int size = sizeof(v);
        if (::getsockopt(S(s), level, option, reinterpret_cast<char*>(&v), &size) != 0)
            return false;
        value = v;
        return true;
    }

    bool SetLinger(Socket s, bool on, uint16_t seconds)
    {
        const linger l = { u_short(on ? 1 : 0), seconds };
        return ::setsockopt(S(s), SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&l), sizeof(l)) == 0;
    }

    bool SetBlocking(Socket s, bool blocking)
    {
        u_long nonBlocking = blocking ? 0 : 1;
        return ::ioctlsocket(S(s), FIONBIO, &nonBlocking) == 0;
    }

    bool Pending(Socket s, uint32_t& bytes)
    {
        u_long value = 0;
        if (::ioctlsocket(S(s), FIONREAD, &value) != 0)
            return false;
        bytes = uint32_t(value);
        return true;
    }

    bool LocalAddress(Socket s, uint32_t& address, uint16_t& port)
    {
        sockaddr_in a{};
        int size = sizeof(a);
        if (::getsockname(S(s), reinterpret_cast<sockaddr*>(&a), &size) != 0)
            return false;
        Take(a, &address, &port);
        return true;
    }

    bool PeerAddress(Socket s, uint32_t& address, uint16_t& port)
    {
        sockaddr_in a{};
        int size = sizeof(a);
        if (::getpeername(S(s), reinterpret_cast<sockaddr*>(&a), &size) != 0)
            return false;
        Take(a, &address, &port);
        return true;
    }

    int Select(std::vector<Socket>* read, std::vector<Socket>* write, std::vector<Socket>* error, int64_t timeoutUs)
    {
        fd_set sets[3];
        std::vector<Socket>* lists[3] = { read, write, error };
        for (int i = 0; i < 3; i++)
        {
            FD_ZERO(&sets[i]);
            if (lists[i])
                for (Socket s : *lists[i])
                    FD_SET(S(s), &sets[i]);
        }
        timeval timeout{};
        if (timeoutUs >= 0)
            timeout = { long(timeoutUs / 1000000), long(timeoutUs % 1000000) };
        const int ready = ::select(0, read ? &sets[0] : nullptr, write ? &sets[1] : nullptr, error ? &sets[2] : nullptr,
                                   timeoutUs >= 0 ? &timeout : nullptr);
        if (ready == SOCKET_ERROR)
            return -1;
        for (int i = 0; i < 3; i++)
            if (lists[i])
                std::erase_if(*lists[i], [&](Socket s) { return !FD_ISSET(S(s), &sets[i]); });
        return ready;
    }

    bool Readable(Socket s, int timeoutMs)
    {
        std::vector<Socket> read{ s };
        return Select(&read, nullptr, nullptr, int64_t(timeoutMs) * 1000) == 1;
    }

    bool Ping(uint32_t address, const void* data, size_t size, int timeoutMs)
    {
        const HANDLE icmp = ::IcmpCreateFile();
        if (icmp == INVALID_HANDLE_VALUE)
            return false;
        std::vector<uint8_t> reply(sizeof(ICMP_ECHO_REPLY) + size + 8);
        const DWORD answers = ::IcmpSendEcho(icmp, htonl(address), const_cast<void*>(data), WORD(size), nullptr,
                                             reply.data(), DWORD(reply.size()), DWORD(timeoutMs));
        ::IcmpCloseHandle(icmp);
        return answers != 0;
    }
}
