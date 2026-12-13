#pragma once

// The dashboard's XNet (Native Dashboard's NativeDashXNet* exports, its versions/17559/live/xnet_peer.h): when this title
// runs inside Native Dashboard (logging::InHostProcess) and the dashboard's console is on Xbox LIVE, XNet's online
// sessions (XNKID kind 0x80) use the console's own peer associations and QoS through its security gateway, as XAM
// does, so the title reaches real consoles' sessions. Otherwise Available() is false and kernel/xam_net.cpp keeps
// its own model.
//
// An association's IN_ADDR is the dashboard's number for it (host order, below 0x01000000: 0.x.y.z, an address no
// network uses); ports are host order.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kernel::dashxnet
{
    bool Available();                       // the exports are there and the console is on Xbox LIVE
    bool TitleXnAddr(uint8_t* out);         // 0x24 bytes
    int RegisterKey(const uint8_t* kid, const uint8_t* key);
    int UnregisterKey(const uint8_t* kid);
    int XnAddrToInAddr(const uint8_t* xnaddr, const uint8_t* kid, uint32_t& ina);
    bool InAddrToXnAddr(uint32_t ina, uint8_t* xnaddr, uint8_t* kid);
    int Connect(uint32_t ina);
    uint32_t GetConnectStatus(uint32_t ina);
    int UnregisterInAddr(uint32_t ina);
    bool IsAssociation(uint32_t ina);       // an IN_ADDR the dashboard gave out
    bool Bind(uint16_t port, bool vdp);
    void Unbind(uint16_t port);
    int SendTo(uint32_t ina, uint16_t sourcePort, uint16_t port, const uint8_t* data, size_t size, bool vdp);
    struct Datagram
    {
        uint32_t ina = 0;
        uint16_t sourcePort = 0;
        std::vector<uint8_t> data;
    };
    bool Receive(uint16_t port, Datagram& out);

    // QoS (XNQOSINFO with its data).
    struct QosInfo
    {
        uint8_t flags;
        uint16_t probesXmit, probesRecv, rttMin, rttMed;
        uint32_t upBitsPerSec, downBitsPerSec;
        uint16_t dataSize;
        uint8_t data[256];
    };
    int QosListen(const uint8_t* kid, const uint8_t* data, size_t size, uint32_t bitsPerSec, uint32_t flags);
    uint32_t QosLookup(uint32_t count, const uint8_t* xnaddrs, const uint8_t* kids, const uint8_t* keys, uint32_t probes,
                       uint32_t bitsPerSec);
    // The entries and the pending count; false when the dashboard has no such lookup.
    bool QosResults(uint32_t handle, std::vector<QosInfo>& out, uint32_t& pending);
    void QosRelease(uint32_t handle);
}
