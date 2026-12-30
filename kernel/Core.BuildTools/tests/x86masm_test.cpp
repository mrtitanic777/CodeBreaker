// Tests of Open Watcom's assembler as the kernel holds it (build/x86masm, through build/tools.hpp).
#include <atomic>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "build/tools.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"

namespace cb::build {
namespace {

// A folder of its own, gone at the end.
struct Folder {
    explicit Folder(const std::string& name) : at(std::filesystem::temp_directory_path() / ("cb_x86masm_" + name)) {
        std::filesystem::remove_all(at);
        std::filesystem::create_directories(at);
    }
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(at, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    std::filesystem::path at;
};

struct Record {
    int kind;
    std::string_view bytes;   // (without its checksum)
};

std::vector<Record> records_of(std::string_view object) {
    std::vector<Record> out;
    while (object.size() >= 4) {
        const std::size_t size = static_cast<unsigned char>(object[1]) + 256U * static_cast<unsigned char>(object[2]);
        if (size == 0 || object.size() < 3 + size) break;
        out.push_back({static_cast<unsigned char>(object[0]), object.substr(3, size - 1)});
        object.remove_prefix(3 + size);
    }
    return out;
}

// The code and data of the object, in hexadecimal: the LEDATA records without their segment and offset.
std::string code_of(const std::string& object) {
    std::string out;
    for (const Record& r : records_of(object)) {
        if ((r.kind & ~1) != 0xA0) continue;
        for (const char c : r.bytes.substr((r.kind & 1) != 0 ? 5 : 3)) {
            constexpr std::string_view DIGITS = "0123456789ABCDEF";
            out += DIGITS[static_cast<unsigned char>(c) >> 4];
            out += DIGITS[c & 15];
        }
    }
    return out;
}

struct Assembled {
    tools::Run run;
    std::string object;
};

Assembled assembled(const Folder& folder, const std::string& source, std::vector<std::string> options = {}, const std::string& name = "t") {
    fs::write_text(folder.at / (name + ".asm"), source);
    options.insert(options.begin(), {"-q", "-fo=" + name + ".obj"});
    options.push_back(name + ".asm");
    Assembled out{tools::assemble(options, folder.at), {}};
    if (out.run.exit_code == 0) {
        const Bytes bytes = fs::read_file(folder.at / (name + ".obj"));
        out.object.assign(bytes.begin(), bytes.end());
    }
    return out;
}

constexpr const char* SIXTEEN = "times3  macro   what\n"
                                "        add     what, what\n"
                                "        add     what, bx\n"
                                "        endm\n"
                                "_TEXT   segment word public 'CODE'\n"
                                "        assume  cs:_TEXT\n"
                                "        public  _f\n"
                                "_f      proc    near\n"
                                "        push    bp\n"
                                "        mov     bp, sp\n"
                                "        mov     bx, [bp+4]\n"
                                "        mov     ax, bx\n"
                                "        times3  ax\n"
                                "        jmp     short done\n"
                                "        db      2 dup (90h)\n"
                                "done:   pop     bp\n"
                                "        ret\n"
                                "_f      endp\n"
                                "_TEXT   ends\n"
                                "        end\n";

CB_TEST("build_tools.the_assembler_makes_sixteen_bit_code", [] {
    const Folder folder("sixteen");
    const Assembled made = assembled(folder, SIXTEEN);
    CB_CHECK_EQ(made.run.err, "");
    CB_CHECK_EQ(made.run.exit_code, 0);
    CB_CHECK_EQ(code_of(made.object), "558BEC8B5E048BC303C003C3EB0290905DC3");
    bool has_public = false;
    for (const Record& r : records_of(made.object)) has_public |= r.kind == 0x90 && r.bytes.find("_f") != std::string_view::npos;
    CB_CHECK(has_public);
});

CB_TEST("build_tools.the_assembler_makes_thirty_two_bit_code", [] {
    const Folder folder("thirty_two");
    const Assembled made = assembled(folder, "        .386p\n"
                                             "_LTEXT  segment dword public use32 'CODE'\n"
                                             "        assume  cs:_LTEXT\n"
                                             "        mov     eax, cr0\n"
                                             "        movzx   ecx, byte ptr [eax+ecx*4+8]\n"
                                             "        int     20h\n"
                                             "        dw      1, 2\n"
                                             "        ret\n"
                                             "_LTEXT  ends\n"
                                             "        end\n");
    CB_CHECK_EQ(made.run.err, "");
    CB_CHECK_EQ(code_of(made.object), "0F20C00FB64C8808CD2001000200C3");
});

CB_TEST("build_tools.the_assembler_reads_what_is_included_and_defined", [] {
    const Folder folder("included");
    std::filesystem::create_directories(folder.at / "inc");
    fs::write_text(folder.at / "inc" / "value.inc", "VALUE   equ     55h\n");
    const Assembled made = assembled(folder, "        include value.inc\n"
                                             "DATA    segment\n"
                                             "ifdef   WANTED\n"
                                             "        db      VALUE, WANTED\n"
                                             "else\n"
                                             "        db      0\n"
                                             "endif\n"
                                             "DATA    ends\n"
                                             "        end\n",
                                     {"-i=inc", "-dWANTED=7"});
    CB_CHECK_EQ(made.run.err, "");
    CB_CHECK_EQ(code_of(made.object), "5507");
});

CB_TEST("build_tools.the_assembler_returns_the_number_of_errors", [] {
    const Folder folder("errors");
    fs::write_text(folder.at / "t.obj", "old");
    const Assembled made = assembled(folder, "_TEXT   segment\n        mov     ax, nowhere\n        mov     bx, nowhere2\n_TEXT   ends\n        end\n");
    CB_CHECK_EQ(made.run.exit_code, 2);
    CB_CHECK(made.run.err.find("t.asm(2): Error! E") != std::string::npos);
    CB_CHECK(made.run.err.find("t.asm(3): Error! E") != std::string::npos);
    CB_CHECK(!std::filesystem::exists(folder.at / "t.obj"));
    CB_CHECK(tools::assemble({"-q", "none.asm"}, folder.at).exit_code != 0);
    CB_CHECK(tools::assemble({"-q", "-nosuchoption", "t.asm"}, folder.at).exit_code != 0);
});

// Many runs at once, some with errors between them: each writes what the first, alone, wrote.
CB_TEST("build_tools.assemblers_at_the_same_time_write_what_one_alone_writes", [] {
    const Folder folder("same");
    const std::string alone = assembled(folder, SIXTEEN).object;
    CB_CHECK(!alone.empty());
    std::atomic<int> same{0};
    {
        std::vector<std::jthread> threads;
        for (int t = 0; t < 8; ++t)
            threads.emplace_back([&, t] {
                for (int i = 0; i < 10; ++i) {
                    const std::string name = std::to_string(t) + ".obj";
                    if (i % 3 == 1) tools::assemble({"-q", "none.asm"}, folder.at);
                    if (tools::assemble({"-q", "-fo=" + name, "t.asm"}, folder.at).exit_code != 0) continue;
                    const Bytes bytes = fs::read_file(folder.at / name);
                    same += std::string(bytes.begin(), bytes.end()) == alone;
                }
            });
    }
    CB_CHECK_EQ(same.load(), 80);
});

}  // namespace
}  // namespace cb::build
