// The corpus of docs/design/compiler-tools.md, "Compiling from L2", step 5: every function of the decompiler's L2 documents of lz32.dll (32-bit) and lzexpand.dll
// (16-bit), compiled both ways -- the C back end's text of the document, and the document's tree through x86cc's front end -- and
// the objects compared byte for byte. Each function is one of: the same, declined by the lowering (with what it declined), not
// compiled by the text path either, or different (a bug; never accepted). CB_L2CC_KEEP=1 keeps the folders of those that differ;
// CB_L2CC_ROUNDS=n times each compile as the best of n.
#include <algorithm>
#include <chrono>
#include <functional>
#include <iostream>
#include <map>
#include <set>

#include "build/l2cc/l2cc.hpp"
#include "core/arena.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/json.hpp"
#include "core/testing.hpp"
#include "core/testing_work.hpp"
#include "core/text.hpp"
#include "decompile/c_text.hpp"
#include "decompile/c_text_internal.hpp"
#include "l2/backends/c.hpp"
#include "l2/l2.hpp"
#include "l2/native_l2.hpp"

namespace stdfs = std::filesystem;
namespace ir = cb::translate::ir;
namespace l2cc = cb::build::l2cc;
namespace x86cc = cb::build::x86cc;

namespace {

struct Doc {
    cb::Json json;
    std::string name;
    std::string text;         // the C back end's
    std::string definition;   // ... with the statements left out
    std::string refused;      // why the back end did not write it
};

// How many locals a document declares (the C back end writes one line for each, then an empty line).
std::size_t locals_in(const cb::Json& j) {
    std::size_t n = 0;
    if (j.is_object()) {
        if (j.value("node", "") == "Local") ++n;
        for (const auto& [_, v] : j.items()) n += locals_in(v);
    } else if (j.is_array()) {
        for (const auto& v : j) n += locals_in(v);
    }
    return n;
}

// The definition's text without its statements: through the `{` and the declarations of its `locals` locals (that many lines,
// then an empty one), then `}`. Empty when the text is not laid out so.
std::string definition_of(const std::string& text, std::size_t locals) {
    const auto lines = cb::text::lines(text);
    std::string out;
    std::size_t i = 0;
    for (; i < lines.size(); ++i) {
        out += std::string(lines[i]) + "\n";
        if (cb::text::trim(lines[i]) == "{") break;
    }
    if (i == lines.size()) return "";
    if (locals == 0) return out + "}\n";
    if (i + locals + 1 >= lines.size() || !cb::text::trim(lines[i + locals + 1]).empty()) return "";
    for (std::size_t k = i + 1; k <= i + locals; ++k) out += std::string(lines[k]) + "\n";
    return out + "}\n";
}

// The bytes a type of the documents takes (a near or flat pointer `pointer_bytes`); nothing for one it cannot tell.
std::optional<std::size_t> size_of(const cb::Json& type, std::size_t pointer_bytes) {
    const std::string kind = type.value("kind", "");
    if (kind == "ptr" || kind == "fnptr") return type.value("space", "") == "far" ? 4 : pointer_bytes;
    if (kind == "record") return type.contains("size") ? std::optional<std::size_t>(type["size"].get<std::size_t>()) : std::nullopt;
    if (kind == "class") return cb::translate::backends::c::scalar_size(type.value("name", ""));
    static const std::map<std::string, std::size_t> prims = {{"i8", 1}, {"u8", 1}, {"char", 1}, {"bool", 1}, {"i16", 2}, {"u16", 2},
                                                             {"i32", 4}, {"u32", 4}, {"f32", 4}, {"i64", 8}, {"u64", 8}, {"f64", 8}};
    const auto it = prims.find(kind);
    return it == prims.end() ? std::nullopt : std::optional<std::size_t>(it->second);
}

void records_in(const cb::Json& j, std::vector<cb::Json>& out, std::set<std::string>& seen) {
    if (j.is_object()) {
        if (j.value("kind", "") == "record" && j.contains("name") && j.contains("fields") && seen.insert(j["name"].get<std::string>()).second)
            out.push_back(j);
        for (const auto& [_, v] : j.items()) records_in(v, out, seen);
    } else if (j.is_array()) {
        for (const auto& v : j) records_in(v, out, seen);
    }
}

// The structures the documents' types name, declared with their fields at their offsets (the gaps as bytes): what a module's
// header would say of them, the same for both ways of compiling.
std::string structures(const std::vector<cb::Json>& docs, const cb::translate::native_l2::Library& lib, std::size_t pointer_bytes) {
    std::vector<cb::Json> records;
    std::set<std::string> seen;
    for (const cb::Json& d : docs) records_in(d, records, seen);
    std::string forward, bodies;
    for (const cb::Json& r : records) {
        const std::string name = r["name"].get<std::string>();
        forward += "typedef struct " + name + " " + name + ";\n";
        std::vector<cb::Json> fields(r["fields"].begin(), r["fields"].end());
        std::sort(fields.begin(), fields.end(), [](const cb::Json& a, const cb::Json& b) { return a.value("offset", 0) < b.value("offset", 0); });
        std::string body = "struct " + name + " {\n";
        std::size_t at = 0;
        bool ok = true;
        for (const cb::Json& f : fields) {
            const std::size_t offset = f.value("offset", 0);
            const auto size = size_of(f["type"], pointer_bytes);
            if (!size || offset < at) {
                ok = false;
                break;
            }
            if (offset > at) body += "  uint1 gap_" + std::to_string(at) + "[" + std::to_string(offset - at) + "];\n";
            body += "  " + lib.type_text(f["type"], f.value("name", "")) + ";\n";
            at = offset + *size;
        }
        const std::size_t size = r.value("size", at);
        if (!ok || size < at) continue;
        if (size > at) body += "  uint1 gap_" + std::to_string(at) + "[" + std::to_string(size - at) + "];\n";
        bodies += body + "};\n";
    }
    return forward + bodies;
}

// The globals the trees name, with their declarations (the first type each is read as).
void globals_in(const cb::Json& j, std::map<std::string, std::string>& out) {
    if (j.is_object()) {
        if (j.value("node", "") == "Name" && j.contains("sym") && j["sym"].value("kind", "") == "global" && j.contains("type")) {
            const std::string name = j["sym"].value("name", "");
            if (!out.contains(name)) out[name] = cb::translate::native_l2::Library::builtin().type_text(j["type"], name);
        }
        for (const auto& [_, v] : j.items()) globals_in(v, out);
    } else if (j.is_array()) {
        for (const auto& v : j) globals_in(v, out);
    }
}

// The functions a tree calls by name, with how many arguments (a call that disagrees with another of the same name: SIZE_MAX).
void calls_in(const cb::Json& j, std::map<std::string, std::size_t>& out) {
    if (j.is_object()) {
        if (j.value("node", "") == "Call" && j.contains("target") && j["target"].value("node", "") == "Name") {
            const std::string name = j["target"]["sym"].value("name", "");
            const std::size_t n = j.contains("args") ? j["args"].size() : 0;
            const auto [it, added] = out.emplace(name, n);
            if (!added && it->second != n) it->second = SIZE_MAX;
        }
        for (const auto& [_, v] : j.items()) calls_in(v, out);
    } else if (j.is_array()) {
        for (const auto& v : j) calls_in(v, out);
    }
}

struct Tally {
    std::size_t same = 0, different = 0, text_fails = 0, writer_refuses = 0;
    std::map<std::string, std::size_t> refused;    // why the C back end did not write it, how many
    std::map<std::string, std::size_t> declined;   // what, how many functions
    std::vector<std::string> differing;
    double l2_ms = 0, text_ms = 0;   // the compiles of the functions that are the same, each way
    std::size_t types_made = 0, types_read = 0;   // their casts' types: made from the tree, read from text
};

// The header a function of the corpus is compiled with (the same both ways).
using HeaderFor = std::function<std::string(const cb::Json& doc)>;

void run_corpus(const std::string& id, const std::string& jsonl, x86cc::Target target, const HeaderFor& header_for,
                const std::vector<std::string>& args, Tally& t) {
    const cb::translate::native_l2::Library lib = cb::translate::native_l2::Library::builtin();
    std::vector<Doc> docs;
    const std::string corpus = cb::fs::read_text(cb::testing::data_path(jsonl));
    for (const std::string_view line : cb::text::lines(corpus)) {
        if (cb::text::trim(line).empty()) continue;
        Doc d;
        d.json = cb::json::parse(line);
        d.name = d.json.value("name", "");
        try {
            d.text = lib.function(d.json);
            d.definition = definition_of(d.text, locals_in(d.json));
        } catch (const std::exception& e) {
            d.refused = e.what();
        }
        docs.push_back(std::move(d));
    }
    const stdfs::path base = cb::testing::work_path("l2cc-corpus") / id;
    std::error_code ec;
    stdfs::remove_all(base, ec);
    const bool keep = cb::env::flag("CB_L2CC_KEEP");
    const int rounds = std::max(1, static_cast<int>(cb::env::number("CB_L2CC_ROUNDS").value_or(1)));   // timing: best of these
    for (const Doc& d : docs) {
        if (keep) {   // (every text, to be read)
            stdfs::create_directories(base / "texts");
            cb::fs::write_text(base / "texts" / (d.name + ".c"), d.refused.empty() ? d.text : "/* " + d.refused + " */\n");
        }
        if (!d.refused.empty() || d.definition.empty()) {
            ++t.writer_refuses;
            ++t.refused[d.refused.empty() ? "a layout the definition is not cut from" : d.refused.substr(0, 80)];
            continue;
        }
        cb::Arena arena;
        ir::Node* fn = cb::translate::l2::from_json(arena, d.json);
        const std::string why = l2cc::declines(fn, target);
        if (!why.empty()) {
            ++t.declined[why];
            continue;
        }
        const stdfs::path folder = base / d.name;
        stdfs::create_directories(folder);
        cb::fs::write_text(folder / "m.h", header_for(d.json));
        l2cc::Unit unit{.header = "#include \"m.h\"\n\n", .functions = {fn}};
        unit.definitions[d.name] = d.definition;
        l2cc::Result l2;
        double l2_ms = 1e30;
        for (int k = 0; k < rounds; ++k) {   // (each way's best of `rounds`: the machine is shared)
            const auto l2_start = std::chrono::steady_clock::now();
            l2 = l2cc::compile(target, unit, "u.c", args, folder);
            l2_ms = std::min(l2_ms, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - l2_start).count());
        }
        const auto time = stdfs::last_write_time(folder / "u.c");
        std::optional<cb::Bytes> from_l2;
        if (stdfs::exists(folder / "u.obj")) from_l2 = cb::fs::read_file(folder / "u.obj");
        stdfs::rename(folder / "u.c", folder / "l2.c");
        if (stdfs::exists(folder / "u.obj")) stdfs::rename(folder / "u.obj", folder / "l2.obj");
        std::vector<std::string> all = args;
        all.push_back("u.c");
        x86cc::Run text;
        double text_ms = 1e30;
        for (int k = 0; k < rounds; ++k) {   // (the text written and compiled, as the L2 way writes its own and compiles it)
            const auto text_start = std::chrono::steady_clock::now();
            cb::fs::write_text(folder / "u.c", "#include \"m.h\"\n\n" + d.text);
            stdfs::last_write_time(folder / "u.c", time);
            text = x86cc::compile(target, all, folder);
            text_ms = std::min(text_ms, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - text_start).count());
        }
        if (text.exit_code != 0) {
            ++t.text_fails;
            if (!keep) stdfs::remove_all(folder, ec);
            continue;
        }
        const auto from_text = cb::fs::read_file(folder / "u.obj");
        if (!l2.failed.empty()) {   // (the front end refused a call: declined there)
            const std::string refused = l2.failed.substr(l2.failed.find(": ") + 2);
            ++t.declined["front end: " + (refused.find(" is a macro") != std::string::npos ? std::string("a macro called") : refused)];
            if (!keep) stdfs::remove_all(folder, ec);
            continue;
        }
        if (l2.run.exit_code == 0 && from_l2 && *from_l2 == from_text) {
            ++t.same;
            t.types_made += l2.types_made;
            t.types_read += l2.types_read;
            t.l2_ms += l2_ms;
            t.text_ms += text_ms;
            stdfs::remove_all(folder, ec);
        } else {
            ++t.different;
            t.differing.push_back(id + "/" + d.name + (l2.failed.empty() ? "" : " (" + l2.failed + ")"));
            if (!keep) stdfs::remove_all(folder, ec);
        }
    }
    if (!keep) stdfs::remove_all(base, ec);
}

