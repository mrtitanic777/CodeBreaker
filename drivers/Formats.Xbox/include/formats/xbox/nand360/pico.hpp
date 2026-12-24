// formats/xbox/nand360/pico.hpp -- the PicoFlasher serial protocol (docs/xbox360/formats.md, "The facts", section 8): a transport, a virtual programmer
// that speaks it against a synthetic NAND image, and the driver a client uses with either the virtual one or a real board.
//
//     auto [host, device] = nand360::make_pipe();                 // two ends of an in-memory wire
//     nand360::Simulator sim(std::move(image), {});               // the virtual programmer
//     std::thread t([&] { sim.serve(*device); });
//     nand360::Pico pico(*host);  pico.open();  Bytes dump = pico.read_dump(pico.detect());
//
// Reading is always allowed. Writing and erasing change the console: `write_pages` and `erase_blocks` need a WriteConsent, which exists only
// when the caller passed an explicit "yes, write" (the CLI's --confirm-write); nothing defaults to it and no test uses a real port.
// Errors: PicoError for a bad status, a firmware too old or a silent device; UsageError for a refused write.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/bytes.hpp"
#include "core/error.hpp"
#include "formats/xbox/nand360/image.hpp"

namespace cb::formats::xbox::nand360 {

enum class Cmd : std::uint8_t {
    GetVersion = 0, GetFlashConfig = 1, ReadFlash = 2, WriteFlash = 3, ReadFlashStream = 4, EraseFlash = 5, WriteFlashStream = 6,
    SetSmcWorkaround = 32, StopSmc = 33, StartSmc = 34, SetSmcDebug = 35, ReadReg = 36, WriteReg = 37, I2cTransfer = 38, SetSpiClock = 39,
    EmmcDetect = 80, EmmcInit = 81, EmmcGetCid = 82, EmmcGetCsd = 83, EmmcGetExtCsd = 84, EmmcRead = 85, EmmcReadStream = 86, EmmcWrite = 87,
    EmmcWriteStream = 88, RebootToBootloader = 254,
};

class PicoError : public Error {
public:
    using Error::Error;
    CB_ERROR_BOILERPLATE(PicoError)
};

// A byte wire. `read` fills the whole span or returns false after `timeout`; it throws PicoError when the other end is gone.
class Transport {
public:
    virtual ~Transport() = default;
    virtual void write(ByteView data) = 0;
    virtual bool read(ByteSpan out, std::chrono::milliseconds timeout) = 0;
    virtual void discard_input() = 0;
    virtual void close() = 0;
};

// Two connected in-memory ends: what one writes the other reads. Closing one end makes the other's reads fail.
std::pair<std::unique_ptr<Transport>, std::unique_ptr<Transport>> make_pipe();

// ---- the virtual programmer ---------------------------------------------------------------------------------------------------
struct SimOptions {
    std::uint32_t version = 5;
    bool emmc = false;                  // an eMMC console: the image holds 512-byte sectors
    std::uint32_t flash_config = 0;     // 0: derived from the image
};

class Simulator {
public:
    Simulator(Bytes image, SimOptions options);
    // Answers commands until the wire closes or stop() is called. Returns normally in both cases.
    void serve(Transport& wire);
    void stop() { stop_ = true; }

    const Bytes& image() const { return image_; }
    std::uint32_t pages() const { return static_cast<std::uint32_t>(image_.size() / page_size()); }
    std::size_t page_size() const { return options_.emmc ? 512 : kFullPage; }
    // What happened, for tests.
    std::size_t reads = 0, writes = 0, erases = 0, unknown_commands = 0;
    bool smc_stopped = false;

private:
    void handle(Transport& wire, Cmd cmd, std::uint32_t arg);
    void reply32(Transport& wire, std::uint32_t v);
    Bytes image_;
    SimOptions options_;
    int pages_per_block_ = 32;
    std::atomic<bool> stop_{false};
};

// ---- the driver -----------------------------------------------------------------------------------------------------------------
class WriteConsent {
public:
    // Throws UsageError unless `confirmed` is true: the one door to writes and erases.
    static WriteConsent from_flag(bool confirmed);
private:
    WriteConsent() = default;
};

struct Target {
    std::uint32_t flash_config = 0;
    FlashConfig config;
    bool emmc = false;
    bool found = false;
    std::string description;
};

class Pico {
public:
    explicit Pico(Transport& wire) : wire_(wire) {}
    // Drain, ask the version (>= 2 required), and on v4+ stop the console's SMC. close() starts it again.
    void open();
    void close();
    std::uint32_t version() const { return version_; }

    Target detect();
    std::uint32_t set_spi_clock(std::uint32_t khz);   // v5+; the clock the board settled on, in Hz

    // Pages as the board holds them: 528 bytes with spares, 512 for eMMC. `first` and `count` are pages.
    using Progress = std::function<void(std::uint32_t done, std::uint32_t total)>;
    Bytes read_pages(const Target& target, std::uint32_t first, std::uint32_t count, const Progress& progress = {});
    // The whole dump: eMMC 98,304 sectors; flash every page, or only the system area with `system_only`.
    Bytes read_dump(const Target& target, bool system_only = false, const Progress& progress = {});

    void write_pages(const Target& target, std::uint32_t first, ByteView pages, const WriteConsent&, const Progress& progress = {});
    void erase_blocks(const Target& target, std::uint32_t first_page, std::uint32_t page_count, const WriteConsent&);

private:
    void send(Cmd cmd, std::uint32_t arg = 0, ByteView payload = {});
    void recv(ByteSpan out);
    std::uint32_t recv32();
    void expect_ok(const char* what, std::uint32_t page);
    void init_emmc();
    Transport& wire_;
    std::uint32_t version_ = 0;
    bool smc_stopped_ = false;
};

}  // namespace cb::formats::xbox::nand360
