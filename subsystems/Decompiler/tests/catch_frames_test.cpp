// Tests of decompile/catch_frames.hpp: a program of Visual C++ 4.0 whose catches are shown as markers (testdata/native_cpp/handlers.cpp), and the statement
// written from what the decompiler makes of those.
#include "decompile/catch_frames.hpp"

#include <algorithm>
#include <format>
#include <string>
#include <variant>
#include <vector>

#include "core/arena.hpp"
#include "core/crypto.hpp"
#include "core/fs.hpp"
#include "core/testing.hpp"
#include "formats/pe.hpp"
#include "l2/ir.hpp"

namespace catches = cb::decompile::catches;
namespace ir = cb::translate::ir;
namespace pe = cb::formats::pe;
using catches::Va;
using ir::Node;
using std::string;

namespace {

struct Built {
    const char* name;
    std::vector<Va> functions;   // value_or, fill, count, Door::open, steps, noted
    std::uint32_t code;          // what the markers' code comes to (CRC-32): run through the decompiler, each catch came out of it in its place
};
const std::vector<Built> kBuilds{{"handlers_vc4_O2", {0x4010E0, 0x401180, 0x401200, 0x401310, 0x4013C0, 0x4014B0}, 0x30264C30},
                                 {"handlers_vc4_Od", {0x4010D8, 0x4011A2, 0x401226, 0x401359, 0x401433, 0x40153C}, 0x8D27C2C7}};

// A function's L2 as the decompiler makes it of a shown frame, and what is made of that as text: `try{a();}catch(int){b=2;}return r;`.
struct Made {
    cb::Arena arena;
    catches::Frame frame;
    Node* function = nullptr;

    explicit Made(const char* decorated = ".H", std::uint32_t adjectives = 0, std::size_t handlers = 1) {
        cb::symbols::cpp_eh::TryBlock t;
        for (std::size_t k = 0; k < handlers; ++k) {
            cb::symbols::cpp_eh::Handler h;
            h.adjectives = adjectives;
            h.type = h.decorated = decorated;
            t.handlers.push_back(h);
        }
        frame.tries.push_back(t);
        frame.markers.push_back({.enters = true, .block = 0, .cell = 0x500000});
        frame.markers.push_back({.enters = false, .block = 0, .cell = 0x500100});
    }
    Node* name(const string& s, ir::SymKind kind = ir::SymKind::Local) {
        return ir::make(arena, ir::Name{ir::make_sym(kind, s, std::nullopt, false, ir::i32_type())}, ir::i32_type());
    }
    Node* number(std::int64_t v) {
        ir::Lit l;
        l.value = v;
        return ir::make(arena, std::move(l), ir::i32_type());
    }
    Node* say(Node* x) {
        ir::ExprStmt s;
        s.expr = x;
        return ir::make(arena, std::move(s));
    }
    Node* set(const string& to, Node* v) {
        ir::Assign a;
        a.target = name(to);
        a.value = v;
        return say(ir::make(arena, std::move(a), ir::i32_type()));
    }
    Node* call(const string& to, std::vector<Node*> args = {}) {
        ir::Call c;
        c.target = name(to, ir::SymKind::Function);
        c.args = std::move(args);
        return say(ir::make(arena, std::move(c), ir::i32_type()));
    }
    Node* begins() { return set("xRam00500000", number(1)); }
    Node* ends() { return set("xRam00500100", number(0)); }
    Node* asks(std::vector<Node*> caught, std::vector<Node*> tried, std::size_t handler = 0) {   // `if (iRam00500004 != 0) { caught } else { tried }`
        ir::Binary b;
        b.op = "!=";
        b.left = name(std::format("iRam{:08x}", 0x500004 + 8 * handler));
        b.right = number(0);
        ir::If i;
        i.cond = ir::make(arena, std::move(b), ir::i32_type());
        i.then = std::move(caught);
        i.orelse = std::move(tried);
        return ir::make(arena, std::move(i));
    }
    Node* returns(const string& v) {
        ir::Return r;
        r.expr = name(v);
        return ir::make(arena, std::move(r));
    }