void report(const std::string& id, const Tally& t) {
    std::size_t declined = 0;
    for (const auto& [_, n] : t.declined) declined += n;
    std::cout << id << ": " << t.same << " the same, " << t.different << " different, " << declined << " declined, " << t.text_fails
              << " not compiled by the text path, " << t.writer_refuses << " not written by the C back end; the same ones compiled in "
              << static_cast<long>(t.l2_ms) << " ms through L2, " << static_cast<long>(t.text_ms) << " ms from their text; their casts' types "
              << t.types_made << " made from the tree, " << t.types_read << " read from text\n";
    std::vector<std::pair<std::size_t, std::string>> by;
    for (const auto& [what, n] : t.declined) by.emplace_back(n, what);
    std::sort(by.rbegin(), by.rend());
    for (const auto& [n, what] : by) std::cout << "  declined " << n << ": " << what << "\n";
    for (const auto& [what, n] : t.refused) std::cout << "  not written " << n << ": " << what << "\n";
    for (const auto& d : t.differing) std::cout << "  DIFFERENT " << d << "\n";
}

}  // namespace


namespace {

std::vector<cb::Json> documents(const std::string& jsonl) {
    const std::string all = cb::fs::read_text(cb::testing::data_path(jsonl));
    std::vector<cb::Json> docs;
    for (const std::string_view line : cb::text::lines(all))
        if (!cb::text::trim(line).empty()) docs.push_back(cb::json::parse(line));
    return docs;
}

// A module's header, made from its documents: the decompiler's prelude, the structures and globals its trees name, and every other
// function declared as the C back end writes its heading -- of each name the documents hold once (lz32's hold three functions of
// one name: those are called undeclared), and none a call disagrees with (it passes another number of arguments: undeclared).
HeaderFor header_of(const std::string& jsonl, const std::string& prelude, std::size_t pointer_bytes) {
    const cb::translate::native_l2::Library lib = cb::translate::native_l2::Library::builtin();
    const std::vector<cb::Json> docs = documents(jsonl);
    std::string base = prelude + "\n" + structures(docs, lib, pointer_bytes);
    std::map<std::string, std::string> globals;
    for (const cb::Json& d : docs) globals_in(d, globals);
    std::map<std::string, int> held;
    for (const cb::Json& d : docs) ++held[d.value("name", "")];
    for (const auto& [name, type] : globals)
        if (!held.contains(name)) base += "extern " + type + ";\n";   // (a function's name read as a value: its heading declares it)
    std::map<std::string, std::string> headings;
    std::map<std::string, std::size_t> params;   // how many parameters each function's own document has
    for (const cb::Json& d : docs) {
        const std::string name = d.value("name", "");
        params[name] = d.contains("params") ? d["params"].size() : 0;
        if (held[name] != 1) continue;
        try {
            headings.emplace(name, lib.signature(d));
        } catch (const std::exception&) {
        }
    }
    return [base, headings, params](const cb::Json& doc) {
        const std::string self = doc.value("name", "");
        std::map<std::string, std::size_t> calls;
        calls_in(doc, calls);
        std::string h = base;
        for (const auto& [name, heading] : headings) {
            if (name == self) continue;
            if (const auto c = calls.find(name); c != calls.end() && c->second != params.at(name)) continue;
            h += heading + ";\n";
        }
        return h;
    };
}

}  // namespace

