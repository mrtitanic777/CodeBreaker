// Write tracking for a copy of guest physical memory kept elsewhere (memory.h; the GPU's copy in video memory).
#include "memory.h"

#include "log.h"

#include "platform/platform.h"

#include <algorithm>
#include <atomic>
#include <mutex>

namespace guest
{
    namespace
    {
        constexpr uint32_t kTrackPageShift = 12, kTrackPages = kPhysicalSize >> kTrackPageShift, kTrackWords = kTrackPages / 64;
        std::atomic<bool> g_tracking{ false };
        std::atomic<uint64_t> g_stale[kTrackWords];
        std::atomic<uint64_t> g_watched[kTrackWords];
        // Counts a page's changes between watched and stale, both ways (WatchedVersion).
        std::atomic<uint32_t> g_changes[kTrackPages];
        // Orders watching and unwatching (the protection and both bits change together). Held only around
        // the protection change and the bits, never while touching guest memory, so no fault arrives while it is held.
        std::mutex g_trackLock;

        uint64_t Mask(uint32_t bit, uint32_t n) { return (n == 64 ? ~0ull : ((1ull << n) - 1)) << bit; }

        bool Bit(const std::atomic<uint64_t>* bits, uint32_t page)
        {
            return (bits[page / 64].load(std::memory_order_acquire) >> (page % 64)) & 1;
        }

        void SetBits(std::atomic<uint64_t>* bits, uint32_t page, uint32_t count, bool set)
        {
            for (const uint32_t end = page + count; page < end;)
            {
                const uint32_t bit = page % 64, n = std::min(64 - bit, end - page);
                if (set)
                    bits[page / 64].fetch_or(Mask(bit, n), std::memory_order_acq_rel);
                else
                    bits[page / 64].fetch_and(~Mask(bit, n), std::memory_order_acq_rel);
                page += n;
            }
        }

        void CountChange(uint32_t page, uint32_t count)
        {
            for (uint32_t p = page; p < page + count; p++)
                g_changes[p].fetch_add(1, std::memory_order_acq_rel);
        }

        // The pages in every window. Each window's view maps physical 0 at the window's base (the 4 KiB window's
        // offset is applied by Translate, not by its view).
        void ProtectPages(uint32_t page, uint32_t count, platform::Protection protection)
        {
            for (uint32_t window : { kPhysicalWindow64k, kPhysicalWindow16m, kPhysicalWindow4k })
            {
                if (!platform::Protect(g_memory.base + window + (uint64_t(page) << kTrackPageShift), size_t(count) << kTrackPageShift,
                                       protection))
                    Fatal("Write tracking: protecting physical pages {:X}+{:X} failed ({})", page, count, platform::LastError());
            }
        }

        // The watched pages of [page, page + count) become stale and writable (the lock held).
        void Unwatch(uint32_t page, uint32_t count)
        {
            for (uint32_t p = page, end = page + count; p < end;)
            {
                if (!Bit(g_watched, p))
                {
                    p++;
                    continue;
                }
                uint32_t run = 1;
                while (p + run < end && Bit(g_watched, p + run))
                    run++;
                CountChange(p, run); // before the write it lets through
                ProtectPages(p, run, platform::Protection::kReadWrite);
                SetBits(g_watched, p, run, false);
                SetBits(g_stale, p, run, true);
                p += run;
            }
        }

        bool PhysicalPageOf(const void* host, uint32_t& page)
        {
            const auto* p = static_cast<const uint8_t*>(host);
            if (p < g_memory.base)
                return false;
            const uint64_t offset = uint64_t(p - g_memory.base);
            if (offset < kPhysicalWindow64k)
                return false;
            const uint64_t window = offset >= kPhysicalWindow4k ? kPhysicalWindow4k
                                  : offset >= kPhysicalWindow16m ? kPhysicalWindow16m : kPhysicalWindow64k;
            if (offset - window >= kPhysicalSize)
                return false;
            page = uint32_t((offset - window) >> kTrackPageShift);
            return true;
        }

