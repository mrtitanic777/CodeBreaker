// The command line of the resource compiler and the binding into a 16-bit program. The bytes are those Microsoft's RC 3.11 makes of the same small
// program, which was written by hand: three segments (code, code on call, data) and no resources.
#include "build/rc/command.hpp"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/testing.hpp"

namespace rc = cb::build::rc;

namespace {

constexpr std::string_view kProgram =
    "4d5a0000000000000000000000000000000000000000000040000000000000000000000000000000000000000000000000000000000000000000000040000000"
    "4e45053c5f000200000000000a0303000002000401000100000003000300000007004000580058005e005e00a100000000000400000002000000000000000a03"
    "0b000a00101d0a000d001b00101d1b0010000400510c2000034f574e00000000000474696e7900000000000000000000656e74727920636f6465010003020000"
    "010000000000000000000000000000006469736361726461626c652c206c6f61646564206f6e2063616c6c010003020000010000000000000000000000000000"
    "64617461000000000000000000000000";
constexpr std::string_view kBound =
    "4d5a0000000000000000000000000000000000000000000040000000000000000000000000000000000000000000000000000000000000000000000040000000"
    "4e45053c9c00020000000000020303000002000401000100000003000300000007004000580095009b009b00de000000000004000000020810000e0000000a03"
    "12000a00501d0a001e001b00101d1b0016002000510c20000400048001000000000021000100301c0180000000000a8002000000000022000100300c01800000"
    "00001a000100700c3800000000000000044e414d45034f574e00000000000474696e790000000000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000656e74727920636f646501000302000001000000000000000000000000000000"
    "00000000000000000000000000000000000000000000000000000000000000006461746100000000000000000000000000000000000000000000000000000000"
    "00000000000000000000000000000000000000000000000000000000000000007072656c6f616400000000000000000000000000000000000000000000000000"
    "00000000000000000000000000000000000000000000000000000000000000006469736361726461626c652c206c6f61646564206f6e2063616c6c0100030200"
    "00010000000000000000000000000000000000008000010061000000000000006f6e2063616c6c000000000000000000";
constexpr std::string_view kKept =
    "4d5a0000000000000000000000000000000000000000000040000000000000000000000000000000000000000000000000000000000000000000000040000000"
    "4e45053c9c000200000000000a0303000002000401000100000003000300000007004000580095009b009b00de00000000000400000002000000000000000003"
    "0f000a00501d0a0011001b00101d1b0014000400510c20000400048001000000000015000100301c0180000000000a8002000000000016000100300c01800000"
    "000017000100700c3800000000000000044e414d45034f574e00000000000474696e7900000000000000000000000000656e74727920636f6465010003020000"
    "010000000000000000000000000000006469736361726461626c652c206c6f61646564206f6e2063616c6c010003020000010000000000000000000000000000"
    "64617461000000000000000000000000000000008000010061000000000000006f6e2063616c6c0000000000000000007072656c6f6164000000000000000000";
constexpr std::string_view kAlone =
    "4d5a0000000000000000000000000000000000000000000040000000000000000000000000000000000000000000000000000000000000000000000040000000"
    "4e45053c5f00020000000000220303000002000401000100000003000300000007004000580058005e005e00a100000000000400000002080c000a0000000a03"
    "0e000a00501d0a0016001b00101d1b0012002000510c2000034f574e00000000000474696e790000000000000000000000000000000000000000000000000000"
    "0000000000000000000000000000000000000000000000000000000000000000656e74727920636f646501000302000001000000000000000000000000000000"
    "00000000000000000000000000000000000000000000000000000000000000006461746100000000000000000000000000000000000000000000000000000000"
    "00000000000000000000000000000000000000000000000000000000000000006469736361726461626c652c206c6f61646564206f6e2063616c6c0100030200"
    "0001000000";

cb::Bytes from_hex(std::string_view s) {
    const auto digit = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    cb::Bytes out;
    for (std::size_t i = 0; i + 1 < s.size(); i += 2) out.push_back(static_cast<std::uint8_t>(digit(s[i]) * 16 + digit(s[i + 1])));
    return out;
}

// A folder in memory.
struct Folder {
    std::map<std::string, cb::Bytes> files;
    int exit_code = 0;

    std::string run(const std::vector<std::string>& arguments, bool is_32 = false) {
        const rc::Host host{[this](const std::string& name) -> std::optional<cb::Bytes> {
                                const auto at = files.find(name);
                                return at == files.end() ? std::nullopt : std::optional(at->second);
                            },
                            [this](const std::string& name, cb::ByteView bytes) {
                                files[name] = cb::Bytes(bytes.begin(), bytes.end());
                                return true;
                            },
                            {"inc"}};
        rc::Ran ran = rc::run_command(arguments, is_32, host);
        exit_code = ran.exit_code;
        return ran.out;
    }
};

Folder with_program() {
    Folder f;
    f.files["a.exe"] = from_hex(kProgram);
    f.files["a.rc"] = cb::to_bytes("1 RCDATA { \"on call\" }\r\nname RCDATA PRELOAD { \"preload\" }\r\n1 MENU { MENUITEM \"a\", 1 }\r\n");
    return f;
}

constexpr std::string_view kEntryWarning = "RC: warning RW4002: Entry point segment 1 set to PRELOAD\n";

}  // namespace

