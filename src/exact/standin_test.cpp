#include "exact/standin.hpp"

#include <unordered_set>

#include "core/crypto.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "core/text.hpp"
#include "formats/omf.hpp"

using namespace cb;
using namespace cb::exact;

// (CB_CHECK_EQ prints its operands, and MSVC formats a vector as a range: for buffers and lists compare with ==)
#define CB_CHECK_SAME(a, b) CB_CHECK((a) == (b))

// The fixtures in testdata/standin were assembled by hand (the generator is described in each test) and the three
// rebuilt objects are the recorded ones; each was checked by reading the result
// back: the code, the lengths of the functions, the fix-ups the linker is left with, and the external names.
//
//   base.obj   MODA: _f1 at 0 (push bp; mov bp,sp; call _ext; pop bp; ret) with a self-relative fix-up to _ext,
//              _f2 at 8 (mov ax, offset _DATA:_var; a call to _f1 the compiler filled in; ret), _f3 at 15 (ret)
//   alt.obj    the same file from another toolchain: _f2 is the program's (a far call to _far_fn, DGROUP's segment)
//   program    _f1 at 0x100, _f2 at 0x108 (9 bytes), _f3 at 0x111; load segment 0x10, DGROUP at image offset 0x1A0;
//              the loader adds the load segment at 0x10B and 0x10E

namespace {

struct Fixture {
    Bytes base = fs::read_file(testing::data_path("exact/testdata/standin/base.obj"));
    Bytes alt = fs::read_file(testing::data_path("exact/testdata/standin/alt.obj"));
    Bytes image = crypto::from_hex(text::trim(fs::read_text(testing::data_path("exact/testdata/standin/program.hex"))));
    SymbolTable symbols = {{"_ext", {SymKind::Code, 0x180}}, {"_far_fn", {SymKind::Code, 0x150}}, {"_f1", {SymKind::Code, 0x100}}};
    std::unordered_set<std::uint32_t> relocs = {0x10B, 0x10E};
    std::vector<std::uint32_t> relocations = {0x10B, 0x10E};
    std::vector<std::uint32_t> addrs = {0x100, 0x108, 0x111};

    standin::Program program() const {
        compare::Program c;
        c.dgroup = 0x1A0;
        c.loadseg = 0x10;
        c.code_base = [](std::uint32_t) { return 0u; };
        c.relocs = &relocs;
        return {image, symbols, c, relocations};
    }
};

Bytes golden(const char* name) { return fs::read_file(testing::data_path(std::string("exact/testdata/standin/") + name)); }

std::vector<std::string> names(const std::vector<formats::omf::FunctionSpan>& fns) {
    std::vector<std::string> out;
    for (const auto& f : fns) out.push_back(f.name);
    return out;
}

}  // namespace

CB_TEST("exact.standin.a_function_that_is_not_the_programs_becomes_its_bytes", [] {
    Fixture fx;
    const auto got = standin::rebuild(fx.program(), fx.base, fx.addrs, 0x112, "MODX", {});
    CB_CHECK_SAME(got.stand_ins, (std::vector<std::string>{"_f2"}));
    CB_CHECK_SAME(got.object, golden("standins.obj"));

    const formats::omf::Object o = formats::omf::read(got.object);
    // the code: _f1 as compiled (its word for the linker is still 0), _f2 the program's bytes with its two segment
    // words zeroed (the linker fills them), then _f3
    const Bytes* text = o.segments.find("_TEXT");
    CB_CHECK(text != nullptr);
    CB_CHECK_EQ(crypto::to_hex(*text), "558bece800005dc39a00000000b80000c3c3");
    const auto fns = formats::omf::functions(o, "_TEXT");
    CB_CHECK_SAME(names(fns), (std::vector<std::string>{"_f1", "_f2", "_f3"}));
    CB_CHECK_EQ(fns[1].offset, 8);
    CB_CHECK_EQ(fns[1].length, 9);
    CB_CHECK_EQ(fns[2].offset, 17);   // _f3 moved behind the longer _f2
    // the fix-ups the linker is left with: _f1's call, then the stand-in's far call's segment (an external it
    // learned from SYMBOLS by the place) and DGROUP's segment
    CB_CHECK_EQ(o.fixups.size(), 3u);
    CB_CHECK(o.fixups[0].kind == formats::omf::FixupKind::Relative && o.fixups[0].at == 4);
    CB_CHECK(o.fixups[1].kind == formats::omf::FixupKind::Base && o.fixups[1].at == 11);
    CB_CHECK(o.fixups[1].target.kind == formats::omf::Target::Kind::External && *o.fixups[1].target.name == "_far_fn");
    CB_CHECK(o.fixups[2].kind == formats::omf::FixupKind::Base && o.fixups[2].at == 14);
    CB_CHECK(o.fixups[2].target.kind == formats::omf::Target::Kind::Group);
    CB_CHECK_SAME(o.externals, (std::vector<std::string>{"_ext", "_far_fn"}));
});