        // The CPU's first write to a watched page, on any thread: lift the watch and retry the instruction (an atomic
        // one included). A write fault on a page that is writable by now (another thread lifted it first) retries too.
        platform::FaultAction WriteTrackingHandler(platform::Fault& fault)
        {
            if (fault.kind != platform::FaultKind::kAccessViolation || !fault.write)
                return platform::FaultAction::kPass;
            uint32_t page;
            if (!PhysicalPageOf(fault.address, page))
                return platform::FaultAction::kPass;
            // The lock is held for the look at the page too: the command processor may watch it again the moment it is
            // released, and a page read-only for that reason is not a fault of the title's.
            std::lock_guard lock(g_trackLock);
            if (Bit(g_watched, page))
            {
                Unwatch(page, 1);
                return platform::FaultAction::kContinue;
            }
            bool committed = false;
            platform::Protection protection = platform::Protection::kNoAccess;
            if (platform::QueryPage(fault.address, committed, protection) && committed &&
                protection == platform::Protection::kReadWrite)
                return platform::FaultAction::kContinue;
            return platform::FaultAction::kPass;
        }

        void PageRange(uint32_t physical, uint32_t size, uint32_t& first, uint32_t& count)
        {
            physical &= kPhysicalSize - 1;
            const uint64_t end = std::min<uint64_t>(uint64_t(physical) + size, kPhysicalSize);
            first = physical >> kTrackPageShift;
            count = uint32_t(((end + (1u << kTrackPageShift) - 1) >> kTrackPageShift) - first);
        }
    }

    void EnableWriteTracking()
    {
        if (g_tracking.exchange(true))
            return;
        SetBits(g_stale, 0, kTrackPages, true);
        // First in line: ahead of the guest fault handler, which treats any other fault in guest memory as fatal.
        platform::AddFaultHandler(WriteTrackingHandler, true);
    }

    bool WriteTracking() { return g_tracking.load(std::memory_order_relaxed); }

    void MarkPhysicalStale(uint32_t physical, uint32_t size)
    {
        if (!WriteTracking() || size == 0)
            return;
        uint32_t first, count;
        PageRange(physical, size, first, count);
        CountChange(first, count);
        SetBits(g_stale, first, count, true);
    }

    bool WatchedVersion(uint32_t physical, uint32_t size, uint64_t& version)
    {
        if (!WriteTracking() || size == 0)
            return false;
        uint32_t first, count;
        PageRange(physical, size, first, count);
        for (uint32_t p = first, end = first + count; p < end;)
        {
            const uint32_t bit = p % 64, n = std::min(64 - bit, end - p);
            const uint64_t mask = Mask(bit, n);
            if ((g_watched[p / 64].load(std::memory_order_acquire) & mask) != mask ||
                (g_stale[p / 64].load(std::memory_order_acquire) & mask) != 0)
                return false;
            p += n;
        }
        // The counts only grow, so equal sums are equal counts. A page written since the look at its bit has been
        // counted, and counts again before it is next seen as watched.
        version = 0;
        for (uint32_t p = first; p < first + count; p++)
            version += g_changes[p].load(std::memory_order_acquire);
        return true;
    }

    void WatchStalePages(uint32_t physical, uint32_t size, std::vector<std::pair<uint32_t, uint32_t>>& runs)
    {
        if (!WriteTracking() || size == 0)
            return;
        uint32_t first, count;
        PageRange(physical, size, first, count);
        // Without the lock first: most ranges have no stale page.
        bool any = false;
        for (uint32_t p = first, end = first + count; p < end && !any;)
        {
            const uint32_t bit = p % 64, n = std::min(64 - bit, end - p);
            any = (g_stale[p / 64].load(std::memory_order_acquire) & Mask(bit, n)) != 0;
            p += n;
        }
        if (!any)
            return;
        std::lock_guard lock(g_trackLock);
        for (uint32_t p = first, end = first + count; p < end;)
        {
            if (!Bit(g_stale, p))
            {
                p++;
                continue;
            }
            uint32_t run = 1;
            while (p + run < end && Bit(g_stale, p + run))
                run++;
            // Protected before the stale bit is cleared and the copy recorded: a write from now on faults (stale
            // again), and one before it reaches the copy, which runs on the GPU later.
            ProtectPages(p, run, platform::Protection::kReadOnly);
            CountChange(p, run);
            SetBits(g_watched, p, run, true);
            SetBits(g_stale, p, run, false);
            runs.emplace_back(p, run);
            p += run;
        }
    }

    void PrepareHostWrite(uint32_t address, uint32_t size)
    {
        if (!WriteTracking() || size == 0 || !IsPhysicalWindow(address))
            return;
        uint32_t first, count;
        PageRange(WindowToPhysical(address), size, first, count);
        std::lock_guard lock(g_trackLock);
        Unwatch(first, count);
    }
}
