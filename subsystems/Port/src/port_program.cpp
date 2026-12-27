// cb-unity: alone (helpers named for what they do here)
// port/port_program.cpp -- see port_program.hpp.
#include "port/port_program.hpp"

#include <algorithm>
#include <format>

#include "base/ctext.hpp"
#include "core/log.hpp"
#include "core/text.hpp"
#include "port/arith16.hpp"
#include "port/frames.hpp"
#include "port/old_c_passes.hpp"
#include "port/old_c_scan.hpp"
#include "port/old_c_text.hpp"
#include "port/oldlayout.hpp"

namespace cb::port::pre_ansi {

using base::ctext::blank;

namespace {

ProgramState state_of(const PreparedProgram& p, OriginalProgram& original, const PortedProgram::Input& in) {
    ProgramState s(original);
    s.files = p.files;
    s.originals = p.originals;
    s.aliases = p.aliases;
    s.ds = in.ds;
    for (const auto& [name, bytes] : in.bss) s.bss[name] = bytes;
    static const Regex by_place(R"(\bg_([0-9a-f]{4})\b)");   // (CodeBreaker's own names: g_304a is DS 304Ah)
    for (const auto& kv : in.files)
        by_place.for_each_match(kv.second, [&](const RegexMatch& m) {
            const std::string name(m.whole());
            if (!s.ds.contains(name)) s.ds.insert_or_assign(name, text::parse_int<std::uint64_t>(m.group(1), 16).value_or(0));
            return true;
        });
    s.pointer_bytes = in.profile.old_pointer_bytes();
    return s;
}

template <class To, class From>
To with_names_of(const From& from) {
    return To(from.begin(), from.end());
}

// The notes of the mending under the reasons of `into`, those it has already kept in their order.
void add_notes(Notes& into, const Notes& from) {
    for (const auto& [why, places] : from) {
        std::vector<std::string>& there = into[why];
        there.insert(there.end(), places.begin(), places.end());
    }
}

}  // namespace

PortedProgram::PortedProgram(Input input)
    : profile_(input.profile),
      prepared_(prepare_program(input.files, input.profile, input.members)),
      original_(prepared_.originals, input.profile.old_pointer_bytes()),
      state_(state_of(prepared_, original_, input)),
      bss_(original_, input.profile.runtime_internals),
      bss_sizes_(input.bss) {
    bss_.set_sizes(bss_sizes_);
    mending_.renames = prepared_.renames;
}

ViewContext PortedProgram::views() {
    return ViewContext{state_.files, state_.originals, notes_, mended_, state_.aliases, prepared_.view_vars, prepared_.view_headers, view_wide_,
                       view_puns_refused_, need_headers_, fns_, param_types_, bss_sizes_, view_caches_};
}

FinishRules PortedProgram::finish_rules() const {
    FinishRules rules;
    rules.renames = mending_.renames;
    rules.decl_rules = state_.decl_rules;
    for (const auto& [key, type] : mending_.local_retypes) rules.local_retypes.push_back({key.file, key.function, key.variable, type});
    rules.array_sizes = array_sizes_;
    rules.line_fixes = line_fixes_;
    rules.null_reads = null_reads_;
    return rules;
}

// The passes that change the program's files for good: once, but for the tables, which a run may show read past their ends later.
void PortedProgram::run_first_passes() {
    if (!first_passes_done_) {
        const Rules rules = Rules::from_environment();
        const std::pair<const char*, void (*)(ProgramState&)> named[] = {
            {"word_copies", first_word_copies}, {"shared_blocks", shared_blocks}, {"byte_places", byte_places}, {"local_copies", local_copies},
            {"pool_blocks", pool_blocks},       {"size_tables", size_tables},     {"numbered_tables", numbered_tables}};
        for (const auto& [name, pass] : named)
            if (rules.on(name)) pass(state_);
        array_bounds(state_);
        word_stacks(state_);
    }
    if (merged_at_ != state_.reach.size()) {
        merge_tables(state_);
        merged_at_ = state_.reach.size();
    }
    if (first_passes_done_) return;
    first_passes_done_ = true;
    fixed_allocators(state_);
    agree_globals(state_);
    bool grew = false;   // (pool_blocks makes room in a static block)
    for (const auto& [name, bytes] : state_.bss)
        if (std::uint64_t* had = bss_sizes_.find(name); had && *had != bytes) {
            *had = bytes;
            grew = true;
        }
    if (grew) bss_.set_sizes(bss_sizes_);
}

std::vector<std::string> PortedProgram::note_functions() {
    for (const std::string& n : sorted_names(state_.files)) {
        if (!n.ends_with(".c")) continue;
        const std::string& t = state_.files.at(n);
        for (const Definition& d : definitions(split_lines(t), split_lines(blank(t)))) {
            if (!fns_.contains(d.fn.name)) fns_.insert_or_assign(d.fn.name, d.fn);
            fns_.at(d.fn.name).file = n;
        }
    }
    std::vector<std::string> names;
    for (const auto& kv : fns_) names.push_back(kv.first);
    for (const auto& kv : asm_protos_) names.push_back(kv.first);
    return names;
}

std::set<std::string, std::less<>> PortedProgram::known_names() const {
    std::set<std::string, std::less<>> known(profile_.libc.begin(), profile_.libc.end());
    known.insert(profile_.platform_calls.begin(), profile_.platform_calls.end());
    for (const auto& kv : fns_) known.insert(kv.first);
    for (const auto& kv : asm_protos_) known.insert(kv.first);
    return known;
}

void PortedProgram::name_what_callers_know() {
    const std::vector<std::string> functions = note_functions();
    bss_.bss_views(state_.files, fns_, state_.aliases, prepared_.view_headers, notes_);
    ViewContext cx = views();
    pass_through_params(cx);
    rename_pascal_calls(state_.files, functions, known_names(), mending_.renames, notes_);
    declared_return_types(state_.files, fns_, notes_);
}

std::map<std::string, std::string> PortedProgram::first_texts(Files& out) {
    static const Regex untyped(R"re((?m)^([ \t]*(?:register|auto|static)\s+)(?=\**\s*\w+\s*(?:\[[^\]]*\]\s*)?(?:[,;=]))(?!(?:unsigned|signed|int|char|short|long|float|double|void|const|volatile|register|static)\b))re");
    static const Regex macro(R"re((?m)^\s*#\s*define\s+(\w+)\s+(\w+)\s*$)re");
    static const Regex first_name(R"([A-Za-z_]\w*)");

    const std::set<std::string, std::less<>> known = known_names();
    std::set<std::string, std::less<>> left_out;
    for (const auto& kv : prepared_.left_out) left_out.insert(kv.first);
    std::vector<std::string> platform = profile_.platform_calls;   // (what is declared elsewhere: the platform's, the places in other variables)
    for (const auto& kv : state_.aliases) platform.push_back(kv.first);
    for (const auto& kv : state_.aliases)
        if (const auto m = first_name.search(kv.second.where)) platform.emplace_back(m->whole());

    data_.clear();
    for (const std::string& n : sorted_names(state_.files)) {
        std::string t = preprocess(state_.files.at(n), n, profile_, left_out, notes_);
        t = base::ctext::sub_code(t, untyped, [](const RegexMatch& m) { return std::string(m.group(1)) + "int "; });   // (register i; -- old C's int, unsaid)
        std::set<std::string, std::less<>> known_here = known;
        macro.for_each_match(t, [&](const RegexMatch& m) {   // (#define yylex f049ab: f049ab's)
            if (known.contains(m.group(2))) known_here.emplace(m.group(1));
            return true;
        });
        t = old_declarations(t, known_here, notes_, n, platform);
        if (n.ends_with(".h")) {
            HeaderData h = header_data(t, n, notes_);
            t = std::move(h.text);
            for (std::string& d : h.definitions) data_.emplace_back(n, std::move(d));
        }
        out.insert_or_assign(n, std::move(t));
    }
    std::map<std::string, std::vector<std::string>> need;
    for (const auto& [file, headers] : need_headers_) need[file] = with_names_of<std::vector<std::string>>(headers);
    return add_missing_includes(out, need, state_.extra_decls, notes_);
}

void PortedProgram::rewrite_texts(Files& out) {
    for (const std::string& n : file_names(out))
        if (n.ends_with(".c")) out.insert_or_assign(n, rewrite_definitions(out.at(n), n, fns_, param_types_, notes_).text);
    const OrderedMap<std::string, std::uint64_t> var_sizes = original_.var_sizes(asm_sizes_);
    const OrderedMap<std::string, std::uint64_t>& elem_sizes = original_.elem_sizes();
    ViewContext cx = views();
    for (const std::string& n : file_names(out)) {
        std::string t = widths(out.at(n), notes_, n, prepared_.int16);
        t = port::word_unions(t, notes_, n);
        t = port::word_copies(t, notes_, n, with_names_of<Names>(copied_members(cx)));
        t = port::stdio_inits(t, notes_, n);
        t = port::file_internals(t, notes_, n);
        t = port::whole_word_stores(t, notes_, n);
        t = offset_views(cx, std::move(t), n);
        t = port::block_heads(t, notes_, n, with_names_of<Names>(ptr2_names(cx)));
        t = bss_ends(cx, std::move(t), n);
        t = formats(std::move(t), notes_, n, prepared_.int16, profile_.printf_hex_upper);
        t = struct_sizes(std::move(t), original_.layouts_for(n), notes_, n, original_.allocators(state_.files), pools_);
        t = header_offsets(std::move(t), original_.layouts_for(n), notes_, n);
        t = mem_sizes(std::move(t), var_sizes, elem_sizes, notes_, n);
        out.insert_or_assign(n, std::move(t));
    }
}

Files PortedProgram::write() {
    run_first_passes();
    notes_ = gather_notes({mended_, state_.lists, view_wide_, view_puns_refused_, prepared_.union_notes, prepared_.member_fixes, prepared_.far_near_dropped});
    add_notes(notes_, state_.notes);
    add_notes(notes_, prepared_.notes);
    name_what_callers_know();

    Files out;
    const std::map<std::string, std::string> header_of = first_texts(out);
    rewrite_texts(out);
    allocator_block_sizes(out, fns_, pools_, header_of, notes_);
    frames(out, fns_, state_.pointer_bytes, {}, notes_);
    loose_calls(out, fns_, mending_.renames, notes_);

    Files with_data = out;   // (each array the program defines: its elements)
    with_data.insert_or_assign("bss.c", text::join(bss_.definitions(state_.aliases), "\n"));
    array_sizes_.clear();
    for (const auto& [name, elements] : array_sizes_of(with_data, state_.decl_rules)) array_sizes_[name] = elements;
    guard_headers(out);

    const auto keep_origin = [this](const std::string& file, const std::vector<LineOrigin>& lines) {
        std::map<std::size_t, LineOrigin>& at = line_origin_[file];
        at.clear();
        for (std::size_t i = 0; i < lines.size(); ++i) at.emplace(i + 1, lines[i]);
    };
    const FinishRules rules = finish_rules();
    for (const std::string& n : file_names(out)) {
        Finished f = finish(rules, n, out.at(n));
        keep_origin(n, f.origin);
        out.insert_or_assign(n, std::move(f.text));
    }
    const std::vector<std::string> definitions = bss_.definitions(state_.aliases);
    const Rules switches = Rules::from_environment();
    port::agree_wide(out, definitions, notes_, switches);
    if (switches.on("numbered_places")) port::numbered_places(out, definitions, notes_);
    if (switches.on("old_c_ways")) port::old_c_ways(out, notes_);

    const HeaderInputs in{fns_, state_.files, data_, asm_data_, asm_protos_, profile_, prepared_.view_headers, prepared_.int16};
    const WidthsFn plain_widths = [](std::string_view piece, std::string_view file, bool int16) {
        Notes unsaid;
        return widths(std::string(piece), unsaid, file, int16);
    };
    Headers made = make_headers(in, state_.aliases, bss_, rules, plain_widths);
    for (auto& [name, lines] : made.origins) keep_origin(name, lines);
    for (auto& [name, text] : made.files)
        if (text) out.insert_or_assign(name, std::move(*text));
    out_ = out;
    return out;
}

// ---- the mending -------------------------------------------------------------------------------------------------------------

void PortedProgram::give_to_mending(MendState& s) const {
    s.functions.clear();
    for (const auto& [name, f] : fns_) {
        Function g{.name = f.name, .ret = f.ret, .params = {}, .is_static = f.is_static, .returns_void = f.returns_void, .loose = f.loose,
                   .varargs = f.varargs, .ret_set = f.ret_set, .int_ret = f.int_ret, .keep_int = f.keep_int, .implicit = f.implicit,
                   .body = f.body, .file = f.file};
        for (const Param& p : f.params) g.params.push_back({p.name, p.type});
        s.functions.emplace(name, std::move(g));
    }
    s.files = state_.files;
    s.asm_protos = {};
    for (const auto& [name, declaration] : asm_protos_) s.asm_protos.insert_or_assign(name, declaration);
    s.libc = with_names_of<std::set<std::string>>(profile_.libc);
    s.arg_order_left = profile_.arg_order == "left";
    s.int16 = prepared_.int16;
    s.mended = mended_;
    s.need_headers = need_headers_;
    s.param_types = param_types_;
    s.decl_rules.clear();
    for (const DeclRule& r : state_.decl_rules) {
        port::DeclRule given{r.pattern(), r.replacement(), std::nullopt};
        if (r.split()) given.split = port::SplitDecl{r.split()->name, r.split()->type};
        s.decl_rules.push_back(std::move(given));
    }
    s.line_fixes.clear();
    for (const auto& [key, line] : line_fixes_) s.line_fixes[{key.file, key.text, key.nth ? static_cast<long>(*key.nth) : -1L}] = line;
    s.line_origin.clear();
    for (const auto& [file, lines] : line_origin_)
        for (const auto& [at, origin] : lines) s.line_origin[file][at] = {origin.text, static_cast<long>(origin.nth)};
}

void PortedProgram::take_from_mending(MendState& s) {
    for (const auto& [name, g] : s.functions) {
        if (!fns_.contains(name)) fns_.insert_or_assign(name, Fn{.name = name});
        Fn& f = fns_.at(name);
        f.ret = g.ret;
        f.params.clear();
        for (const port::Param& p : g.params) f.params.push_back({p.name, p.type});
        f.is_static = g.is_static;
        f.returns_void = g.returns_void;
        f.loose = g.loose;
        f.varargs = g.varargs;
        f.ret_set = g.ret_set;
        f.int_ret = g.int_ret;
        f.keep_int = g.keep_int;
        f.implicit = g.implicit;
        f.body = g.body;
        f.file = g.file;
    }
    state_.files = s.files;
    mended_ = s.mended;
    need_headers_ = s.need_headers;
    param_types_ = s.param_types;
    std::vector<DeclRule> rules;   // (a rule there was is kept as it is: its pattern is compiled)
    for (std::size_t i = 0; i < s.decl_rules.size(); ++i) {
        const port::DeclRule& r = s.decl_rules[i];
        const bool had = i < state_.decl_rules.size() && state_.decl_rules[i].pattern() == r.pattern && state_.decl_rules[i].replacement() == r.replacement;
        if (had) rules.push_back(state_.decl_rules[i]);
        else if (r.split) rules.emplace_back(r.pattern, SplitDecl{r.split->name, r.split->type});
        else rules.emplace_back(r.pattern, r.replacement);
    }
    state_.decl_rules = std::move(rules);
    line_fixes_.clear();
    for (const auto& [key, line] : s.line_fixes)
        line_fixes_[{key.file, key.text, key.n < 0 ? std::nullopt : std::optional<std::size_t>(static_cast<std::size_t>(key.n))}] = line;
}

bool PortedProgram::mend(Files& texts, const std::vector<tool::Diagnostic>& said) {
    give_to_mending(mending_);
    std::vector<Diag> diags;
    for (const tool::Diagnostic& d : said)
        diags.push_back({d.file, d.line, d.col ? std::optional<std::size_t>(d.col) : std::nullopt, d.text, d.notes});
    const bool changed = port::mend(mending_, texts, diags, Rules::from_environment());
    take_from_mending(mending_);
    return changed;
}

std::vector<sanitize::Mended> PortedProgram::mend_faults(const std::vector<sanitize::Report>& reports) {
    sanitize::Target target{.out = out_,
                            .files = state_.files,
                            .ds = state_.ds,
                            .old_layouts_for = [this](std::string_view file) -> const StructLayouts& { return original_.layouts_for(std::string(file)); },
                            .bss = state_.bss,
                            .joins_next = [this](const std::string& table) { return joins_next(state_.files, table); },
                            .join_bss = [this](const std::string& variable) { return bss_.join_bss(variable, state_.aliases, state_.decl_rules); },
                            .extra_decls = state_.extra_decls,
                            .need_headers = need_headers_,
                            .line_origin = line_origin_,
                            .line_fixes = line_fixes_,
                            .mended = mended_,
                            .null_reads = null_reads_,
                            .reach = state_.reach,
                            .grown = grown_,
                            .decl_rules = state_.decl_rules};
    return sanitize::mend(target, reports);
}

// ---- the passes clang reads the port for -----------------------------------------------------------------------------------------

// Each line of `after` that is not the one of `before`: its rule, by the line as it was before the rules.
std::size_t PortedProgram::take_lines(const Files& before, const std::map<std::string, std::string>& after, bool remember) {
    std::size_t changed = 0;
    for (const auto& [file, text] : after) {
        const std::string* was = before.find(file);
        if (!was) continue;
        const std::vector<std::string> a = split_lines(*was), b = split_lines(text);
        if (a.size() != b.size()) continue;
        const auto origins = line_origin_.find(file);
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (a[i] == b[i]) continue;
            LineFixKey key{file, a[i], std::nullopt};
            if (origins != line_origin_.end())
                if (const auto o = origins->second.find(i + 1); o != origins->second.end()) key = {file, o->second.text, o->second.nth};
            line_fixes_[key] = b[i];
            if (remember) old_layout_lines_.emplace(file, b[i]);
            ++changed;
        }
    }
    return changed;
}

