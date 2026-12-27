// build/l2cc/measure.hpp: a build's function measured through L2 against the text the build compiled -- the same object when the
// text is the tree's (with the build's own head), rewritten when the build's text says something else.
#include "build/l2cc/measure.hpp"

#include "core/arena.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "l2/l2.hpp"
#include "l2/native_l2.hpp"

namespace stdfs = std::filesystem;
namespace ir = cb::translate::ir;
namespace l2cc = cb::build::l2cc;
namespace x86cc = cb::build::x86cc;

namespace {

std::string mt_replace(std::string s, const std::string& from, const std::string& to) {
    const std::size_t at = s.find(from);
    if (at != std::string::npos) s.replace(at, from.size(), to);
    return s;
}

}  // namespace

CB_TEST("build.l2cc.measure_compares_the_tree_with_what_the_build_compiled", [] {
    if (!x86cc::available()) return;
    cb::Arena arena;
    const ir::TypeP i32 = ir::prim_type(ir::Prim::I32);
    const ir::SymP a = ir::make_sym(ir::SymKind::Param, "a", std::nullopt, false, i32);
    ir::Node* name = ir::make(arena, ir::Name{.sym = a}, i32);
    ir::Node* sum = ir::make(arena, ir::Binary{.op = "+", .left = name, .right = ir::make(arena, ir::Lit{.value = std::int64_t{1}}, i32)}, i32);
    ir::Node* body = ir::make(arena, ir::Block{.stmts = {ir::make(arena, ir::Return{.expr = sum})}});
    ir::Node* f = ir::make(arena, ir::MethodDecl{.sym = ir::make_sym(ir::SymKind::Function, "f"), .name = "f", .kind = "function",
                                                 .params = {ir::make(arena, ir::Param{.sym = a, .type = i32})}, .ret = i32, .body = body});
    const std::string text = cb::translate::native_l2::Library::builtin().function(cb::translate::l2::to_json(*f));
    CB_CHECK(text.find("a + 1") != std::string::npos);
    const std::string header = "typedef int int4;\n";
    const std::vector<std::string> flags = {"-bt=nt", "-zq"};
    const stdfs::path folder = cb::testing::work_path("l2cc-measure-test");
    l2cc::BuiltFunction same{.name = "f", .tree = f, .tree_text = text, .passed_text = text, .text = text, .flags = flags};
    l2cc::BuiltFunction headed = same;   // (the build's own head: its statements are the tree's)
    headed.text = mt_replace(text, "f(", "__cdecl f(");
    l2cc::BuiltFunction rewritten = same;   // (the build compiled something else: not the tree's code)
    rewritten.text = mt_replace(text, "a + 1", "a + 2");
    const l2cc::Measured m = l2cc::measure(x86cc::Target::i386, header, {same, headed, rewritten}, folder, {}, {});
    CB_CHECK_EQ(m.same, std::size_t{2});
    CB_CHECK_EQ(m.own_heads, std::size_t{1});
    CB_CHECK_EQ(m.different, std::size_t{0});
    CB_CHECK_EQ(m.rewritten.size(), std::size_t{1});
    CB_CHECK(m.rewritten.contains("statements, by the build's text passes"));
    CB_CHECK(l2cc::report("t.dll", m).find("2 the same, 0 different") != std::string::npos);
    std::error_code ec;
    stdfs::remove_all(folder, ec);
});
