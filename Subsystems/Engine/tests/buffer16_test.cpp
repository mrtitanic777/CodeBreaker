// Tests of the engine's layout of a 16-bit frame, on small programs whose C is read: a buffer keeps the room it has.
#include <filesystem>
#include <optional>
#include <string>

#include "core/fs.hpp"
#include "core/testing.hpp"
#include "engine/lane_kit.hpp"

using namespace cb;
using namespace cb::engine;

// SUWIN's 2:0CB2: a 128-byte buffer whose first word is compared (cmp word ptr [bp-90h], 5C5Ch) and whose bytes are written by index, one of
// them past the index (buf[i + 1] = 0). The indexed write at the buffer's second byte met the word at its first, and the buffer came out as
// one WORD: the strings copied into it ran over the frame.
CB_TEST("engine.buffer16.a_buffer_read_as_a_word_and_written_past_its_index_keeps_its_room", [] {
    std::optional<config::Config> config;
    try {
        config = config::Config::load(config::current().main_checkout());
    } catch (const Error&) {
        throw cb::testing::Skipped("needs the checkout's configuration");
    }
    Bytes code{0xE8, 0x0D, 0x00, 0xB4, 0x4C, 0xCD, 0x21};   // call 0110h / mov ah, 4Ch / int 21h
    code.resize(0x10, 0xCC);
    for (const int b : {0x55, 0x89, 0xE5, 0x81, 0xEC, 0x90, 0x00, 0x56,               // push bp / mov bp, sp / sub sp, 90h / push si
                        0xC7, 0x46, 0xF0, 0x00, 0x00,                                 // mov word ptr [bp-10h], 0
                        0x8D, 0x86, 0x70, 0xFF, 0x50, 0xE8, 0x4B, 0x00, 0x83, 0xC4, 0x02,   // lea ax, [bp-90h] / push ax / call 0170h / add sp, 2
                        0x81, 0xBE, 0x70, 0xFF, 0x5C, 0x5C, 0x75, 0x03,               // cmp word ptr [bp-90h], 5C5Ch / jne
                        0xFF, 0x46, 0xF0,                                             // inc word ptr [bp-10h]
                        0x8B, 0x76, 0xF0,                                             // mov si, [bp-10h]
                        0xC6, 0x82, 0x70, 0xFF, 0x0A,                                 // mov byte ptr [bp+si-90h], 10
                        0xC6, 0x82, 0x71, 0xFF, 0x00,                                 // mov byte ptr [bp+si-8Fh], 0
                        0x8D, 0x86, 0x70, 0xFF, 0x50, 0xE8, 0x28, 0x00, 0x83, 0xC4, 0x02,   // the call again
                        0x8B, 0x46, 0xF0, 0x5E, 0x89, 0xEC, 0x5D, 0xC3})              // mov ax, [bp-10h] / pop si / mov sp, bp / pop bp / ret
        code.push_back(static_cast<std::uint8_t>(b));
    code.resize(0x70, 0xCC);
    for (const int b : {0x55, 0x89, 0xE5, 0x8B, 0x5E, 0x04, 0x8A, 0x07, 0x30, 0xE4, 0x5D, 0xC3})   // return *(char *)a1
        code.push_back(static_cast<std::uint8_t>(b));
    fs::ScopedTempDir dir("cb-buffer16");
    const fs::ScopedEnv scoped("CB_STATE", fs::to_text(dir.path() / "state"));
    LaneKit kit(config::Config::load(config->checkout_root()));
    const std::filesystem::path program = dir.path() / "BUF.COM";
    fs::write_file(program, code);
    const decompile::decompiler::AsC c = kit.decompiler().as_c(program);
    CB_CHECK(c.text.find("axStack_92 [64]") != std::string::npos);   // (a word each, 128 bytes: up to [bp-10h])
    CB_CHECK(c.text.find(" xStack_92;") == std::string::npos);
});