std::size_t PortedProgram::keep_arithmetic(base::cache::Cache& cache, const std::optional<std::filesystem::path>& clang, const std::filesystem::path& out) {
    if (!clang) {
        note(mended_, "the 16-bit arithmetic NOT checked (no clang to read the port): comparisons of unsigned and signed 16-bit values may differ", "-");
        return 0;
    }
    std::vector<std::string> files;
    for (const std::string& n : sorted_names(out_))
        if (n.ends_with(".c")) files.push_back(n);
    const std::map<std::string, std::string> texts = arith16::run(cache, *clang, out, files);
    for (const auto& [file, text] : texts) {
        const std::string* was = out_.find(file);
        if (!was) continue;
        const std::vector<std::string> a = split_lines(*was), b = split_lines(text);
        for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i)
            if (a[i] != b[i])
                note(mended_,
                     "the 8086's 16-bit arithmetic kept (an unsigned met by an int was unsigned; a sum was cut to 16 bits before it was compared or "
                     "made a long): a cast",
                     file);
    }
    return take_lines(out_, texts, false);
}

std::size_t PortedProgram::keep_old_layouts(base::cache::Cache& cache, const std::filesystem::path& clang, const std::filesystem::path& out) {
    static const Regex pointer(R"(\*|\[)");
    oldlayout::PointerParams loose;   // (the old-style functions kept: their pointer parameters)
    for (const auto& kv : fns_) {
        if (!kv.second.loose) continue;
        std::vector<bool>& at = loose[kv.second.name];
        at.clear();
        for (const Param& p : kv.second.params) at.push_back(pointer.test(p.type));
    }
    std::vector<std::string> files;
    for (const std::string& n : sorted_names(out_))
        if (n.ends_with(".c")) files.push_back(n);
    const oldlayout::Conversions found = oldlayout::run(cache, clang, out, files, loose);
    if (found.olds.empty()) return 0;
    std::map<std::string, std::string> texts = found.texts;
    for (const std::string& n : sorted_names(out_)) {   // (the records' definitions, wherever they are)
        if (!n.ends_with(".h") && !n.ends_with(".c")) continue;
        const auto converted = texts.find(n);
        std::string t = oldlayout::declare(converted == texts.end() ? out_.at(n) : converted->second, found.olds, found.found);
        if (n.ends_with(".c")) t = oldlayout::null_reads(t);   // (a NULL read through: the null segment, as on DOS)
        if (t != out_.at(n)) texts[n] = std::move(t);
    }
    const std::size_t changed = take_lines(out_, texts, true);
    note(mended_,
         "a record the program keeps as bytes (writes, reads, takes as char *): its old layout, its pointers two-byte handles (dos_ph, dos_hp)",
         text::join(with_names_of<std::vector<std::string>>(found.olds), ", "));
    for (const auto& r : found.refused)
        note(mended_, std::format("**a pointer member of a record kept old, taken by {}: not converted - look at it**", r.op), std::format("{}@{}", r.file, r.at));
    return changed;
}

