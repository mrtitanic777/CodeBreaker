#include "formats/xbox/nand360/pico.hpp"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <format>
#include <mutex>
#include <thread>

namespace cb::formats::xbox::nand360 {

namespace {

using namespace std::chrono_literals;

constexpr std::uint32_t kEmmcSectors = 98304;       // the 48 MB the console's data occupies
constexpr std::size_t kStreamGroup = 8;             // pages per group of a streamed write
constexpr auto kReplyTimeout = 5000ms;

struct Wire {
    std::mutex m;
    std::condition_variable cv;
    std::deque<std::uint8_t> q[2];
    bool closed[2] = {false, false};
};

class PipeEnd final : public Transport {
public:
    PipeEnd(std::shared_ptr<Wire> w, int me) : w_(std::move(w)), me_(me) {}
    ~PipeEnd() override { close(); }
    void write(ByteView data) override {
        std::lock_guard lock(w_->m);
        if (w_->closed[1 - me_] || w_->closed[me_]) throw PicoError("the wire is closed");
        w_->q[1 - me_].insert(w_->q[1 - me_].end(), data.begin(), data.end());
        w_->cv.notify_all();
    }
    bool read(ByteSpan out, std::chrono::milliseconds timeout) override {
        std::unique_lock lock(w_->m);
        auto& q = w_->q[me_];
        const bool ready = w_->cv.wait_for(lock, timeout, [&] { return q.size() >= out.size() || w_->closed[1 - me_] || w_->closed[me_]; });
        if (q.size() >= out.size()) {
            std::copy_n(q.begin(), out.size(), out.begin());
            q.erase(q.begin(), q.begin() + static_cast<std::ptrdiff_t>(out.size()));
            return true;
        }
        if (ready) throw PicoError("the wire is closed");
        return false;
    }
    void discard_input() override {
        std::lock_guard lock(w_->m);
        w_->q[me_].clear();
    }
    void close() override {
        std::lock_guard lock(w_->m);
        w_->closed[me_] = true;
        w_->cv.notify_all();
    }

private:
    std::shared_ptr<Wire> w_;
    int me_;
};

Bytes le32(std::uint32_t v) { return {static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 8), static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 24)}; }
std::uint32_t from_le32(ByteView b) { return b[0] | (std::uint32_t{b[1]} << 8) | (std::uint32_t{b[2]} << 16) | (std::uint32_t{b[3]} << 24); }

}  // namespace

std::pair<std::unique_ptr<Transport>, std::unique_ptr<Transport>> make_pipe() {
    auto w = std::make_shared<Wire>();
    return {std::make_unique<PipeEnd>(w, 0), std::make_unique<PipeEnd>(w, 1)};
}

// ---- the virtual programmer --------------------------------------------------------------------------------------------------

Simulator::Simulator(Bytes image, SimOptions options) : image_(std::move(image)), options_(options) {
    if (options_.emmc) {
        if (image_.size() % 512 != 0) throw UsageError("an eMMC image is whole 512-byte sectors");
        if (!options_.flash_config) options_.flash_config = 0xC0000000u;
        return;
    }
    if (image_.size() % kFullPage != 0) throw UsageError("a flash image for the simulator is whole 528-byte pages");
    const ImageInfo info = identify(image_);
    if (info.pages_per_block) pages_per_block_ = info.pages_per_block;
    if (!options_.flash_config) options_.flash_config = flash_config_for(info);
}

void Simulator::reply32(Transport& wire, std::uint32_t v) { wire.write(le32(v)); }

void Simulator::serve(Transport& wire) {
    try {
        while (!stop_) {
            std::uint8_t head[5];
            if (!wire.read(ByteSpan(head, 1), 50ms)) continue;
            if (!wire.read(ByteSpan(head + 1, 4), 2000ms)) continue;
            handle(wire, static_cast<Cmd>(head[0]), from_le32(ByteView(head + 1, 4)));
        }
    } catch (const PicoError&) {
        // the host closed the wire
    }
}

