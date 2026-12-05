#include "audio/mmio_trap.h"

#include "log.h"
#include "memory.h"

#include "platform/platform.h"

#include <array>
#include <cstring>
#include <mutex>
#include <vector>

namespace audio
{
    namespace
    {
        constexpr uint32_t kPageSize = 0x1000;

        struct Trap
        {
            uint32_t guestPage = 0;
            uint8_t* host = nullptr;
            MmioWriteHandler handler = nullptr;
            std::array<uint8_t, kPageSize> shadow{}; // page contents after the last dispatched write
            std::recursive_mutex mutex;
        };

        std::vector<Trap*> g_traps;

        struct Pending
        {
            Trap* trap = nullptr;
            uint32_t faultOffset = 0;
        };
        thread_local Pending t_pending;

        void Protect(Trap& trap, platform::Protection protection)
        {
            if (!platform::Protect(trap.host, kPageSize, protection))
                Fatal("MMIO trap: protecting {:08X} failed ({})", trap.guestPage, platform::LastError());
        }

        // Reports the word at the fault (even when its value did not change: writing the same kick bits again is a
        // new kick) and every other changed word, in address order. Called with the page writable and the lock held.
        void Dispatch(Trap& trap, uint32_t faultOffset)
        {
            const uint32_t faultWord = faultOffset & ~3u;
            std::vector<uint32_t> written;
            for (uint32_t offset = 0; offset < kPageSize; offset += 4)
                if (offset == faultWord || std::memcmp(trap.host + offset, trap.shadow.data() + offset, 4) != 0)
                    written.push_back(offset);
            for (uint32_t offset : written)
            {
                uint32_t raw;
                std::memcpy(&raw, trap.host + offset, 4);
                trap.handler(trap.guestPage + offset, __builtin_bswap32(raw));
            }
            // Handlers may have rewritten registers.
            std::memcpy(trap.shadow.data(), trap.host, kPageSize);
        }

        Trap* FindTrap(uintptr_t hostAddress)
        {
            for (Trap* trap : g_traps)
                if (hostAddress >= uintptr_t(trap->host) && hostAddress < uintptr_t(trap->host) + kPageSize)
                    return trap;
            return nullptr;
        }

        // A store to a trapped page: the page is opened, the store runs as one single step, then the handler sees the word and
        // the page closes again.
        platform::FaultAction TrapHandler(platform::Fault& fault)
        {
            if (fault.kind == platform::FaultKind::kAccessViolation && fault.write)
            {
                Trap* trap = FindTrap(uintptr_t(fault.address));
                if (!trap)
                    return platform::FaultAction::kPass;
                if (t_pending.trap)
                    Fatal("MMIO trap: nested store to {:08X} while one is pending", trap->guestPage);
                trap->mutex.lock(); // released after the single step
                Protect(*trap, platform::Protection::kReadWrite);
                t_pending.trap = trap;
                t_pending.faultOffset = uint32_t(uintptr_t(fault.address) - uintptr_t(trap->host));
                fault.singleStep = true;
                return platform::FaultAction::kContinue;
            }
            if (fault.kind == platform::FaultKind::kSingleStep && t_pending.trap)
            {
                Trap& trap = *t_pending.trap;
                const uint32_t faultOffset = t_pending.faultOffset;
                t_pending.trap = nullptr;
                fault.singleStep = false;
                Dispatch(trap, faultOffset);
                Protect(trap, platform::Protection::kReadOnly);
                trap.mutex.unlock();
                return platform::FaultAction::kContinue;
            }
            return platform::FaultAction::kPass;
        }
    }

    void InstallMmioWriteTrap(uint32_t guestPage, MmioWriteHandler handler)
    {
        static const bool installed = [] { platform::AddFaultHandler(TrapHandler, true); return true; }();
        (void)installed;
        auto* trap = new Trap;
        trap->guestPage = guestPage;
        trap->host = guest::g_memory.Translate(guestPage);
        trap->handler = handler;
        std::memcpy(trap->shadow.data(), trap->host, kPageSize);
        Protect(*trap, platform::Protection::kReadOnly);
        g_traps.push_back(trap);
    }

    void WriteMmio(uint32_t guestAddress, uint32_t value)
    {
        Trap* trap = FindTrap(uintptr_t(guest::g_memory.Translate(guestAddress)));
        if (!trap)
        {
            guest::g_memory.Write32(guestAddress, value);
            return;
        }
        std::lock_guard lock(trap->mutex);
        bool committed = false;
        platform::Protection old = platform::Protection::kReadWrite;
        platform::QueryPage(trap->host, committed, old);
        platform::Protect(trap->host, kPageSize, platform::Protection::kReadWrite);
        guest::g_memory.Write32(guestAddress, value);
        std::memcpy(trap->shadow.data() + (guestAddress - trap->guestPage), trap->host + (guestAddress - trap->guestPage), 4);
        if (old != platform::Protection::kReadWrite)
            platform::Protect(trap->host, kPageSize, old);
    }
}
