// cb-unity: alone (file-local names that other files in a batch also use)
// The reader reads an instruction from its description's tables (decompile/engine/sleigh_compiled.hh) and asks SLEIGH's runtime only
// for what they do not know. Every description must read the same both ways, whatever the bytes: here each processor's, on bytes with
// no pattern to them (and x86's on bytes that begin as its rarer instructions do). `x86prof check` does the same over whole programs.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <thread>
#include <vector>

#include "base/config.hpp"
#include "core/env.hpp"
#include "core/testing.hpp"
#include "decompile/engine/sleigh_detail.hh"
#include "decompile/engine/sleigh_reader.hh"

namespace cb {
namespace {

namespace sl = decompile::sleigh;
using Context = std::vector<std::pair<std::string, int>>;

std::filesystem::path languages_dir() {
    if (const auto env = env::path("CB_LANGUAGES_DIR")) return *env;
    return config::current().checkout_root() / "kernel" / "Core.Decompiler" / "src" / "decompile" / "engine" / "languages";
}

std::string shown(const sl::Instruction& i) {
    char numbers[64];
    std::snprintf(numbers, sizeof numbers, " (%zu bytes, way %d, to %llx)", i.length, static_cast<int>(i.flow), static_cast<unsigned long long>(i.target.value_or(0)));
    return i.length == 0 ? "none" : i.mnemonic + " " + i.operands + numbers;
}

// Bytes with no pattern; with `leads`, one in eight of them one of those.
std::vector<std::uint8_t> noise(std::size_t size, std::uint32_t seed, const std::vector<std::uint8_t>& leads) {
    std::mt19937 random(seed);
    std::vector<std::uint8_t> out(size);
    for (std::uint8_t& b : out) {
        const std::uint32_t v = random();
        b = static_cast<std::uint8_t>(v);
        if (!leads.empty() && (v >> 8 & 7) == 0) b = leads[(v >> 16) % leads.size()];
    }
    return out;
}

// How many of `count` readings of `reader` differ between the tables and the runtime (the first few printed).
std::size_t differences(const std::string& name, const sl::Reader& reader, const std::vector<std::uint8_t>& bytes, std::uint64_t base, std::size_t& read) {
    std::size_t differ = 0;
    const std::size_t step = std::max<std::size_t>(reader.alignment(), 1);
    for (std::size_t at = 0; at < bytes.size(); at += step) {
        reader.use_tables(true);
        const sl::Instruction tables = reader.at(bytes.data(), bytes.size(), base, base + at);
        reader.use_tables(false);
        const sl::Instruction runtime = reader.at(bytes.data(), bytes.size(), base, base + at);
        read += runtime.length != 0;
        if (tables.length == runtime.length && tables.mnemonic == runtime.mnemonic && tables.operands == runtime.operands && tables.flow == runtime.flow &&
            tables.target == runtime.target)
            continue;
        if (++differ <= 5) std::printf("%s at %zx: tables %s; runtime %s\n", name.c_str(), at, shown(tables).c_str(), shown(runtime).c_str());
    }
    reader.use_tables(true);
    return differ;
}

CB_TEST("decompile.sleigh_tables.every_description_reads_as_its_runtime", [] {
    std::size_t descriptions = 0;
    for (const auto& entry : std::filesystem::directory_iterator(languages_dir())) {
        if (entry.path().extension() != ".sla") continue;
        const std::string name = entry.path().stem().string();
        if (name.starts_with("x86")) continue;   // (below)
        sl::Reader reader(entry.path(), {});
        reader.keep_context_changes(false);
        std::size_t read = 0;
        const std::vector<std::uint8_t> bytes = noise(6000 * std::max<std::size_t>(reader.alignment(), 1), 7, {});
        // (a word-addressed processor's bytes start at address 0, which is the same place in either unit)
        CB_CHECK_EQ(differences(name, reader, bytes, name == "CP1600" ? 0 : 0x4000, read), 0u);
        CB_CHECK(read != 0);
        ++descriptions;
    }
    CB_CHECK(descriptions > 30);
});

CB_TEST("decompile.sleigh_tables.x86_reads_as_its_runtime", [] {
    const std::vector<std::uint8_t> leads = {0x0F, 0x66, 0xF2, 0xF3, 0xC4, 0xC5, 0x62, 0x67, 0x48, 0x4C, 0x41, 0xF0, 0x64, 0x2E, 0xD9, 0xDF, 0x9B, 0xE8, 0x74, 0xE2};
    const std::vector<std::tuple<std::string, std::string, Context, std::uint64_t>> lanes = {
        {"16-bit", "x86.sla", {{"addrsize", 0}, {"opsize", 0}}, 0x100},
        {"32-bit", "x86.sla", {{"addrsize", 1}, {"opsize", 1}}, 0xFFFF0000},   // (branches that leave the top of memory)
        {"64-bit", "x86-64.sla", {{"longMode", 1}, {"bit64", 1}, {"addrsize", 2}, {"opsize", 1}}, 0x7FFFFFFF8000}};
    for (const auto& [name, file, context, base] : lanes) {
        const sl::Reader reader(languages_dir() / file, context);
        std::size_t read = 0;
        CB_CHECK_EQ(differences(name, reader, noise(60000, 11, leads), base, read), 0u);
        CB_CHECK(read > 30000);
        CB_CHECK(reader.asked_runtime() < 100);   // (the tables answer: what they do not know is rare)
    }
});

// A detail is made from that of the same instruction with other numbers in it, by rules learned from the runtime once it was met a few
// times (sleigh_detail.hh): each instruction here is read until they are, then with other bytes after its first. How many differ.
std::size_t detail_differences(const std::string& name, const sl::Reader& reader, const std::vector<std::uint8_t>& bytes, std::uint64_t base, std::size_t& made) {
    std::size_t differ = 0, compared = 0;
    const std::size_t step = std::max<std::size_t>(reader.alignment(), 1), before = reader.details_read();
    std::mt19937 random(5);
    for (std::size_t at = 0; at + 16 <= bytes.size(); at += 16) {
        std::vector<std::uint8_t> code(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(at + 16));
        const std::uint64_t address = base + at / 16 * step;
        reader.use_tables(true);
        const std::size_t length = reader.detail(code.data(), code.size(), address, address).instruction.length;
        if (length == 0) continue;
        for (int again = 0; again < 7; ++again) {
            if (again >= 3)
                for (std::size_t k = length > 1 ? 1 + random() % (length - 1) : length; k < length; ++k) code[k] = static_cast<std::uint8_t>(random());
            reader.use_tables(true);
            const sl::Detail a = reader.detail(code.data(), code.size(), address, address);
            reader.use_tables(false);
            const sl::Detail b = reader.detail(code.data(), code.size(), address, address);
            ++compared;
            if (!sl::same(a, b) && ++differ <= 5) std::printf("%s at %zx: detail of %s\n", name.c_str(), at, shown(b.instruction).c_str());
        }
    }
    reader.use_tables(true);
    const std::size_t runtime = reader.details_read() - before;   // (one a comparison, those read to learn, and those there are no rules for)
    made += compared * 2 > runtime ? 1 : 0;
    return differ;
}

CB_TEST("decompile.sleigh_tables.details_made_from_kept_ones_are_the_runtimes", [] {
    std::size_t made = 0;
    for (const auto& entry : std::filesystem::directory_iterator(languages_dir())) {
        if (entry.path().extension() != ".sla") continue;
        const std::string name = entry.path().stem().string();
        if (name.starts_with("x86")) continue;
        sl::Reader reader(entry.path(), {});
        reader.keep_context_changes(false);
        CB_CHECK_EQ(detail_differences(name, reader, noise(16 * 150, 3, {}), 0x4000, made), 0u);
    }
    const std::vector<std::uint8_t> leads = {0x0F, 0x66, 0xF2, 0xF3, 0xC4, 0xC5, 0x62, 0x48, 0x64, 0x8B, 0x89, 0x83, 0x81, 0xE8, 0x74, 0xC8, 0xC7, 0xB8, 0x68, 0xD9};
    const std::vector<std::tuple<std::string, std::string, Context, std::uint64_t>> lanes = {
        {"16-bit", "x86.sla", {{"addrsize", 0}, {"opsize", 0}}, 0x100},
        {"32-bit", "x86.sla", {{"addrsize", 1}, {"opsize", 1}}, 0x401000},
        {"64-bit", "x86-64.sla", {{"longMode", 1}, {"bit64", 1}, {"addrsize", 2}, {"opsize", 1}}, 0x140001000}};
    for (const auto& [name, file, context, base] : lanes) {
        const sl::Reader reader(languages_dir() / file, context);
        CB_CHECK_EQ(detail_differences(name, reader, noise(16 * 2000, 13, leads), base, made), 0u);
    }
    CB_CHECK(made != 0);
});

// A 16-bit jump to before address 0 prints a negative number, which the rules learned from jumps that stay above it did not settle.
CB_TEST("decompile.sleigh_tables.a_jump_to_before_address_0_has_the_runtimes_detail", [] {
    sl::Reader reader(languages_dir() / "x86.sla", {{"addrsize", 0}, {"opsize", 0}});
    const auto detail = [&](std::uint8_t displacement, std::uint64_t address) {
        const std::vector<std::uint8_t> code = {0xEB, displacement, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90};
        return reader.detail(code.data(), code.size(), address, address);
    };
    for (unsigned d = 0; d < 0x100; d += 5) (void)detail(static_cast<std::uint8_t>(d), 0x4000);
    for (unsigned d = 0; d < 0x100; ++d) {
        reader.use_tables(true);
        const sl::Detail a = detail(static_cast<std::uint8_t>(d), 0x31);
        reader.use_tables(false);
        CB_CHECK(sl::same(a, detail(static_cast<std::uint8_t>(d), 0x31)));
    }
});

// A new reader reads from the description, whose parts are decoded when they are first reached, and changes to its tables after some
// reading: each way, and with several readers of one description at once, it is the same instruction.
CB_TEST("decompile.sleigh_tables.a_reader_reads_the_same_before_it_has_its_tables", [] {
    const std::vector<std::uint8_t> bytes = noise(6000, 21, {0x0F, 0x66, 0x48, 0x8B, 0xE8, 0x74});
    for (const char* file : {"x86-64.sla", "x86.sla", "6502.sla", "ARM7_le.sla", "ppc_64_xenon_be.sla"}) {
        const std::filesystem::path sla = languages_dir() / file;
        const sl::Reader with(sla, {});
        with.use_tables(true);
        std::vector<sl::Instruction> expected;
        for (std::size_t at = 0; at + 16 < bytes.size(); at += 4) expected.push_back(with.at(bytes.data(), bytes.size(), 0x1000, 0x1000 + at));
        std::vector<std::size_t> differ(3, 0);
        std::vector<std::thread> threads;
        for (std::size_t t = 0; t < differ.size(); ++t)
            threads.emplace_back([&, t] {
                const sl::Reader reader(sla, {});
                if (t == 2) reader.use_tables(false);
                for (std::size_t k = 0; k < expected.size(); ++k)
                    if (!sl::same(expected[k], reader.at(bytes.data(), bytes.size(), 0x1000, 0x1000 + 4 * k))) ++differ[t];
            });
        for (std::thread& t : threads) t.join();
        for (const std::size_t d : differ) CB_CHECK_EQ(d, 0u);
    }
});

}  // namespace
}  // namespace cb