void Simulator::handle(Transport& wire, Cmd cmd, std::uint32_t arg) {
    const std::size_t ps = page_size();
    const auto page_at = [&](std::uint32_t p) { return image_.begin() + static_cast<std::ptrdiff_t>(std::size_t{p} * ps); };
    const auto page_data = [&](std::uint32_t p) { return ByteView(image_.data() + std::size_t{p} * ps, ps); };
    Bytes buf(ps);
    switch (cmd) {
        case Cmd::GetVersion: reply32(wire, options_.version); break;
        case Cmd::GetFlashConfig: reply32(wire, options_.flash_config); break;
        case Cmd::ReadFlash:
        case Cmd::EmmcRead:
            ++reads;
            if (arg >= pages()) { reply32(wire, 1); break; }
            reply32(wire, 0);
            wire.write(page_data(arg));
            break;
        case Cmd::ReadFlashStream:
        case Cmd::EmmcReadStream:
            for (std::uint32_t i = 0; i < arg; ++i) {
                ++reads;
                if (i >= pages()) { reply32(wire, 1); break; }
                reply32(wire, 0);
                wire.write(page_data(i));
            }
            break;
        case Cmd::WriteFlash:
        case Cmd::EmmcWrite:
            if (!wire.read(buf, kReplyTimeout)) break;
            if (arg >= pages()) { reply32(wire, 1); break; }
            std::copy(buf.begin(), buf.end(), page_at(arg));
            ++writes;
            reply32(wire, 0);
            break;
        case Cmd::WriteFlashStream:
        case Cmd::EmmcWriteStream: {
            std::uint32_t done = 0;
            std::uint32_t status = 0;
            while (done < arg) {
                const std::uint32_t group = std::min<std::uint32_t>(arg - done, kStreamGroup);
                Bytes chunk(std::size_t{group} * ps);
                if (!wire.read(chunk, kReplyTimeout)) return;
                for (std::uint32_t i = 0; i < group; ++i) {
                    if (done + i >= pages()) { status = 1; continue; }
                    std::copy_n(chunk.begin() + static_cast<std::ptrdiff_t>(std::size_t{i} * ps), ps, page_at(done + i));
                    ++writes;
                }
                done += group;
            }
            std::uint8_t end = 0;
            if (!wire.read(ByteSpan(&end, 1), kReplyTimeout)) return;
            reply32(wire, status);
            break;
        }
        case Cmd::EraseFlash: {
            if (options_.emmc || arg >= pages()) { reply32(wire, 1); break; }
            const std::uint32_t first = arg / static_cast<std::uint32_t>(pages_per_block_) * static_cast<std::uint32_t>(pages_per_block_);
            const std::uint32_t last = std::min<std::uint32_t>(pages(), first + static_cast<std::uint32_t>(pages_per_block_));
            std::fill(page_at(first), page_at(last), std::uint8_t{0xFF});
            ++erases;
            reply32(wire, 0);
            break;
        }
        case Cmd::SetSmcWorkaround: case Cmd::SetSmcDebug: break;
        case Cmd::StopSmc: smc_stopped = true; break;
        case Cmd::StartSmc: smc_stopped = false; break;
        case Cmd::SetSpiClock: reply32(wire, arg * 1000); break;
        case Cmd::EmmcDetect: { const std::uint8_t b = options_.emmc ? 1 : 0; wire.write(ByteView(&b, 1)); break; }
        case Cmd::EmmcInit: reply32(wire, options_.emmc ? 0 : 1); break;
        case Cmd::EmmcGetCid: case Cmd::EmmcGetCsd: wire.write(Bytes(16, 0)); break;
        case Cmd::EmmcGetExtCsd: wire.write(Bytes(512, 0)); break;
        default: ++unknown_commands; break;
    }
}

// ---- the driver ------------------------------------------------------------------------------------------------------------------

WriteConsent WriteConsent::from_flag(bool confirmed) {
    if (!confirmed) throw UsageError("this writes to the console's flash; pass --confirm-write to allow it");
    return WriteConsent{};
}

void Pico::send(Cmd cmd, std::uint32_t arg, ByteView payload) {
    Bytes frame{static_cast<std::uint8_t>(cmd)};
    append(frame, le32(arg));
    append(frame, payload);
    wire_.write(frame);
}

void Pico::recv(ByteSpan out) {
    if (!wire_.read(out, kReplyTimeout)) throw PicoError("the programmer did not answer");
}

std::uint32_t Pico::recv32() {
    std::uint8_t b[4];
    recv(b);
    return from_le32(b);
}

void Pico::expect_ok(const char* what, std::uint32_t page) {
    const std::uint32_t status = recv32();
    if (status != 0) throw PicoError(std::format("error {:X} ({} at page {:#x})", status, what, page));
}

void Pico::open() {
    std::this_thread::sleep_for(20ms);
    wire_.discard_input();
    send(Cmd::GetVersion);
    version_ = recv32();
    if (version_ < 2) throw PicoError(std::format("the programmer's firmware (v{}) is too old; v2 or newer is needed", version_));
    if (version_ >= 4) {
        send(Cmd::SetSmcWorkaround);
        send(Cmd::StopSmc);
        smc_stopped_ = true;
    }
}

void Pico::close() {
    if (smc_stopped_) {
        try { send(Cmd::StartSmc); } catch (const PicoError&) {}
        smc_stopped_ = false;
    }
}

std::uint32_t Pico::set_spi_clock(std::uint32_t khz) {
    if (version_ < 5) throw PicoError(std::format("firmware v{} cannot set the SPI clock", version_));
    send(Cmd::SetSpiClock, khz);
    return recv32();
}

