// decompile/c_text_code_data.cpp -- data kept in a code segment, read through CS.
//
// KEYBOARD's GetKeyNameText looks a key up in tables beside its own code (9:0261, 9:02E9 ...) and reads them through CS:
// `MK_FP(unaff_CS, pcVar11)` with pcVar11 set to 0x261. The rebuilt code segment is laid out by the compiler -- functions rebuilt
// from C are other sizes, some are moved -- so CS:0261 is not the table any more, and in a function judged on its own it is whatever
// the throw-away build has there. The source such a module was written from named the table, in the code segment
// (`static char _based(_segname("_CODE")) ...`): so does this. The bytes a function's C reads through CS are the original's, in a
// structure in its own code segment, codebreaker_code_<n> (one member at each place the code starts reading from), and each number
// that is such a place is written as the member's offset.
#include <algorithm>
#include <format>

#include "decompile/describe.hpp"
#include "decompile/data.hpp"
#include "core/error.hpp"
#include "core/io.hpp"
#include "core/text.hpp"
#include "decompile/c_text_internal.hpp"

namespace cb::decompile::c_text::internal {

namespace {

using Run = std::pair<std::int64_t, std::int64_t>;

bool cd_is_cs_return(const std::string& mn) { return mn == "ret" || mn == "retf" || mn == "iret" || mn == "iretd" || mn == "hlt"; }

// The branch target a jump, loop or call names as a number (`0x1c2`, `450`); nullopt for anything else.
std::optional<std::int64_t> cd_branch_target(std::string_view op_str) {
    const std::string_view s = text::trim(op_str);
    if (s.starts_with("0x") && s.size() > 2) return text::parse_int<std::int64_t>(s.substr(2), 16);
    if (!s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; })) return text::parse_int<std::int64_t>(s, 10);
    return std::nullopt;
}

// Which bytes of a code segment are its functions' instructions: each function followed from its start, every branch it can take.
// 1 at a byte of code. (A place only a jump table reaches is taken for data -- its bytes copied as data is all that comes of it.)
std::vector<std::uint8_t> cd_code_bytes(const Bytes& image, const std::vector<std::int64_t>& starts) {
    const describe::Code16 decoded{Bytes(image)};
    const std::int64_t n = static_cast<std::int64_t>(image.size());
    std::vector<std::uint8_t> code(image.size(), 0);
    std::set<std::int64_t> seen;
    std::vector<std::int64_t> todo;
    for (const std::int64_t s : starts)
        if (0 <= s && s < n) todo.push_back(s);
    while (!todo.empty()) {
        std::int64_t a = todo.back();
        todo.pop_back();
        while (0 <= a && a < n && !seen.contains(a)) {
            const describe::Insn* one = decoded.one(a);
            if (one == nullptr) break;
            seen.insert(a);
            for (std::int64_t k = a; k < std::min(a + one->size, n); ++k) code[static_cast<std::size_t>(k)] = 1;
            if (cd_is_cs_return(one->mn)) break;
            if (one->mn.starts_with("j") || one->mn.starts_with("loop") || one->mn == "call") {
                if (const auto target = cd_branch_target(one->op_str)) todo.push_back(*target);
            }
            if (one->mn == "jmp" || one->mn == "ljmp") break;
            a += one->size;
        }
    }
    return code;
}

// [(start, end)] of the bytes of a code segment that are not instructions
std::vector<Run> cd_data_runs(const std::vector<std::uint8_t>& code) {
    std::vector<Run> runs;
    std::size_t k = 0;
    while (k < code.size()) {
        if (code[k] != 0) {
            ++k;
            continue;
        }
        const std::size_t s = k;
        while (k < code.size() && code[k] == 0) ++k;
        runs.emplace_back(static_cast<std::int64_t>(s), static_cast<std::int64_t>(k));
    }
    return runs;
}

// `items` joined by commas, `per` to a line (an initialiser's elements)
std::string cd_rows(const std::vector<std::string>& items, std::size_t per) {
    if (items.size() <= per) return text::join(items, ", ");
    std::vector<std::string> rows;
    for (std::size_t k = 0; k < items.size(); k += per) {
        const std::vector<std::string> part(items.begin() + static_cast<std::ptrdiff_t>(k),
                                            items.begin() + static_cast<std::ptrdiff_t>(std::min(items.size(), k + per)));
        rows.push_back(text::join(part, ", "));
    }
    return "\n    " + text::join(rows, ",\n    ") + "\n  ";
}

}  // namespace

