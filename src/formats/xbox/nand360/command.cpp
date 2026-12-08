#include "formats/xbox/nand360/command.hpp"

#include <chrono>
#include <format>
#include <thread>

#include "core/fs.hpp"
#include "core/log.hpp"
#include "formats/xbox/nand360/image.hpp"
#include "formats/xbox/nand360/pico.hpp"
#include "formats/xbox/nand360/serial.hpp"
#include "formats/xbox/nand360/synth.hpp"

namespace cb::formats::xbox::nand360 {

namespace {

Bytes load(const cli::Args& a, const char* name) { return fs::read_file(fs::from_text(a.required(name))); }
void save(const cli::Args& a, const char* name, ByteView data) { fs::write_file(fs::from_text(a.required(name)), data); }

cli::Option opt(const char* name, const char* help, const char* value_name = "N") { return cli::Option{name, "", help, cli::Arg::Value, value_name, ""}; }

Kind kind_named(const std::string& s) {
    if (s == "small16") return Kind::Small16;
    if (s == "small64") return Kind::Small64;
    if (s == "big64") return Kind::BigSystem64;
    throw UsageError("--kind is small16, small64 or big64");
}

// A programmer attached for the length of one operation: the real port, found or named.
struct Session {
    std::unique_ptr<Transport> wire;
    std::unique_ptr<Pico> pico;
    explicit Session(const cli::Args& a) {
        std::string port = a.value_or("port", "");
        if (port.empty()) {
            const std::vector<std::string> found = find_pico_ports();
            if (found.empty()) throw PicoError("no PicoFlasher found (is it plugged in? use --port COMn)");
            port = found.front();
        }
        wire = open_serial(port);
        pico = std::make_unique<Pico>(*wire);
        pico->open();
    }
    ~Session() { try { pico->close(); } catch (...) {} }
};

cli::Option port_opt() { return opt("--port", "the serial port (default: the first PicoFlasher found)", "COMn"); }
cli::Option confirm_opt() { return cli::Option{"--confirm-write", "", "yes, change the console's flash (required for write and erase)", cli::Arg::Flag, "", ""}; }

int run_pico_read(const cli::Args& a) {
    Session s(a);
    const Target t = s.pico->detect();
    out_text(t.description + "\n");
    if (!t.found) return 1;
    const Bytes dump = s.pico->read_dump(t, a.flag("system-only"));
    save(a, "out", dump);
    out_text(std::format("read {} bytes\n", dump.size()));
    return 0;
}

}  // namespace

cli::Command command() {
    using cli::Positional;
    cli::Command c{"x360-nand", "Xbox 360 NAND images and the PicoFlasher programmer (CodeBreaker's own tool)", {}, {}, {}, "Xbox 360", "", false};
    c.subcommands.push_back({"identify", "what an image is", {Positional{"image", "the NAND image"}}, [](const cli::Args& a) {
        const ImageInfo i = identify(load(a, "image"));
        out_text(std::format("{}\n  spares: {}  layout: {}  pages/block: {}\n", i.description, i.has_spare ? "yes" : "no", i.layout, i.pages_per_block));
        return i.kind == Kind::Unknown ? 1 : 0;
    }});
    c.subcommands.push_back({"health", "ECC, bad blocks, header and boot chain of an image", {Positional{"image", "the NAND image"}}, [](const cli::Args& a) {
        const Health h = check(load(a, "image"));
        out_text(report(h));
        return h.problems.empty() ? 0 : 1;
    }});
    c.subcommands.push_back({"bad-blocks", "the bad blocks of an image", {Positional{"image", "the NAND image"}}, [](const cli::Args& a) {
        const Bytes image = load(a, "image");
        const BadBlockReport r = bad_blocks(image, identify(image));
        out_text(std::format("{} blocks, {} bad, {} without a stand-in\n", r.blocks, r.bad.size(), r.unmapped));
        for (const BadBlock& b : r.bad) out_text(std::format("  block {:#06x}: {}\n", b.block, b.reason));
        return r.unmapped ? 1 : 0;
    }});
    c.subcommands.push_back({"strip", "528-byte pages to 512-byte pages", {Positional{"in", "image with spares"}, Positional{"out", "raw output"}}, [](const cli::Args& a) {
        save(a, "out", strip_spares(load(a, "in")));
        return 0;
    }});
    c.subcommands.push_back({"add-spares", "512-byte pages to 528-byte pages with block numbers and ECC",
        {Positional{"in", "raw image"}, Positional{"out", "output with spares"}, opt("--layout", "spare layout 0, 1 or 2 (default 0)"),
         opt("--first-block", "number of the first block (default 0)"), opt("--pages-per-block", "32, 256 or 512 (default 32; 256 with layout 2)")},
        [](const cli::Args& a) {
            const int layout = a.integer<int>("layout").value_or(0);
            const int ppb = a.integer<int>("pages-per-block").value_or(layout == 2 ? 256 : 32);
            save(a, "out", add_spares(load(a, "in"), layout, a.integer<std::uint32_t>("first-block").value_or(0), ppb));
            return 0;
        }});
    c.subcommands.push_back({"convert", "a small-block image into the other spare layout (0 or 1), bad-block marks kept",
        {Positional{"in", "image with spares"}, Positional{"out", "output"}, opt("--layout", "the layout to make, 0 or 1")}, [](const cli::Args& a) {
            const auto layout = a.integer<int>("layout");
            if (!layout) throw UsageError("convert needs --layout 0 or 1");
            save(a, "out", relayout(load(a, "in"), *layout));
            return 0;
        }});
    c.subcommands.push_back({"synth", "write a made-up NAND image for tests",
        {Positional{"out", "the file to write"}, opt("--kind", "small16, small64 or big64 (default small16)", "KIND"), opt("--layout", "spare layout"),
         cli::Option{"--no-spares", "", "the raw 512-byte-page form", cli::Arg::Flag, "", ""}, opt("--bad", "a block to mark bad (repeatable)")},
        [](const cli::Args& a) {
            SynthSpec s;
            s.kind = kind_named(a.value_or("kind", "small16"));
            s.layout = a.integer<int>("layout").value_or(-1);
            s.spares = !a.flag("no-spares");
            for (const std::string& b : a.values("bad")) s.bad_blocks.push_back(static_cast<std::uint32_t>(std::stoul(b, nullptr, 0)));
            save(a, "out", synthesize(s));
            return 0;
        }});
    c.subcommands.push_back({"simulate", "a virtual PicoFlasher on a serial port, serving a synthetic image",
        {opt("--image", "the image file (528-byte pages; 512 with --emmc)", "FILE"), opt("--port", "the serial port to serve on", "COMn"),
         cli::Option{"--emmc", "", "act as a Corona eMMC console", cli::Arg::Flag, "", ""}, opt("--version", "firmware version to report (default 5)"),
         opt("--seconds", "stop after this long (default: until interrupted)")},
        [](const cli::Args& a) {
            Simulator sim(fs::read_file(fs::from_text(a.value("image").value_or(""))),
                          {a.integer<std::uint32_t>("version").value_or(5), a.flag("emmc"), 0});
            const std::unique_ptr<Transport> wire = open_serial(a.value_or("port", ""));
            out_text("virtual PicoFlasher serving; Ctrl-C to stop\n");
            std::thread stopper;
            if (const auto secs = a.integer<int>("seconds")) stopper = std::thread([&sim, s = *secs] { std::this_thread::sleep_for(std::chrono::seconds(s)); sim.stop(); });
            sim.serve(*wire);
            if (stopper.joinable()) stopper.join();
            return 0;
        }});
    cli::Command pico{"pico", "the PicoFlasher programmer", {}, {}, {}, "", "Reading is always allowed; write and erase need --confirm-write.", false};
    pico.subcommands.push_back({"ports", "the attached PicoFlasher serial ports", {}, [](const cli::Args&) {
        const auto ports = find_pico_ports();
        for (const std::string& p : ports) out_text(p + "\n");
        return ports.empty() ? 1 : 0;
    }});
    pico.subcommands.push_back({"version", "the firmware version", {port_opt()}, [](const cli::Args& a) {
        Session s(a);
        out_text(std::format("PicoFlasher firmware v{}\n", s.pico->version()));
        return 0;
    }});
    pico.subcommands.push_back({"config", "the console's flash configuration", {port_opt()}, [](const cli::Args& a) {
        Session s(a);
        const Target t = s.pico->detect();
        out_text(std::format("flash config {:08X}: {}\n", t.flash_config, t.description));
        return t.found ? 0 : 1;
    }});
    pico.subcommands.push_back({"read", "dump the console's flash to a file",
        {Positional{"out", "the dump file"}, port_opt(), cli::Option{"--system-only", "", "a big-block part: the 64 MB system area only", cli::Arg::Flag, "", ""}}, run_pico_read});
    pico.subcommands.push_back({"write", "write a dump (pages with spares; sectors for eMMC) to the console",
        {Positional{"file", "the dump to write"}, port_opt(), confirm_opt()}, [](const cli::Args& a) {
            const WriteConsent consent = WriteConsent::from_flag(a.flag("confirm-write"));
            Session s(a);
            const Target t = s.pico->detect();
            if (!t.found) { out_text(t.description + "\n"); return 1; }
            s.pico->write_pages(t, 0, load(a, "file"), consent);
            out_text("written\n");
            return 0;
        }});
    pico.subcommands.push_back({"erase", "erase blocks (first page, page count)",
        {opt("--first", "first page"), opt("--count", "number of pages"), port_opt(), confirm_opt()}, [](const cli::Args& a) {
            const WriteConsent consent = WriteConsent::from_flag(a.flag("confirm-write"));
            Session s(a);
            const Target t = s.pico->detect();
            if (!t.found) { out_text(t.description + "\n"); return 1; }
            s.pico->erase_blocks(t, a.integer<std::uint32_t>("first").value_or(0), a.integer<std::uint32_t>("count").value_or(0), consent);
            out_text("erased\n");
            return 0;
        }});
    c.subcommands.push_back(std::move(pico));
    return c;
}

}  // namespace cb::formats::xbox::nand360