    string written(std::vector<Node*> body) {
        ir::MethodDecl m;
        m.body = std::move(body);
        function = ir::make(arena, std::move(m));
        const catches::Writing with{.arena = arena,
                                    .type = [](const cb::symbols::cpp_eh::Handler& h) { return h.type.empty() ? ir::TypeP() : ir::i32_type(); },
                                    .throws = [](const Node& c) { return ir::get<ir::Name>(ir::get<ir::Call>(&c)->target)->sym->name != "gone"; }};
        const string why = catches::write(function, frame, with);
        return (why.empty() ? "" : "[" + why + "]") + text(ir::statements(ir::get<ir::MethodDecl>(function)->body));
    }
    static string text(const std::vector<Node*>& list) {
        string out;
        for (Node* n : list) out += text(n);
        return out;
    }
    static string text(Node* n) {
        if (n == nullptr) return "";
        if (const auto* s = ir::get<ir::ExprStmt>(n)) return text(s->expr) + ";";
        if (const auto* a = ir::get<ir::Assign>(n)) return text(a->target) + "=" + text(a->value);
        if (const auto* nm = ir::get<ir::Name>(n)) return nm->sym->name;
        if (const auto* l = ir::get<ir::Lit>(n)) return std::to_string(std::get<std::int64_t>(l->value));
        if (const auto* c = ir::get<ir::Call>(n)) return text(c->target) + "(" + text(c->args) + ")";
        if (const auto* b = ir::get<ir::Binary>(n)) return text(b->left) + b->op + text(b->right);
        if (const auto* u = ir::get<ir::Unary>(n)) return u->op + text(u->x);
        if (const auto* as = ir::get<ir::Cast>(n)) return text(as->x);
        if (const auto* r = ir::get<ir::Return>(n)) return "return " + text(r->expr) + ";";
        if (const auto* g = ir::get<ir::Goto>(n)) return "goto " + g->label.value_or("") + ";";
        if (ir::is<ir::Continue>(n)) return "continue;";
        if (const auto* lb = ir::get<ir::Labeled>(n)) return lb->label.value_or("") + ":" + text(ir::statements(lb->body));
        if (const auto* block = ir::get<ir::Block>(n)) return text(block->stmts);
        if (const auto* i = ir::get<ir::If>(n)) return "if(" + text(i->cond) + "){" + text(ir::statements(i->then)) + "}else{" + text(ir::statements(i->orelse)) + "}";
        if (const auto* w = ir::get<ir::While>(n)) return "while(" + text(w->cond) + "){" + text(ir::statements(w->body)) + "}";
        if (const auto* t = ir::get<ir::Try>(n)) {
            string out = "try{" + text(t->body) + "}";
            for (Node* c : t->catches) out += string("catch(") + (ir::get<ir::Catch>(c)->types.empty() ? "..." : "int") + "){" + text(ir::get<ir::Catch>(c)->body) + "}";
            return out;
        }
        return "?";
    }
};

}  // namespace

CB_TEST("decompile.catch_frames.the_catches_of_visual_cpp_4_are_shown_as_markers", [] {
    for (const Built& b : kBuilds) {
        cb::fs::ScopedTempDir dir("catches");
        const pe::Image image = pe::Image::open(cb::testing::data_path(string("decompile/testdata/native_cpp/") + b.name + ".exe"));
        const catches::Shown s = catches::show(image, b.functions, dir.path());
        CB_CHECK(s.refused.empty());
        CB_CHECK_EQ(s.frames.size(), std::size_t{6});
        CB_CHECK_EQ(s.handlers.size(), std::size_t{7});   // (count has two)
        CB_CHECK_EQ(s.memory, Va{0x500000});
        for (const auto& [va, f] : s.frames) CB_CHECK(f.markers.size() == 2 && f.markers[0].enters && !f.markers[1].enters);
        CB_CHECK_EQ(s.frames.at(b.functions[2]).tries[0].handlers.size(), std::size_t{2});
        CB_CHECK_EQ(s.lines.back(), string("F\t510000\tcodebreaker_try_keeps\t4"));
        const cb::Bytes all = cb::fs::read_file(dir.path() / "catches.bin");
        const string& last = s.lines[s.lines.size() - 2];
        const std::size_t size = static_cast<std::size_t>(std::stoull(last.substr(last.rfind('\t') + 1), nullptr, 16));
        CB_CHECK_EQ(cb::crypto::crc32(cb::ByteView(all).last(size)), b.code);
    }
});

// The tables of a newer compiler name what it keeps elsewhere: its functions are left to what reads those.
CB_TEST("decompile.catch_frames.a_newer_compilers_functions_are_left_alone", [] {
    cb::fs::ScopedTempDir dir("catches");
    const pe::Image image = pe::Image::open(cb::testing::data_path("decompile/testdata/native_cpp/catches_x86_O2.exe"));
    std::vector<Va> functions;
    for (Va va = 0x401000; va < 0x401400; va += 0x10) functions.push_back(va);
    const catches::Shown s = catches::show(image, functions, dir.path());
    CB_CHECK(s.frames.empty() && s.handlers.empty() && s.lines.empty());
});