CodeData code_segment_data(const std::vector<std::pair<std::string, const CodeReads*>>& reports,
                           const std::map<std::string, std::optional<SegOff>>& where, const describe::NeDescription& d,
                           const std::filesystem::path& module) {
    CodeData out;
    struct Found {
        std::string name;
        CodeReads rep;
        std::int64_t seg = 0;
    };
    std::vector<Found> found;
    for (const auto& [name, report] : reports) {
        const auto w = where.find(name);
        if (report == nullptr || w == where.end() || !w->second) continue;
        found.push_back({name, *report, w->second->seg});
    }
    if (found.empty()) return out;
    const formats::ne::Module ne = formats::ne::Module::open_file(module);
    std::map<std::int64_t, formats::ne::Segment> segs;
    for (const formats::ne::Segment& s : describe::segments_read(ne)) segs[s.index] = s;
    std::map<std::int64_t, std::vector<std::int64_t>> starts;
    for (const auto& [va, place] : d.where_map) starts[place.seg].push_back(place.off);
    std::map<std::int64_t, std::vector<Run>> runs;
    std::map<std::int64_t, std::vector<std::int64_t>> relocated;
    // Far pointers kept beside the code, whose selectors the loader writes (SYSDETMG keeps some five hundred: names in its data segment, strings beside the
    // code): where one is -> what it points at
    struct FarPointer {
        std::string text;                     // the constant, where it is one whatever is laid out here
        std::optional<std::int64_t> own;      // ... or a place in this segment
    };
    std::map<std::int64_t, std::map<std::int64_t, FarPointer>> far_pointers;
    std::map<std::int64_t, std::map<std::int64_t, std::string>> functions;   // segment -> offset -> the function there
    for (const auto& [name, w] : where)
        if (w) functions[w->seg][w->off] = name;
    const std::vector<formats::ne::Entry> entry_table = ne.entries();
    std::set<std::int64_t> found_segs;
    for (const Found& f : found) found_segs.insert(f.seg);
    static const Bytes kNoBytes;
    auto image_of = [&](std::int64_t seg) -> const Bytes& {
        const auto it = d.images.find(seg);
        return it == d.images.end() ? kNoBytes : it->second;
    };
    for (const std::int64_t sg : found_segs) {
        runs[sg] = cd_data_runs(cd_code_bytes(image_of(sg), starts[sg]));
        std::vector<std::int64_t> rel;
        const auto s = segs.find(sg);
        if (s != segs.end() && s->second.file_offset != 0) {
            const ByteView blob = io::checked_range(ne.data(), s->second.file_offset, s->second.length);
            const std::vector<formats::ne::Relocation> relocations = ne.relocations(s->second);
            for (const decompile::data::RelocationPlace& p : decompile::data::places(relocations, blob)) {
                rel.push_back(p.offset);
                const auto* to = std::get_if<formats::ne::InternalRef>(&relocations[p.record].target);
                if (to == nullptr || p.source != 2 || p.addend != 0 || p.offset < 2) continue;
                std::int64_t target = to->segment;
                if (target == 0xFF) {   // (a movable segment, through its entry)
                    target = 0;
                    for (const formats::ne::Entry& e : entry_table)
                        if (e.ordinal == to->entry && to->entry != 0) target = e.segment;
                }
                const std::int64_t offset = blob[p.offset - 2u] | (blob[p.offset - 1u] << 8);
                FarPointer pointer;
                if (target == ne.header().autodata_segment && target != 0) {
                    pointer.text = std::format("(void __far *)(codebreaker_data + 0x{:x})", offset);
                } else if (const auto in = functions.find(target); in != functions.end() && in->second.contains(offset)) {
                    pointer.text = "(void __far *)" + in->second.at(offset);
                } else if (target == sg) {
                    pointer.own = offset;
                } else {
                    continue;
                }
                far_pointers[sg][p.offset - 2] = std::move(pointer);
            }
            std::sort(rel.begin(), rel.end());
        }
        relocated[sg] = std::move(rel);
    }
    // the run of data a place is in (bisect_right on the starts, then the one before)
    auto run_of = [&](std::int64_t sg, std::int64_t v) -> std::optional<Run> {
        const auto it = runs.find(sg);
        if (it == runs.end()) return std::nullopt;
        const std::vector<Run>& rs = it->second;
        const auto after = std::upper_bound(rs.begin(), rs.end(), Run(v, 0x10000));
        if (after == rs.begin()) return std::nullopt;
        const Run& r = *(after - 1);
        return (r.first <= v && v < r.second) ? std::optional<Run>(r) : std::nullopt;
    };
    struct Per {
        std::string name;
        std::vector<std::pair<std::int64_t, std::pair<std::int64_t, std::int64_t>>> places;   // k -> (k, v)
        std::vector<std::pair<std::int64_t, std::string>> kinds;                                // v -> kind (in the order the reads found them)
    };
    std::map<std::int64_t, std::vector<Per>> per;
    std::map<std::int64_t, std::vector<std::set<std::int64_t>>> each_read;
    std::map<std::int64_t, CodeSegmentReport> report;
    for (const Found& f : found) {
        const std::int64_t sg = f.seg;
        auto inside = [&](std::int64_t v) { return run_of(sg, v).has_value(); };
        Per p;
        p.name = f.name;
        for (const auto& [k, v] : f.rep.places)
            if (inside(v)) p.places.emplace_back(k, std::make_pair(k, v));
        for (const auto& [kind, place] : f.rep.events) {
            const std::int64_t v = place.second;
            if (!inside(v)) continue;
            const auto have = std::find_if(p.kinds.begin(), p.kinds.end(), [&](const auto& kk) { return kk.first == v; });
            if (have == p.kinds.end()) p.kinds.emplace_back(v, kind);
            else if (kind == "call") have->second = kind;
        }
        std::vector<std::set<std::int64_t>> each;
        for (const auto& got : f.rep.each) {
            std::set<std::int64_t> s;
            for (const auto& [k, v] : got)
                if (inside(v)) s.insert(v);
            each.push_back(std::move(s));
        }
        CodeSegmentReport& r = report[sg];
        r.read += f.rep.reads;
        if (!f.rep.unsafe.empty()) {   // (a table of places it cannot write as places)
            r.left.push_back(f.name + ": an offset it reads through CS is a " + f.rep.unsafe[0]);
            continue;
        }
        const bool no_places = p.places.empty();
        per[sg].push_back(std::move(p));
        for (auto& s : each) each_read[sg].push_back(std::move(s));
        if (no_places) {
            const std::set<std::string> unique(f.rep.unknown.begin(), f.rep.unknown.end());
            r.left.push_back(f.name + ": its offsets through CS come from " +
                             (unique.empty() ? std::string("nothing it sets to a place in the data") : text::join(unique, ", ")));
        }
    }
    for (auto& [sg, pers] : per) {
        const Bytes& image = image_of(sg);
        std::set<std::int64_t> bases;
        std::map<std::int64_t, std::string> kinds;
        for (const Per& p : pers) {
            for (const auto& [k, place] : p.places) bases.insert(place.second);
            for (const auto& [v, kind] : p.kinds)
                if (const auto it = kinds.find(v); it == kinds.end() || it->second != "call") kinds[v] = kind;
        }
        std::set<std::int64_t> calls;
        for (const auto& [v, kind] : kinds)
            if (kind == "call" && !far_pointers[sg].contains(v)) calls.insert(v);   // (a far one is a function's name: SYSDETMG's 3:B740 calls through its table)
        if (!calls.empty()) {   // (its addresses would be the original's)
            std::vector<std::string> cs;
            for (const std::int64_t v : calls) cs.push_back(std::format("{:04x}", v));
            report[sg].left.push_back("tables of the code's own addresses, called: " + text::join(cs, ", "));
        }
        for (const std::int64_t c : calls) bases.erase(c);
        // (what comes before the segment's first function stays where it is, with the loader's fix-ups: a word there that the loader writes, or that the
        // module writes itself -- 0 in the file -- is read where it is. KRNL386 keeps its data segment's selector at 2 in each of its code segments, the
        // loader's in 2 and 3, its own start-up's in 1: a copy of the word held 0)
        const auto at_starts = starts.find(sg);
        const std::int64_t lead_in = at_starts == starts.end() || at_starts->second.empty() ? 0 : *std::min_element(at_starts->second.begin(), at_starts->second.end());
        std::set<std::int64_t> in_place;
        std::erase_if(bases, [&](std::int64_t v) {
            if (v + 2 > lead_in || static_cast<std::size_t>(v) + 2 > image.size()) return false;
            const std::vector<std::int64_t>& rel = relocated[sg];
            const bool loaded = std::binary_search(rel.begin(), rel.end(), v);
            if (!loaded && (image[static_cast<std::size_t>(v)] != 0 || image[static_cast<std::size_t>(v) + 1] != 0)) return false;
            in_place.insert(v);
            return true;
        });
        const auto write_in_place = [&](const Per& p, std::map<std::int64_t, std::string>& written) {
            for (const auto& [k, place] : p.places)
                if (in_place.contains(place.second)) written.insert_or_assign(k, std::format("(uint2)0x{:x}", place.second));
        };
        if (!in_place.empty()) {
            std::vector<std::string> words;
            for (const std::int64_t v : in_place) words.push_back(std::format("{:04x}", v));
            report[sg].left.push_back("words before the first function, read where they are: " + text::join(words, ", "));
            for (const Per& p : pers) {   // (all of a function's places where the segment has no other data: else below, with the rest)
                std::map<std::int64_t, std::string> written;
                write_in_place(p, written);
                if (!written.empty()) out.plan.emplace_back(p.name, std::move(written));
            }
        }
        // what each table of places holds: words, each a place in the data, up to the first of those places that is after it (the
        // strings it points at, after the table)
        std::map<std::int64_t, std::vector<std::int64_t>> pointers;
        for (const std::int64_t b : bases) {
            const auto kind = kinds.find(b);
            if (kind == kinds.end() || kind->second != "pointers") continue;
            const Run run = *run_of(sg, b);
            std::int64_t limit = run.second;
            for (const std::int64_t x : bases)
                if (x > b) limit = std::min(limit, x);
            std::int64_t at = b;
            std::vector<std::int64_t> got;
            for (;;) {
                std::int64_t first_after = 0x10000;
                for (const std::int64_t t : got)
                    if (t > b) first_after = std::min(first_after, t);
                if (!(at + 2 <= limit && at < first_after)) break;
                const std::int64_t v = image[static_cast<std::size_t>(at)] | (image[static_cast<std::size_t>(at) + 1] << 8);
                if (!run_of(sg, v) || calls.contains(v)) break;
                got.push_back(v);
                at += 2;
            }
            if (!got.empty()) pointers[b] = std::move(got);
        }
        // the structure: each run of data a place is in, whole (a read may go back from the place: VGA's sub_5_027E reads from 40h
        // down), a member at each place
        std::map<Run, std::int64_t> spans;
        std::map<std::int64_t, FarPointer> far;   // the far pointers in those runs
        std::set<std::int64_t> far_targets;       // ... and where in the segment's data they point: runs of their own
        {
            std::vector<std::int64_t> todo(bases.begin(), bases.end());
            for (const auto& [b, targets] : pointers) todo.insert(todo.end(), targets.begin(), targets.end());
            while (!todo.empty()) {
                const Run r = *run_of(sg, todo.back());
                todo.pop_back();
                if (!spans.emplace(r, r.first).second) continue;
                for (const auto& [at, pointer] : far_pointers[sg]) {
                    if (at < r.first || at + 4 > r.second || (pointer.own && !run_of(sg, *pointer.own))) continue;
                    far[at] = pointer;
                    if (!pointer.own) continue;
                    far_targets.insert(*pointer.own);
                    todo.push_back(*pointer.own);
                }
            }
        }
        if (spans.empty()) continue;
        // (words of a far pointer are no near ones)
        std::erase_if(pointers, [&](const auto& table) {
            const std::int64_t from = table.first, to = from + 2 * static_cast<std::int64_t>(table.second.size());
            return std::any_of(far.begin(), far.end(), [&](const auto& p) { return p.first < to && from < p.first + 4; });
        });
        // the far pointer a place is inside: read from its middle (`mov ax, cs:[130Bh]`, the selector of the one at 1309h: SYSDETMG's 2:1354)
        auto pointer_over = [&](std::int64_t v) -> std::optional<std::int64_t> {
            const auto after = far.upper_bound(v);
            if (after == far.begin()) return std::nullopt;
            const std::int64_t at = std::prev(after)->first;
            return v < at + 4 ? std::optional<std::int64_t>(at) : std::nullopt;
        };
        std::set<std::int64_t> cuts;
        for (;;) {
            cuts.clear();
            std::set<std::int64_t> targets;
            for (const auto& [b, ts] : pointers) targets.insert(ts.begin(), ts.end());
            for (const auto& [run, lo] : spans) {
                cuts.insert(lo);
                cuts.insert(run.second);
                for (const std::int64_t v : bases)
                    if (lo <= v && v < run.second) cuts.insert(v);
                for (const std::int64_t v : targets)
                    if (lo <= v && v < run.second) cuts.insert(v);
                for (const auto& [b, ts] : pointers)
                    if (lo <= b && b < run.second) cuts.insert(b + 2 * static_cast<std::int64_t>(ts.size()));
                for (const std::int64_t v : far_targets)
                    if (lo <= v && v < run.second) cuts.insert(v);
            }
            for (const auto& [at, pointer] : far) {
                cuts.insert(at);
                cuts.insert(at + 4);
                for (std::int64_t k = 1; k < 4; ++k) cuts.erase(at + k);
            }
            // (a table some place points into the middle of is bytes after all)
            std::vector<std::int64_t> torn;
            for (const auto& [b, ts] : pointers) {
                for (const std::int64_t c : cuts) {
                    if (b < c && c < b + 2 * static_cast<std::int64_t>(ts.size())) {
                        torn.push_back(b);
                        break;
                    }
                }
            }
            if (torn.empty()) break;
            for (const std::int64_t b : torn) pointers.erase(b);
        }
        std::map<std::int64_t, std::string> member_at;
        std::vector<Run> members;
        for (const auto& [run, lo] : spans) {
            std::vector<std::int64_t> edges;
            for (const std::int64_t c : cuts)
                if (lo <= c && c <= run.second) edges.push_back(c);
            for (std::size_t i = 0; i + 1 < edges.size(); ++i) {
                members.emplace_back(edges[i], edges[i + 1]);
                member_at[edges[i]] = std::format("at_{:04x}", edges[i]);
            }
        }
        const std::string struct_name = "codebreaker_code_" + std::to_string(sg);
        auto place = [&](std::int64_t v) {
            std::optional<std::int64_t> k;
            for (const Run& m : members)
                if (m.first <= v) k = std::max(k.value_or(m.first), m.first);
            CB_ASSERT(k.has_value(), "a place in the code segment's data has no member before it");
            if (const auto at = pointer_over(v); at && *at != v) return "((uint2)" + struct_name + "." + member_at[*at] + " + 0x" + text::hex(static_cast<std::uint64_t>(v - *at), 1) + ")";
            return *k == v ? struct_name + "." + member_at[*k] : "&" + struct_name + "." + member_at[*k] + "[" + std::to_string(v - *k) + "]";
        };
        // (a place in a member the loader writes into -- a selector, a far pointer kept there -- is left as it was: the bytes copied
        // would be the made-up values the description gave them)
        std::set<std::int64_t> fixed;
        for (const Run& m : members) {
            for (const std::int64_t r : relocated[sg]) {
                if (m.first <= r && r < m.second && !far.contains(m.first)) {
                    fixed.insert(m.first);
                    break;
                }
            }
        }
        if (!fixed.empty()) {
            std::vector<std::string> fs;
            for (const std::int64_t a : fixed) fs.push_back(std::format("{:04x}", a));
            report[sg].left.push_back("data the loader fixes up: " + text::join(fs, ", "));
        }
        std::set<std::int64_t> ok_place;
        for (const std::int64_t v : bases) {
            for (const Run& m : members) {
                if (m.first <= v && v < m.second && !fixed.contains(m.first)) {
                    ok_place.insert(v);
                    break;
                }
            }
        }
        std::vector<std::string> fields, inits;
        for (const auto& [a, b] : members) {
            if (const auto table = pointers.find(a); table != pointers.end()) {
                fields.push_back("  uint1 __based(__segname(\"_CODE\")) *" + member_at[a] + "[" + std::to_string(table->second.size()) + "];");
                std::vector<std::string> ps;
                for (const std::int64_t v : table->second) ps.push_back(place(v));
                inits.push_back("  {" + cd_rows(ps, 3) + "}");
            } else {
                if (const auto pointer = far.find(a); pointer != far.end()) {
                    fields.push_back("  void __far *" + member_at[a] + "[1];");
                    inits.push_back("  {" + (pointer->second.own ? "(void __far *)" + place(*pointer->second.own) : pointer->second.text) + "}");
                    continue;
                }
                fields.push_back("  uint1 " + member_at[a] + "[" + std::to_string(b - a) + "];");
                const ByteView chunk = ByteView(image).subspan(static_cast<std::size_t>(std::min<std::int64_t>(a, image.size())),
                                                               static_cast<std::size_t>(std::max<std::int64_t>(0, std::min<std::int64_t>(b, image.size()) - a)));
                if (const auto literal = string_literal(chunk)) {
                    inits.push_back("  " + *literal);
                } else {
                    std::vector<std::string> hx;
                    for (const std::uint8_t c : chunk) hx.push_back(std::format("0x{:02x}", c));
                    inits.push_back("  {" + cd_rows(hx, 16) + "}");
                }
            }
        }
        std::vector<std::string> wh;
        for (const auto& [run, lo] : spans) wh.push_back(std::format("{:04x}-{:04x}", lo, run.second));
        out.decls.push_back("/* the original's bytes of code segment " + std::to_string(sg) + " (" + text::join(wh, ", ") + ") that its C reads through CS */");
        out.decls.push_back("_Packed struct " + struct_name + " {\n" + text::join(fields, "\n") + "\n};");
        out.decls.push_back("extern _Packed struct " + struct_name + " __based(__segname(\"_CODE\")) " + struct_name + ";");
        const bool of_data = std::any_of(far.begin(), far.end(), [](const auto& p) { return p.second.text.find("codebreaker_data") != std::string::npos; });
        out.defs[sg] = std::string(of_data ? "extern uint1 codebreaker_data[];\n" : "") + "_Packed struct " + struct_name + " __based(__segname(\"_CODE\")) " + struct_name + " = {\n" + text::join(inits, ",\n") + "\n};\n";
        for (const Per& p : pers) {
            std::map<std::int64_t, std::string> written;
            write_in_place(p, written);
            for (const auto& [k, place_of_k] : p.places) {
                const std::int64_t v = place_of_k.second;
                if (ok_place.contains(v)) written.insert_or_assign(k, "(uint2)" + place(v));
            }
            if (written.empty()) continue;
            const auto have = std::find_if(out.plan.begin(), out.plan.end(), [&](const auto& pl) { return pl.first == p.name; });
            if (have != out.plan.end()) have->second = std::move(written);
            else out.plan.emplace_back(p.name, std::move(written));
        }
        report[sg].placed.assign(ok_place.begin(), ok_place.end());
        std::int64_t named = 0;
        for (const auto& got : each_read[sg]) {
            const bool all_placed = !got.empty() && std::all_of(got.begin(), got.end(), [&](std::int64_t v) { return ok_place.contains(v); });
            if (all_placed) ++named;
        }
        report[sg].named = named;
    }
    out.report = std::move(report);
    return out;
}