std::size_t PortedProgram::lost_old_layout(const Files& texts) {
    std::map<std::string, std::set<std::string>> lines;
    std::vector<std::string> lost;
    for (const auto& [file, line] : old_layout_lines_) {
        auto [it, fresh] = lines.try_emplace(file);
        if (fresh)
            if (const std::string* t = texts.find(file)) it->second = with_names_of<std::set<std::string>>(split_lines(*t));
        if (!it->second.contains(line)) lost.push_back(std::format("{}: {}", file, text::trim(line).substr(0, 120)));
    }
    for (std::size_t i = 0; i < std::min<std::size_t>(40, lost.size()); ++i)
        note(mended_, "**lines the old-layout pass mended that did not reach the port - look at them**", lost[i]);
    return lost.size();
}

// ---- the program's assembly --------------------------------------------------------------------------------------------------------

tool::AsmSink PortedProgram::assembly_sink() const {
    tool::AsmSink sink;
    sink.asm_data = asm_data_;
    sink.renames = mending_.renames;
    sink.decl_rules = state_.decl_rules;
    for (const auto& [name, bytes] : asm_sizes_) sink.asm_sizes[name] = bytes;
    sink.aliases = state_.aliases;
    return sink;
}

void PortedProgram::take_assembly(tool::AsmSink sink, std::map<std::string, std::string> prototypes) {
    asm_data_ = std::move(sink.asm_data);
    mending_.renames = std::move(sink.renames);
    state_.decl_rules = std::move(sink.decl_rules);
    for (const auto& [name, bytes] : sink.asm_sizes) asm_sizes_.insert_or_assign(name, bytes);
    state_.aliases = std::move(sink.aliases);
    asm_protos_ = std::move(prototypes);
}

}  // namespace cb::port::pre_ansi