CB_TEST("decompile.catch_frames.the_code_behind_a_catch_follows_the_statement", [] {
    Made m;
    CB_CHECK_EQ(m.written({m.begins(), m.asks({m.set("b", m.number(2))}, {m.call("a"), m.ends()}), m.call("log"), m.returns("b")}), string("try{a();}catch(int){b=2;}log();return b;"));
});

CB_TEST("decompile.catch_frames.a_catch_that_leaves_leaves_the_rest_to_the_try", [] {
    Made m;
    CB_CHECK_EQ(m.written({m.begins(), m.asks({m.returns("b")}, {}), m.call("a"), m.ends(), m.call("log"), m.returns("c")}), string("try{a();}catch(int){return b;}log();return c;"));
    Made two(".H", 0, 2);   // one that goes round the loop, one that returns (count in handlers.cpp)
    Node* round = ir::make(two.arena, ir::Continue{});
    CB_CHECK_EQ(two.written({two.begins(), two.asks({two.set("b", two.number(1)), round}, {two.asks({two.returns("c")}, {two.call("a"), two.ends(), two.call("log")}, 1)})}),
                string("try{a();}catch(int){b=1;continue;}catch(int){return c;}log();"));
});

// What only the `try` goes on to is not the catch's too: a call that may throw is not put into the `try` either.
CB_TEST("decompile.catch_frames.a_catch_passes_by_what_only_the_try_goes_on_to", [] {
    Made m;
    CB_CHECK_EQ(m.written({m.begins(), m.asks({m.set("b", m.number(2))}, {m.call("a"), m.ends(), m.call("log")}), m.call("more"), m.returns("b")}),
                string("try{a();}catch(int){b=2;goto after_catch;}log();after_catch:more();return b;"));
    Made r;   // ... and where a `return` is all there is behind it, that
    CB_CHECK_EQ(r.written({r.begins(), r.asks({r.set("b", r.number(2))}, {r.call("a"), r.ends(), r.call("log")}), r.returns("b")}), string("try{a();}catch(int){return 2;}log();return b;"));
    Made h;   // (nothing can be thrown there)
    CB_CHECK_EQ(h.written({h.begins(), h.asks({h.set("b", h.number(2))}, {h.call("a"), h.ends(), h.set("c", h.number(3)), h.call("gone")}), h.returns("b")}),
                string("try{a();c=3;gone();}catch(int){b=2;}return b;"));
});

CB_TEST("decompile.catch_frames.the_object_caught_is_named", [] {
    Made m;
    CB_CHECK_EQ(m.written({m.begins(), m.set("v", m.name("iRam00500008")), m.asks({m.call("log", {m.name("v")})}, {m.call("a"), m.ends()}), m.returns("b")}),
                string("try{a();}catch(int){log(exception);}return b;"));
    Made r(".?AVTrouble@@", 8);   // by reference: its address
    CB_CHECK_EQ(r.written({r.begins(), r.asks({r.call("log", {r.name("iRam00500008")})}, {r.call("a"), r.ends()}), r.returns("b")}), string("try{a();}catch(int){log(&exception);}return b;"));
});

// What keeps a local in the frame is no call of the program.
CB_TEST("decompile.catch_frames.what_keeps_a_local_is_gone", [] {
    Made m;
    CB_CHECK_EQ(m.written({m.begins(), m.asks({m.call("codebreaker_try_keeps", {m.name("at")}), m.call("log", {m.name("at")})}, {m.call("a"), m.ends()}), m.returns("b")}),
                string("try{a();}catch(int){log(at);}return b;"));
});

// Nothing is written that would not do the same: code that throws after the end of a `try` inside a loop of it, say. The catches are taken out then, and it is said.
CB_TEST("decompile.catch_frames.a_statement_that_would_do_another_thing_is_not_written", [] {
    Made m;
    ir::While w;
    w.cond = m.name("c");
    w.body = std::vector<Node*>{m.call("a"), m.ends(), m.call("log")};
    Node* loop = ir::make(m.arena, std::move(w));
    const string s = m.written({m.begins(), m.asks({m.set("b", m.number(2))}, {loop}), m.returns("b")});
    CB_CHECK_EQ(s, string("[code after the end of a try would stand in it]if(0!=0){b=2;}else{while(c){a();log();}}return b;"));
});