std::map<std::int64_t, std::vector<std::pair<std::int64_t, std::int64_t>>> selector_sites(const std::filesystem::path& module) {
    const formats::ne::Module ne = formats::ne::Module::open_file(module);
    const std::vector<formats::ne::Entry> entries = ne.entries();
    std::map<std::int64_t, std::vector<std::pair<std::int64_t, std::int64_t>>> out;
    for (const formats::ne::Segment& s : describe::segments_read(ne)) {
        if (s.file_offset == 0) continue;
        const ByteView raw = io::checked_range(ne.data(), s.file_offset, s.length);
        for (const formats::ne::Relocation& r : ne.relocations(s)) {
            const auto* internal_ref = std::get_if<formats::ne::InternalRef>(&r.target);
            if (internal_ref == nullptr || (r.source != 2 && r.source != 3)) continue;
            std::optional<std::int64_t> target = internal_ref->segment;
            if (target && *target == 0xFF) {   // a movable segment, through its entry
                std::optional<std::int64_t> seg;
                const std::int64_t e = internal_ref->entry;
                for (const formats::ne::Entry& entry : entries)
                    if (entry.ordinal == e && 0 < e) seg = entry.segment;
                target = seg;
            }
            if (!target || *target == 0) continue;
            std::int64_t at = r.offset;
            std::set<std::int64_t> seen;
            while (at < static_cast<std::int64_t>(raw.size()) - 1 && !seen.contains(at)) {
                seen.insert(at);
                // (the target of a far call or jump into the segment is not its selector as a value: with one in the function, a plain
                // `push 1000h` became segment 1's)
                const std::int64_t opcode = at - (r.source == 3 ? 1 : 3);
                if (!(opcode >= 0 && (raw[static_cast<std::size_t>(opcode)] == 0x9A || raw[static_cast<std::size_t>(opcode)] == 0xEA)))
                    out[s.index].emplace_back(at + (r.source == 3 ? 2 : 0), *target);
                if (r.additive()) break;
                const std::int64_t next = raw[static_cast<std::size_t>(at)] | (raw[static_cast<std::size_t>(at) + 1] << 8);
                if (next == 0xFFFF) break;
                at = next;
            }
        }
    }
    return out;
}

}  // namespace cb::decompile::c_text::internal
