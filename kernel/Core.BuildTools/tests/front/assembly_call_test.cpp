// Assembler files on cl's line, and files that cl does not compile (build/front/assembly_call.hpp): what cl 1.52c, 2.0 and 4.0 do.
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "build/front/assembly_call.hpp"
#include "build/front/compile.hpp"
#include "core/testing.hpp"

using namespace cb::build::front;

namespace {

struct Done {
    int exit_code = 0;
    std::string out;
    std::vector<std::string> calls;             // MASM's lines
};

Done run(const std::vector<std::string>& arguments, Machine machine = Machine::Bits16, std::optional<int> masm = 0, std::string_view before = {}) {
    Done done;
    Host host;
    host.read = [](const std::string&) { return std::optional<std::string>("\n"); };
    host.write = [](const std::string&, const std::vector<std::uint8_t>&) { return true; };
    host.standard_folders = {"C:\\INC", "C:\\MFC"};
    host.assemble = [&](const std::vector<std::string>& given) -> std::optional<std::pair<int, std::string>> {
        std::string line;
        for (const std::string& a : given) line += (line.empty() ? "" : " ") + a;
        done.calls.push_back(line);
        return masm ? std::optional(std::pair(*masm, std::string("said by masm\n"))) : std::nullopt;
    };
    const Compiled made = compile(CommandLine::parse(arguments, machine, host.read, before), host);
    done.exit_code = made.exit_code;
    done.out = made.out;
    return done;
}
std::string call(const std::vector<std::string>& arguments) {
    const Done d = run(arguments);
    return d.calls.size() == 1 && d.exit_code == 0 ? d.calls[0] : d.out;
}

}  // namespace

CB_TEST("front_assembly_call.masm_is_started", [] {
    CB_CHECK_EQ(call({"/c", "a.asm"}), "-IC:\\INC;C:\\MFC a.asm, a.obj, NUL, NUL");
    CB_CHECK_EQ(call({"/c", "/AL", "/DX=1", "/DY", "/D", "Q", "/UZ", "/Ifoo", "/X", "/W3", "dir\\A.ASM"}), "-DX=1 -DY -DQ -Ifoo -IC:\\INC;C:\\MFC dir\\A.ASM, A.obj, NUL, NUL");
    CB_CHECK_EQ(call({"/c", "/Zi", "/MAMx", "/MA/t", "/Fo.\\sub\\", "/Fsz.lst", "a.asm"}), "-IC:\\INC;C:\\MFC -Zi -Mx -/t a.asm, .\\sub\\a.obj, z.lst, NUL");
    CB_CHECK_EQ(call({"/c", "/Zd", "/Fsx\\", "/Foq.obj", "/Tax.xyz"}), "-IC:\\INC;C:\\MFC -Zd x.xyz, q.obj, x\\x.lst, NUL");
    CB_CHECK_EQ(call({"/c", "/Fs", "/Zs", "/Ta", "a.c"}), "-IC:\\INC;C:\\MFC a.c, a.obj, a.lst, NUL");
    CB_CHECK_EQ(run({"/c", "a.asm", "b.asm"}).calls.size(), 2u);
    CB_CHECK(run({"/P", "a.asm"}).calls.empty());               // (that is C's preprocessor)
    CB_CHECK(run({"/c", "/MA", "a.asm"}).out.find("D4020") != std::string::npos);
});

CB_TEST("front_assembly_call.what_masm_says", [] {
    CB_CHECK_EQ(run({"/c", "a.asm"}).out, "said by masm\n");
    const Done wrong = run({"a.asm", "b.asm"}, Machine::Bits16, 3);
    CB_CHECK(wrong.exit_code == 2 && wrong.calls.size() == 2 && wrong.out.find("LINK") == std::string::npos);     // (the others are still made; nothing is linked)
    const Done none = run({"/c", "a.asm"}, Machine::Bits16, std::nullopt);
    CB_CHECK(none.exit_code == 2 && none.out.find("D2027 : cannot execute 'masm.exe'") != std::string::npos);
});

CB_TEST("front_assembly_call.the_same_for_ml", [] {
    const std::vector<std::string> ml = ml_arguments({"-DX", "-Ifoo", "-Ia;b", "-Zi", "-Mx", "-W2", "a.asm,", "a.obj,", "z.lst,", "NUL"});
    CB_CHECK(ml == std::vector<std::string>{"/nologo", "/c", "/Zm", "-DX", "-Ifoo", "-Zi", "/Cx", "-W2", "/Flz.lst", "/Foa.obj", "a.asm"});
    CB_CHECK(ml_arguments({"a.asm,", "a.obj,", "NUL,", "NUL"}) == std::vector<std::string>{"/nologo", "/c", "/Zm", "/Foa.obj", "a.asm"});
});

CB_TEST("front_assembly_call.files_that_are_not_compiled", [] {
    const auto said = [](const Done& d, const char* what) { return d.out.find(what) != std::string::npos; };
    const Done alone = run({"/c", "a.asm"}, Machine::Bits32);
    CB_CHECK(alone.exit_code == 0 && alone.calls.empty());
    CB_CHECK(said(alone, "D4024 : unrecognized source file type 'a.asm', object file assumed") && said(alone, "D4027 : source file 'a.asm' ignored") && said(alone, "D4021 : no action performed"));
    const Done object = run({"/c", "c.obj", "q.lib"}, Machine::Bits32);
    CB_CHECK(object.exit_code == 0 && said(object, "'c.obj' ignored") && said(object, "'q.lib' ignored") && said(object, "D4021") && !said(object, "D4024"));
    const Done small = run({"/c", "c.obj", "none.foo"});
    CB_CHECK(small.exit_code == 0 && said(small, "D4021") && !said(small, "D4024") && !said(small, "D4027"));
    const Done with_source = run({"/c", "c.obj", "a.asm"});
    CB_CHECK_EQ(with_source.out, "said by masm\n");
    CB_CHECK(said(run({"/c"}), "D2003"));
});