Target Pico::detect() {
    Target t;
    send(Cmd::GetFlashConfig);
    t.flash_config = recv32();
    t.config = decode_flash_config(t.flash_config);
    if ((t.config.emmc || t.flash_config == 0xFFFFFFFFu) && version_ >= 3) {
        for (int i = 0; i < 10 && !t.emmc; ++i) {
            send(Cmd::EmmcDetect);
            std::uint8_t b = 0;
            recv(ByteSpan(&b, 1));
            t.emmc = b != 0;
        }
    }
    if (t.emmc) { t.found = true; t.description = "Corona/Winchester 4 GB (eMMC connected)"; }
    else if (t.config.emmc) t.description = "Corona/Winchester 4 GB (eMMC not connected)";
    else if (t.config.no_device) t.description = "no console found";
    else if (!t.config.supported) t.description = "unsupported flash configuration";
    else {
        t.found = true;
        t.description = std::format("{}: {} MB", t.config.family, t.config.total_data_bytes >> 20);
    }
    return t;
}

void Pico::init_emmc() {
    send(Cmd::EmmcInit);
    const std::uint32_t status = recv32();
    if (status != 0) throw PicoError(std::format("error {:X} (eMMC init)", status));
}

Bytes Pico::read_pages(const Target& target, std::uint32_t first, std::uint32_t count, const Progress& progress) {
    if (!target.found) throw PicoError("no console to read");
    if (target.emmc) init_emmc();
    const std::size_t ps = target.emmc ? 512 : kFullPage;
    Bytes out;
    out.reserve(std::size_t{count} * ps);
    const bool stream = first == 0;
    if (stream) send(target.emmc ? Cmd::EmmcReadStream : Cmd::ReadFlashStream, count);
    Bytes page(ps);
    for (std::uint32_t i = first; i < first + count; ++i) {
        if (!stream) send(target.emmc ? Cmd::EmmcRead : Cmd::ReadFlash, i);
        expect_ok("read", i);
        recv(page);
        append(out, page);
        if (progress && (i - first) % 32 == 0) progress(i - first, count);
    }
    if (progress) progress(count, count);
    return out;
}

Bytes Pico::read_dump(const Target& target, bool system_only, const Progress& progress) {
    std::uint32_t total = kEmmcSectors;
    if (!target.emmc) {
        const std::uint64_t bytes = system_only ? target.config.system_data_bytes : target.config.total_data_bytes;
        total = static_cast<std::uint32_t>(bytes / kPage);
    }
    return read_pages(target, 0, total, progress);
}

void Pico::write_pages(const Target& target, std::uint32_t first, ByteView pages, const WriteConsent&, const Progress& progress) {
    if (!target.found) throw PicoError("no console to write");
    if (target.emmc) init_emmc();
    const std::size_t ps = target.emmc ? 512 : kFullPage;
    if (pages.size() % ps != 0) throw UsageError(std::format("write data must be whole {}-byte pages", ps));
    const std::uint32_t count = static_cast<std::uint32_t>(pages.size() / ps);
    if (version_ >= 5 && first == 0) {
        send(target.emmc ? Cmd::EmmcWriteStream : Cmd::WriteFlashStream, count);
        for (std::uint32_t i = 0; i < count; i += kStreamGroup) {
            const std::uint32_t group = std::min<std::uint32_t>(count - i, kStreamGroup);
            wire_.write(pages.subspan(std::size_t{i} * ps, std::size_t{group} * ps));
            if (progress) progress(i, count);
        }
        wire_.write(Bytes(1, 0));
        expect_ok("write stream", 0);
    } else {
        for (std::uint32_t i = 0; i < count; ++i) {
            send(target.emmc ? Cmd::EmmcWrite : Cmd::WriteFlash, first + i, pages.subspan(std::size_t{i} * ps, ps));
            expect_ok("write", first + i);
            if (progress && i % 32 == 0) progress(i, count);
        }
    }
    if (progress) progress(count, count);
}

void Pico::erase_blocks(const Target& target, std::uint32_t first_page, std::uint32_t page_count, const WriteConsent&) {
    if (version_ < 4) throw PicoError(std::format("firmware v{} cannot erase", version_));
    if (!target.found) throw PicoError("no console to erase");
    if (target.emmc) throw PicoError("eMMC cannot be erased");
    const std::uint32_t ppb = static_cast<std::uint32_t>(target.config.pages_per_block);
    for (std::uint32_t p = first_page / ppb * ppb; p < first_page + page_count; p += ppb) {
        send(Cmd::EraseFlash, p);
        expect_ok("erase", p);
    }
}

}  // namespace cb::formats::xbox::nand360
