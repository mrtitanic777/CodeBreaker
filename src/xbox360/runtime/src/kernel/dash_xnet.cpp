// The dashboard's XNet: see kernel/dash_xnet.h.

#include "kernel/dash_xnet.h"

#include "log.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <mutex>
#include <set>
#include <type_traits>

namespace kernel::dashxnet
{
    namespace
    {
        struct Api
        {
            int (*titleXnAddr)(uint8_t*) = nullptr;
            int (*registerKey)(const uint8_t*, const uint8_t*) = nullptr;
            int (*unregisterKey)(const uint8_t*) = nullptr;
            int (*xnAddrToInAddr)(const uint8_t*, const uint8_t*, uint32_t*) = nullptr;
            int (*inAddrToXnAddr)(uint32_t, uint8_t*, uint8_t*) = nullptr;
            int (*connect)(uint32_t) = nullptr;
            int (*getConnectStatus)(uint32_t) = nullptr;
            int (*unregisterInAddr)(uint32_t) = nullptr;
            int (*bind)(uint16_t, int) = nullptr;
            void (*unbind)(uint16_t) = nullptr;
            int (*sendTo)(uint32_t, uint16_t, uint16_t, const uint8_t*, size_t, int) = nullptr;
            int (*receive)(uint16_t, uint32_t*, uint16_t*, uint8_t*, size_t, size_t*) = nullptr;
            int (*qosListen)(const uint8_t*, const uint8_t*, size_t, uint32_t, uint32_t) = nullptr;
            uint32_t (*qosLookup)(uint32_t, const uint8_t*, const uint8_t*, const uint8_t*, uint32_t, uint32_t) = nullptr;
            int (*qosResults)(uint32_t, QosInfo*, uint32_t, uint32_t*) = nullptr;
            void (*qosRelease)(uint32_t) = nullptr;
            bool complete = false;
        };

        const Api& Exports()
        {
            static const Api api = [] {
                Api a;
                if (!logging::InHostProcess())
                    return a;
                const HMODULE self = GetModuleHandleW(nullptr);
                auto get = [&](auto& fn, const char* name) {
                    fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(self, name));
                    return fn != nullptr;
                };
                a.complete = get(a.titleXnAddr, "NativeDashXNetTitleXnAddr") & get(a.registerKey, "NativeDashXNetRegisterKey") &
                             get(a.unregisterKey, "NativeDashXNetUnregisterKey") &
                             get(a.xnAddrToInAddr, "NativeDashXNetXnAddrToInAddr") &
                             get(a.inAddrToXnAddr, "NativeDashXNetInAddrToXnAddr") & get(a.connect, "NativeDashXNetConnect") &
                             get(a.getConnectStatus, "NativeDashXNetGetConnectStatus") &
                             get(a.unregisterInAddr, "NativeDashXNetUnregisterInAddr") & get(a.bind, "NativeDashXNetBind") &
                             get(a.unbind, "NativeDashXNetUnbind") & get(a.sendTo, "NativeDashXNetSendTo") &
                             get(a.receive, "NativeDashXNetReceive") & get(a.qosListen, "NativeDashXNetQosListen") &
                             get(a.qosLookup, "NativeDashXNetQosLookup") & get(a.qosResults, "NativeDashXNetQosResults") &
                             get(a.qosRelease, "NativeDashXNetQosRelease");
                if (a.complete)
                    Log("XNet: the dashboard's peer associations and QoS are in use for online sessions");
                return a;
            }();
            return api;
        }

        std::mutex g_mutex;
        std::set<uint32_t> g_associations;   // the IN_ADDRs handed out
    }

    bool Available()
    {
        uint8_t x[0x24];
        return Exports().complete && Exports().titleXnAddr(x) != 0;
    }

    bool TitleXnAddr(uint8_t* out) { return Exports().complete && Exports().titleXnAddr(out) != 0; }
    int RegisterKey(const uint8_t* kid, const uint8_t* key) { return Exports().registerKey(kid, key); }
    int UnregisterKey(const uint8_t* kid) { return Exports().unregisterKey(kid); }

    int XnAddrToInAddr(const uint8_t* xnaddr, const uint8_t* kid, uint32_t& ina)
    {
        const int r = Exports().xnAddrToInAddr(xnaddr, kid, &ina);
        if (r == 0)
        {
            std::lock_guard lock(g_mutex);
            g_associations.insert(ina);
        }
        return r;
    }

    bool InAddrToXnAddr(uint32_t ina, uint8_t* xnaddr, uint8_t* kid)
    {
        return Exports().complete && Exports().inAddrToXnAddr(ina, xnaddr, kid) == 0;
    }

    int Connect(uint32_t ina) { return Exports().connect(ina); }
    uint32_t GetConnectStatus(uint32_t ina) { return uint32_t(Exports().getConnectStatus(ina)); }

    int UnregisterInAddr(uint32_t ina)
    {
        {
            std::lock_guard lock(g_mutex);
            g_associations.erase(ina);
        }
        return Exports().unregisterInAddr(ina);
    }

    bool IsAssociation(uint32_t ina)
    {
        if (!Exports().complete || ina >= 0x01000000)
            return false;
        std::lock_guard lock(g_mutex);
        return g_associations.count(ina) != 0;
    }

    bool Bind(uint16_t port, bool vdp) { return Exports().complete && Exports().bind(port, vdp) != 0; }
    void Unbind(uint16_t port)
    {
        if (Exports().complete)
            Exports().unbind(port);
    }

    int SendTo(uint32_t ina, uint16_t sourcePort, uint16_t port, const uint8_t* data, size_t size, bool vdp)
    {
        return Exports().sendTo(ina, sourcePort, port, data, size, vdp);
    }

    bool Receive(uint16_t port, Datagram& out)
    {
        if (!Exports().complete)
            return false;
        uint8_t buffer[0x10000];
        size_t size = 0;
        if (!Exports().receive(port, &out.ina, &out.sourcePort, buffer, sizeof(buffer), &size))
            return false;
        {
            std::lock_guard lock(g_mutex);
            g_associations.insert(out.ina);   // a peer that connected to us
        }
        out.data.assign(buffer, buffer + std::min(size, sizeof(buffer)));
        return true;
    }

    int QosListen(const uint8_t* kid, const uint8_t* data, size_t size, uint32_t bitsPerSec, uint32_t flags)
    {
        return Exports().qosListen(kid, data, size, bitsPerSec, flags);
    }

    uint32_t QosLookup(uint32_t count, const uint8_t* xnaddrs, const uint8_t* kids, const uint8_t* keys, uint32_t probes,
                       uint32_t bitsPerSec)
    {
        return Exports().qosLookup(count, xnaddrs, kids, keys, probes, bitsPerSec);
    }

    bool QosResults(uint32_t handle, std::vector<QosInfo>& out, uint32_t& pending)
    {
        out.resize(64);
        const int n = Exports().qosResults(handle, out.data(), uint32_t(out.size()), &pending);
        if (n < 0)
            return false;
        if (size_t(n) > out.size())
        {
            out.resize(size_t(n));
            Exports().qosResults(handle, out.data(), uint32_t(out.size()), &pending);
        }
        out.resize(size_t(n));
        return true;
    }

    void QosRelease(uint32_t handle) { Exports().qosRelease(handle); }
}