CB_TEST("rc.resources_go_into_a_program", [] {
    Folder f = with_program();
    CB_CHECK_EQ(f.run({"a.rc", "a.exe"}), kEntryWarning);
    CB_CHECK(f.files.at("a.exe") == from_hex(kBound));
    // (what was there goes, in the .res file as well as in the program)
    f.files["b.res"] = {};
    f.run({"b.res", "a.exe"});
    f.run({"a.res", "a.exe"});
    CB_CHECK(f.files.at("a.exe") == from_hex(kBound));
});

CB_TEST("rc.the_switches_for_a_program", [] {
    Folder f = with_program();
    f.run({"-k", "/T", "-30", "a.rc"});
    CB_CHECK(f.files.at("a.exe") == from_hex(kKept));
    f = with_program();
    CB_CHECK_EQ(f.run({"-m", "a.exe"}), kEntryWarning);
    CB_CHECK(f.files.at("a.exe") == from_hex(kAlone));
});

CB_TEST("rc.a_program_stays_as_it_was_after_a_fault", [] {
    Folder f = with_program();
    CB_CHECK_EQ(f.run({"a.res", "a.exe"}), "RC : fatal error RW1024: Couldn't open A.RES\n");
    f.files["bad.rc"] = cb::to_bytes("1 RCDATA FOO\n");
    CB_CHECK_EQ(f.run({"bad.rc", "a.exe"}), "BAD.RC(1) : error RW2002: BEGIN expected in RCData\n");
    CB_CHECK(f.exit_code != 0 && !f.files.contains("bad.res"));
    CB_CHECK(f.files.at("a.exe") == from_hex(kProgram));
    CB_CHECK_EQ(f.run({"a.rc", "none.exe"}), "RC : fatal error RW1030: none.exe: Unable to open\n");
    f.files["no.exe"] = cb::Bytes(200);
    CB_CHECK_EQ(f.run({"a.res", "no.exe"}), "RC : fatal error RW1030: no.exe: File not created by LINK\n");
    constexpr std::size_t kEnd = 0x104;                  // (of the last segment)
    for (std::size_t size = 0x40; size < kEnd; size += 7) {     // (a program that ends too early)
        f.files["cut.exe"] = from_hex(kProgram);
        f.files["cut.exe"].resize(size);
        f.run({"a.res", "cut.exe"});
        CB_CHECK(f.exit_code != 0);
    }
});

CB_TEST("rc.where_files_are_and_what_they_are_called", [] {
    Folder f;
    f.files["sub/s.rc"] = cb::to_bytes("#include \"n.h\"\n1 RCDATA { N, M }\n2 RCDATA d.bin\n");
    f.files["inc/n.h"] = cb::to_bytes("#define N 7\n");
    f.files["inc/d.bin"] = cb::to_bytes("data");
    CB_CHECK_EQ(f.run({"/dM=8", "sub/s.rc"}, true), "");
    CB_CHECK(f.files.contains("sub/s.res"));
    CB_CHECK_EQ(f.run({"/v", "/d", "M=8", "/l", "0x407", "/foq.res", "sub/s"}, true), "Creating Q.RES\nWriting RCDATA:1,\tlang:0x407,\tsize 4\nWriting RCDATA:2,\tlang:0x407,\tsize 4\n");
    CB_CHECK(f.files.contains("q.res"));
    CB_CHECK_EQ(f.run({"/x", "/dM=8", "sub/s.rc"}, true), "sub/S.RC(1) : fatal error RC1015: cannot open include file 'n.h'.\n");
});

CB_TEST("rc.what_is_wrong_with_the_command_line", [] {
    Folder f = with_program();
    CB_CHECK_EQ(f.run({"/NOLOGO", "-r", "a.rc"}), "");
    CB_CHECK_EQ(f.run({"-l407", "a.rc"}), "RC : fatal error RW1006: Invalid switch: -407.\n");
    CB_CHECK_EQ(f.run({"/nologo", "a.rc"}, true), "RC : fatal error RC1106: invalid option: /nologo\n");
    CB_CHECK_EQ(f.run({"/xk", "a.rc"}, true), "RC : fatal error RC1106: invalid option: -k\n");
    CB_CHECK_EQ(f.run({"a.rc", "a.exe"}, true), "RC : fatal error RC1107: invalid usage; use RC /? for Help\n");
    CB_CHECK_EQ(f.run({"/l", "zz", "a.rc"}, true), "RC : fatal error RC1203: invalid hexadecimal default language ID specified\n");
    CB_CHECK_EQ(f.run({"none"}, true), "RC : fatal error RC1110: could not open NONE.RC\n");
    CB_CHECK(f.exit_code != 0);
    CB_CHECK(f.run({"-r", "-k", "a.rc"}).starts_with("RC : warning RW4001:"));
    CB_CHECK_EQ(f.exit_code, 0);
    CB_CHECK(f.run({"/c", "932", "a.rc"}, true).find("not done") != std::string::npos);
    CB_CHECK(f.exit_code != 0);
});