CB_TEST("build.l2cc.corpus_lz32_and_lzexpand", [] {
    if (!x86cc::available()) return;
    namespace ct = cb::decompile::c_text::internal;
    const std::string lz32_docs = "translate/testdata/l2_decompiler_lz32.jsonl";
    Tally lz32;
    run_corpus("lz32", lz32_docs, x86cc::Target::i386,
               header_of(lz32_docs, std::string(ct::types_text()) + std::string(ct::helpers_text()), 4),
               {"-bt=nt", "-zq", "-w0", "-s", "-zastd=c99", "-ecd", "-e=20"}, lz32);
    report("lz32", lz32);
    const std::string lzexpand_docs = "translate/testdata/l2_decompiler_lzexpand.jsonl";
    Tally lzexpand;
    run_corpus("lzexpand", lzexpand_docs, x86cc::Target::i86, header_of(lzexpand_docs, std::string(cb::decompile::c_text::header16()), 2),
               {"-bt=windows", "-mm", "-ecd", "-zu", "-zc", "-zl", "-zq", "-w0", "-s", "-3", "-zfp", "-zgp", "-zastd=c99", "-e=20", "-j"},
               lzexpand);
    report("lzexpand", lzexpand);
    CB_CHECK_EQ(lz32.different, std::size_t{0});
    CB_CHECK_EQ(lzexpand.different, std::size_t{0});
});