CB_TEST("exact.standin.another_toolchains_function_is_taken_before_the_programs_bytes", [] {
    Fixture fx;
    const std::vector<Bytes> alts = {fx.alt};
    const auto got = standin::rebuild(fx.program(), fx.base, fx.addrs, 0x112, "MODX", alts);
    CB_CHECK(got.stand_ins.empty());
    CB_CHECK_SAME(got.object, golden("from_alt.obj"));
    const formats::omf::Object o = formats::omf::read(got.object);
    // _f2 came from alt.obj with its names renumbered: its far call's external is _far_fn, number 2 here (1 there)
    CB_CHECK_EQ(o.fixups.size(), 3u);
    CB_CHECK(o.fixups[1].kind == formats::omf::FixupKind::Pointer && o.fixups[1].at == 9);
    CB_CHECK(*o.fixups[1].target.name == "_far_fn");
    CB_CHECK_SAME(o.externals, (std::vector<std::string>{"_ext", "_far_fn"}));
});

CB_TEST("exact.standin.the_last_function_may_be_followed_by_zeros_the_module_does_not_own", [] {
    Fixture fx;
    // the code ends one byte later than the last function does, and that byte is a zero: not the module's
    const auto got = standin::rebuild(fx.program(), fx.base, fx.addrs, 0x113, "MODX", {});
    CB_CHECK_SAME(got.stand_ins, (std::vector<std::string>{"_f2"}));
    CB_CHECK_SAME(got.object, golden("tail.obj"));
});

CB_TEST("exact.standin.no_title_keeps_the_modules_names", [] {
    Fixture fx;
    const auto got = standin::rebuild(fx.program(), fx.base, fx.addrs, 0x112, std::nullopt, {});
    // the same module but for its THEADR, which is the compiler's ("MODA", not "MODX")
    const auto records = formats::omf::records(got.object);
    CB_CHECK_EQ(records.at(0).type, 0x80);
    CB_CHECK_EQ(std::string(as_text(records.at(0).payload.subspan(1))), "MODA");
    const Bytes standins = golden("standins.obj");   // (the records are views of it: it has to live as long as they are read)
    const auto renamed = formats::omf::records(standins);
    CB_CHECK_EQ(std::string(as_text(renamed.at(0).payload.subspan(1))), "MODX");
});

CB_TEST("exact.standin.the_input_must_agree_with_itself", [] {
    Fixture fx;
    // three functions compiled, two places
    CB_CHECK_THROWS_AS(FormatError, (void)standin::rebuild(fx.program(), fx.base, std::vector<std::uint32_t>{0x100, 0x108}, 0x112, "MODX", {}));
    // a stand-in's far call to a place SYMBOLS has no name for
    Fixture nameless;
    nameless.symbols.erase("_far_fn");
    CB_CHECK_THROWS_AS(FormatError, (void)standin::rebuild(nameless.program(), nameless.base, nameless.addrs, 0x112, "MODX", {}));
    // a module that is not one
    CB_CHECK_THROWS_AS(Error, (void)standin::rebuild(fx.program(), Bytes{0x80, 0x01}, fx.addrs, 0x112, "MODX", {}));
});
