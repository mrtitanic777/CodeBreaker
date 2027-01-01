#include "build/front/module.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <string_view>
#include <utility>

#include "build/codegen16/long_routines.hpp"
#include "build/front/code_view.hpp"
#include "build/front/known_value.hpp"
#include "build/front/lower.hpp"
#include "build/front/lower_whole.hpp"
#include "build/front/placing.hpp"

namespace cb::build::front {
namespace {

using Section = ObjectFile::Section;
using Reference = ObjectFile::Reference;
using ObjectSymbol = ObjectFile::Symbol;

// `C:\src\main.c`: MAIN
std::string module_name(std::string_view source) {
    source.remove_prefix(std::min(source.find_last_of("/\\:") + 1, source.size()));
    std::string name(source.substr(0, source.find_last_of('.')));
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return name;
}

class Module {
public:
    Module(Unit& unit, const ModuleOptions& options, const Generators& generators) : unit_(unit), types_(unit.types), is_16_(unit.target.is_16()), options_(options), generators_(generators) {}

    ObjectFile run() {
        out_.source = options_.source;
        out_.libraries = options_.libraries;
        for (const LinkerComment& c : unit_.comments) {
            if (c.kind == LinkerComment::Kind::Library) out_.libraries.push_back(c.text);
            else if (c.kind == LinkerComment::Kind::Linker) out_.linker_options.push_back(c.text);
            else out_.comments.push_back(c.text);
        }
        usual_sections();
        const std::size_t usual = out_.sections.size();
        segments_of_pragmas();
        if (options_.symbols) {
            debug_.emplace(unit_, options_.object, [this](const std::string& name) { return named_section(name, false); });
            find_statics();
        }
        std::vector<const VariableDeclaration*> waiting;    // made when something names them
        for (const ValueDeclaration* d : unit_.defined) {
            if (const auto* f = as<FunctionDeclaration>(d)) function(*f);
            else if (const auto* v = as<VariableDeclaration>(d); is_left_out_unused(*v)) waiting.push_back(v);
            else variable(*v);
        }
        for (bool more = true; more;) {
            more = false;
            for (const VariableDeclaration*& v : waiting) {
                if (v == nullptr || !symbols_.contains(v)) continue;
                variable(*std::exchange(v, nullptr));
                more = true;
            }
        }
        for (const auto& [number, d] : in_order_) {
            const ObjectSymbol& s = out_.symbols[static_cast<std::size_t>(number)];
            if (s.is_local && s.kind == ObjectSymbol::Kind::External && !failed_.contains(d))
                unit_.diagnostics.error(d->at, 2129, "static function '" + *d->name + "' declared but not defined");
        }
        if (unit_.registered_ends != 0) room_for_ends();
        if (has_floats_ && unit_.target.asks_for_floats) external("__fltused", false);      // (the library's printf and the like know floating numbers then)
        out_.is_32 = !is_16_;
        if (debug_) debug_sections();
        if (is_16_ && !unit_.target.is_rebuild) order_segments(usual);
        if (options_.notes != nullptr) note_symbols();
        if (!is_16_ && !unit_.target.in_omf) directives();
        return std::move(out_);
    }

private:
    // ---- sections
    int section(std::string_view name, std::string_view class_name, Section::Kind kind, int alignment, bool in_group) {
        for (std::size_t i = 0; i < out_.sections.size(); ++i)
            if (out_.sections[i].name == name && !out_.sections[i].is_common) return static_cast<int>(i);
        Section& s = out_.sections.emplace_back();
        s.name = name;
        s.class_name = class_name;
        s.kind = kind;
        s.alignment = alignment;
        s.in_group = in_group;
        return static_cast<int>(out_.sections.size()) - 1;
    }
    // One of its own for what the linker keeps once, of the kind of section `like`.
    int common_section(int like, int alignment) {
        Section s;
        s.name = at(like).name;
        s.class_name = at(like).class_name;
        s.kind = at(like).kind == Section::Kind::Zero ? Section::Kind::Data : at(like).kind;
        s.in_group = at(like).in_group;
        s.alignment = alignment;
        s.is_common = true;
        s.turn = ++turns_;
        out_.sections.push_back(std::move(s));
        return static_cast<int>(out_.sections.size()) - 1;
    }
    Section& at(int number) { return out_.sections[static_cast<std::size_t>(number)]; }
    // Where the tables of a function stand that others would have in `usual`: with a function in a section of its own that is one of their own, too,
    // for what they name would keep every function otherwise.
    int section_of_tables(int function, int usual) {
        if (is_16_ || unit_.target.in_omf || !at(function).is_common) return usual;
        const auto [known, is_new] = tables_.try_emplace({function, usual});
        if (is_new) {
            known->second = common_section(usual, at(usual).alignment);
            at(known->second).belongs_to = function;
        }
        return known->second;
    }

    void usual_sections() {
        if (is_16_) {
            std::string code = options_.code_segment;
            if (code.empty()) code = unit_.target.far_code() ? module_name(options_.source) + "_TEXT" : "_TEXT";
            code_ = section(code, options_.code_class, Section::Kind::Code, code_alignment(), false);
            data_ = section("_DATA", "DATA", Section::Kind::Data, 2, true);
            constants_ = section("CONST", "CONST", Section::Kind::Constants, 2, true);
            zero_ = section("_BSS", "BSS", Section::Kind::Zero, 2, true);
        } else if (unit_.target.in_omf) {
            code_ = section(options_.code_segment.empty() ? "_TEXT" : options_.code_segment, "CODE", Section::Kind::Code, unit_.target.favours_size ? 1 : 16, false);
            data_ = section("_DATA", "DATA", Section::Kind::Data, 4, true);
            constants_ = section("CONST", "DATA", Section::Kind::Constants, 4, true);
            zero_ = section("_BSS", "BSS", Section::Kind::Zero, 4, true);
        } else {
            code_ = section(options_.code_segment.empty() ? ".text" : options_.code_segment, "", Section::Kind::Code, 16, false);
            data_ = section(".data", "", Section::Kind::Data, 8, false);
            constants_ = section(".rdata", "", Section::Kind::Constants, 8, false);
            zero_ = section(".bss", "", Section::Kind::Zero, 8, false);
        }
    }
    // What #pragma data_seg and code_seg name is there, if nothing goes into it too. (A segment of data is never in DGROUP.)
    void segments_of_pragmas() {
        if (!is_16_ && !unit_.target.in_omf) return;
        for (const NamedSegment& s : unit_.segments)
            if (s.kind != NamedSegment::Kind::Unknown) named_section(*s.name, s.kind == NamedSegment::Kind::Code);
    }
    // Behind the `usual` ones come the segments of data that the source names, the last named first, then other data, then code. (Measured with 1.52c.)
    void order_segments(std::size_t usual) {
        const int named = static_cast<int>(unit_.segments.size());
        for (std::size_t i = usual; i < out_.sections.size(); ++i) {
            Section& s = out_.sections[i];
            const auto known = std::ranges::find_if(unit_.segments, [&](const NamedSegment& n) { return *n.name == s.name; });
            const bool is_named = known != unit_.segments.end() && s.kind == Section::Kind::Data && !is_of_start_up(s.name);
            s.place = is_named ? named - static_cast<int>(known - unit_.segments.begin()) : s.kind == Section::Kind::Code ? named + 2 : named + 1;
        }
    }
    static bool is_of_start_up(std::string_view name) { return name == "XIFU" || name == "XIFL" || name == "XIFM"; }
    // The class a pragma gives a segment, or else the usual one.
    std::string_view class_of(std::string_view name, std::string_view usual) const {
        const auto known = std::ranges::find_if(unit_.segments, [&](const NamedSegment& s) { return *s.name == name; });
        return known != unit_.segments.end() && known->class_name != nullptr ? std::string_view(*known->class_name) : usual;
    }
    // The table _fatexit writes to is put together from all object files: a far address for each call. Without it there is room for 32.
    // (1.52c takes the other table in the medium and the compact model, and its programs forget what comes after the 32nd)
    void room_for_ends() {
        const bool far = unit_.target.far_code();
        for (const std::string_view name : far ? std::array{"XOB", "XO", "XOE"} : std::array{"XOFB", "XOF", "XOFE"}) section(name, "BSS", Section::Kind::Zero, 2, false);
        at(section(far ? "XO" : "XOF", "BSS", Section::Kind::Zero, 2, false)).zeros += 4 * unit_.registered_ends;
    }
    int named_section(std::string_view name, bool is_code) {
        if (name == "_CODE") return code_;
        if (name == "_DATA") return data_;
        if (name == "_CONST" || name == "CONST") return constants_;
        // The start-up code's tables of constructors: a program's own, and those of `#pragma init_seg(lib)` and `(compiler)`. They stand between two
        // marks, and all five are named in their order: LINK keeps the order it first sees, and the library's marks may come later.
        if (is_16_ && is_of_start_up(name)) {
            for (const std::string_view each : {"XIFCB", "XIFU", "XIFL", "XIFM", "XIFCE"}) section(each, "DATA", Section::Kind::Data, 2, false);
            return section(name, "DATA", Section::Kind::Data, 2, false);
        }
        if (is_16_) return section(name, class_of(name, is_code ? options_.code_class : "FAR_DATA"), is_code ? Section::Kind::Code : Section::Kind::Data, is_code ? code_alignment() : 2, false);
        if (unit_.target.in_omf) return section(name, class_of(name, is_code ? "CODE" : "FAR_DATA"), is_code ? Section::Kind::Code : Section::Kind::Data, 4, false);
        const bool is_table = name.starts_with(".xdata");     // (of exceptions: nobody writes there)
        return section(name, "", is_code ? Section::Kind::Code : is_table ? Section::Kind::Constants : Section::Kind::Data, is_code ? 16 : 8, false);
    }
    // A segment of this module's own for far data: the first with room for so much, else a new one. (Measured with 1.52c.)
    static constexpr std::size_t kSegment = 0x10000;
    int far_data(std::size_t size, std::uint32_t alignment) {
        for (const int s : far_data_)
            if (!is_16_ || (at(s).bytes.size() + alignment - 1) / alignment * alignment + size <= kSegment) return s;
        return new_far_data();
    }
    int new_far_data() {
        // (segments of code that the source names have their numbers behind it)
        const auto code = std::ranges::count_if(unit_.segments, [](const NamedSegment& s) { return s.kind == NamedSegment::Kind::Code; });
        return far_data_.emplace_back(section(module_name(options_.source) + std::to_string(out_.sections.size() + 1 - static_cast<std::size_t>(code)) + "_DATA", "FAR_DATA", Section::Kind::Data, 16, false));
    }

    // Where a huge array of more than 64 KB begins in its first segment: so that no element lies across the first border. (Measured with 1.52c,
    // which refuses one that would need the same at a second border.)
    std::uint32_t start_of_huge(const VariableDeclaration& v, std::uint32_t size) {
        QualifiedType element = v.type;
        while (const auto* const a = as<ArrayType>(element.type)) element = a->element;
        const auto start = static_cast<std::uint32_t>(kSegment % types_.size_of(element));
        if (start != 0 && start + size > 2 * kSegment) unit_.diagnostics.error(v.at, 2900, "'" + *v.name + "' : huge array cannot be aligned to segment boundary");
        return start;
    }
    // It has segments of its own, one behind the other; what is left of the last one is there for other data.
    void huge_variable(const VariableDeclaration& v) {
        const std::uint32_t start = start_of_huge(v, static_cast<std::uint32_t>(value_.size()));
        value_.insert(value_.begin(), start, 0);
        const std::vector<Reference> references = std::exchange(references_, {});
        int first = -1;
        for (std::size_t from = 0; from < value_.size(); from += kSegment) {
            const int in = new_far_data();
            if (first < 0) first = in;
            const std::size_t end = std::min(from + kSegment, value_.size());
            at(in).bytes.assign(value_.begin() + static_cast<std::ptrdiff_t>(from), value_.begin() + static_cast<std::ptrdiff_t>(end));
            for (Reference r : references) {
                r.at += start;
                if (r.at < from || r.at >= end) continue;
                r.at -= static_cast<std::uint32_t>(from);
                at(in).references.push_back(r);
            }
        }
        define(&v, first, start);
    }

    // 16 bits: Visual C++ 1.52c has its functions at even places whatever is asked for; with /Oh, no switch of its own, they stand close.
    int code_alignment() const { return unit_.target.is_shortest ? 1 : 2; }
    static void align(std::vector<std::uint8_t>& bytes, std::size_t to, std::uint8_t with) {
        while (bytes.size() % to != 0) bytes.push_back(with);
    }

    // (with 32 bits Microsoft gives each variable a place that begins at 4 at least; a rebuilt module's stand as close as the original's)
    std::uint32_t alignment_of(const VariableDeclaration& v) const { return std::max<std::uint32_t>(types_.alignment_of(v.type), is_16_ || unit_.target.in_omf ? 1 : 4); }

    // ---- symbols
    int external(const std::string& name, bool is_function) {
        const auto [known, is_new] = externals_.emplace(name, static_cast<int>(out_.symbols.size()));
        if (is_new) {
            ObjectSymbol& s = out_.symbols.emplace_back();
            s.name = name;
            s.is_function = is_function;
        }
        return known->second;
    }
    int symbol_of(const ValueDeclaration* d) {
        const auto [known, is_new] = symbols_.emplace(d, static_cast<int>(out_.symbols.size()));
        if (is_new) {
            in_order_.emplace_back(known->second, d);
            const auto* v = as<VariableDeclaration>(d);
            ObjectSymbol& s = out_.symbols.emplace_back();
            s.name = object_name(unit_, *d);
            if (v != nullptr && v->is_local) s.name += "$S" + std::to_string(d->order);
            s.is_local = d->storage == Storage::Static;
            s.is_function = d->kind == DeclarationKind::Function;
            if (const auto* f = as<FunctionDeclaration>(d); f != nullptr && f->stand_in != nullptr) {
                const int number = known->second, other = symbol_of(f->stand_in);     // (which may move the symbols and what is known)
                out_.symbols[static_cast<std::size_t>(number)].stand_in = other;
                return number;
            }
        }
        return known->second;
    }
    void define(const ValueDeclaration* d, int in, std::uint32_t offset) {
        const int number = symbol_of(d);
        ObjectSymbol& s = out_.symbols[static_cast<std::size_t>(number)];
        s.kind = ObjectSymbol::Kind::Defined;
        s.section = in;
        s.offset = offset;
        if (d->attributes.is_export && (!is_16_ || !unit_.target.is_for_windows || unit_.target.is_library || unit_.target.windows_entry || unit_.target.reduced_entry || unit_.target.names_exports)) out_.exports.push_back(number);     // (not of a program made with /GA: it takes no entry of Windows')
    }

    static bool is_constant(QualifiedType type) {
        bool is_const = type.qualifiers.is_const;
        while (const auto* const a = as<ArrayType>(type.type)) {
            type = a->element;
            is_const |= type.qualifiers.is_const;
        }
        return is_const;
    }

    // Every variable is made, named or not, but for the constants of C++ that are this file's own: those only where one is asked for in
    // memory, not where its value was put in its place. (Measured with 1.52c, 2.0 and 4.0.)
    bool is_left_out_unused(const VariableDeclaration& v) const {
        return unit_.target.is_cpp() && v.storage == Storage::Static && v.initializer != nullptr && !v.is_implicit && !v.attributes.is_export && is_constant(v.type) && segment_given(v) == nullptr;
    }

    // (to be told of does not count as being named)
    bool is_there(const VariableDeclaration& v) const { return !is_left_out_unused(v) || symbols_.contains(&v); }

    // Where a variable based on _CODE stands: with its function, or in the segment the code had where it was declared.
    int among_code(const VariableDeclaration& v) {
        if (v.code_segment != nullptr) return named_section(*v.code_segment, true);
        const bool is_with_function = v.is_local || v.is_implicit || unit_.target.is_rebuild;
        return is_with_function && code_now_ >= 0 ? code_now_ : code_;
    }

    // ---- functions
    void function(const FunctionDeclaration& f) {
        const int in = f.segment != nullptr ? named_section(*f.segment, true) : code_;
        code_now_ = in;
        const auto refuse = [&](std::string_view why) {
            failed_.emplace(&f, true);
            unit_.diagnostics.error(f.at, 1001, "'" + *f.name + "' : not compiled: " + std::string(why));
        };
        const bool is_kept_once = f.attributes.is_common && f.storage != Storage::Static, is_common = is_kept_once || unit_.target.functions_apart;
        const auto its_section = [&] {
            if (!is_common) return in;
            const int made = common_section(in, at(in).alignment);
            at(made).is_alone = !is_kept_once;
            return made;
        };
        std::string why = optimized(f, its_section, true);
        if (!why.empty() && is_16_ && !f.options.optimizes) why = optimized(f, its_section, false);     // (what the quick generator does not know)
        if (!why.empty() && !is_16_ && generators_.whole) why = whole(f, its_section);
        if (!why.empty()) return refuse(why);
        // (a far function that makes near calls, or reads what is among the code by CS, stays in its segment)
        if (is_common && is_16_) out_.symbols[static_cast<std::size_t>(symbol_of(&f))].is_far = in == code_ && !needs_its_segment_ && unit_.target.of_code(f.function_type()->distance) == Distance::Far;
        if (is_16_ && (*f.name == "main" || *f.name == "WinMain" || *f.name == "LibMain")) external("__acrtused", false);
    }

    // The frame is the routine's: it marks the frame, sets DS and checks the stack, whatever the switches say of that.
    void frame_by_helper(Lowered& l) {
        codegen16::Function& f = l.function;
        f.frame_helper = l.symbol({Symbol::Kind::Routine, nullptr, nullptr, unit_.arena.name(options_.frame_helper)});
        f.windows_entry = f.marked = false;
        f.stack_check = 0;
    }

    // The function made by one of the generators and put into its section; else why not.
    template <class Where>
    std::string optimized(const FunctionDeclaration& f, const Where& its_section, bool may_be_quick) {
        if (!generators_.optimizing) return "no generator for it";
        if (f.options.moves_stack) return "_alloca";
        if (f.frame != nullptr) return "objects to unwind";
        try {
            Lowered l = lower(unit_, f, may_be_quick);
            const bool has_floats = std::ranges::any_of(l.function.pool, [](const codegen16::Node& n) { return codegen16::is_float(n.type); });
            l.function.library_name = [&](const std::string& name) { return l.symbol({Symbol::Kind::Routine, nullptr, nullptr, unit_.arena.name("_" + name)}); };
            if (!options_.frame_helper.empty()) frame_by_helper(l);
            const std::string better = "a loop that the other generator does better";
            const bool may_be_better = is_whole_better(f, l.function);
            if (may_be_better && !l.function.favour_size) return better;
            const codegen16::Result made = generators_.optimizing(l.function);
            if (!made.made) return made.why.empty() ? "not known" : made.why;
            if (may_be_better && generators_.whole(lower_whole(unit_, f)->function).code.bytes.size() <= made.code.bytes.size()) return better;
            constexpr std::int32_t kCS = 9;     // (codegen16/machine.hpp)
            needs_its_segment_ = std::ranges::any_of(made.code.fixups, [](const codegen16::Fixup& x) { return x.kind == codegen16::Fixup::Kind::NearCall && x.symbol != codegen16::kThisFunction; }) ||
                          std::ranges::any_of(l.function.pool, [](const codegen16::Node& n) { return (n.op == codegen16::Op::Call && n.a != nullptr && n.a->type != codegen16::Type::Far) || (n.op == codegen16::Op::SegmentRegister && n.value == kCS); });
            for (const TextExpression* const t : f.texts) placed_texts_.emplace(t, text(*t));
            const int in = its_section();
            const std::uint32_t start = place(f, in, made.code, l.symbols);
            if (has_floats || f.drops_float) has_floats_ = true;
            if (made.code.no_frame) frame_record(f, in, start, made.code);
            if (debug_) describe(f, l, made.code);
            if (options_.line_numbers && !is_16_ && (made.code.lines.empty() || made.code.lines.front().at != 0)) add_line(in, start, f.body->at);      // (the way in)
            if (options_.line_numbers)
                for (const codegen16::MachineCode::Line& line : made.code.lines) add_line(in, start + line.at, l.lines[line.line]);
            if (options_.notes != nullptr) {
                ListingNotes::Function& n = note_function(f, made.code, l.locals);
                for (const codegen16::MachineCode::Line& line : made.code.lines) note_line(n, line.at, l.lines[line.line]);
            }
            return {};
        } catch (const NotTaken& e) {
            return e.what();
        }
    }
    bool is_whole_better(const FunctionDeclaration& f, const codegen16::Function& function) {
        if (!generators_.is_whole_better || is_16_) return false;
        std::set<int> met;
        const bool has_loop = std::ranges::any_of(function.body, [&](const codegen16::Step& s) {
            if (s.kind == codegen16::Step::Kind::Label) met.insert(s.label);
            return (s.kind == codegen16::Step::Kind::Jump || s.kind == codegen16::Step::Kind::Branch) && met.contains(s.label);
        });
        if (!has_loop) return false;
        try {
            return generators_.is_whole_better(lower_whole(unit_, f)->function);
        } catch (const NotTaken&) {
            return false;
        }
    }
    template <class Where>
    std::string whole(const FunctionDeclaration& f, const Where& its_section) {
        try {
            const std::unique_ptr<LoweredWhole> l = lower_whole(unit_, f);
            has_floats_ |= std::ranges::any_of(l->function.pool, [](const codegen32::whole::Node& n) { return codegen32::whole::is_float(n.type); });
            const codegen32::whole::Result made = generators_.whole(l->function);
            const int in = its_section();
            const std::uint32_t start = place(f, in, made.code, l->symbols);
            if (made.code.no_frame) frame_record(f, in, start, made.code);
            if (debug_) describe(f, *l, made);
            if (options_.line_numbers) {
                if (made.lines.empty() || made.lines.front().at != 0) add_line(in, start, f.body->at);       // (the way in)
                const Position* before = nullptr;
                for (const codegen32::whole::Result::Line& line : made.lines) {
                    // (two blocks on one line are one line)
                    const Position& place = l->lines[line.line];
                    if (before == nullptr || before->file != place.file || before->line != place.line) add_line(in, start + line.at, place);
                    before = &place;
                }
            }
            if (options_.notes != nullptr) {
                ListingNotes::Function& n = note_function(f, made.code, l->locals, made.places);
                n.body = made.body;
                for (const codegen32::whole::Result::Line& line : made.lines) note_line(n, line.at, l->lines[line.line]);
            }
            if (f.frame != nullptr) {
                Frame& frame = frames_[&f];
                frame.cleanups = made.cleanups;
                frame.handlers = made.catches;
                for (const auto& [v, number] : l->locals) frame.places[v] = made.places.at(static_cast<std::size_t>(number));
                for (const VariableDeclaration* const v : f.frame->parts) function_of_part_[v] = in;
            }
            for (std::size_t i = 0; i < made.scopes.size(); ++i) scope_entry(f, made.scopes[i], i == 0);
            for (const codegen32::whole::ScopeEntry& s : made.scopes) part_record(f, in, s);
            return {};
        } catch (const NotTaken& e) {
            return e.what();
        } catch (const std::logic_error& e) {
            return std::string("the generator's own fault: ") + e.what();
        }
    }
    // ---- for a listing
    ListingNotes::Function& note_function(const FunctionDeclaration& f, const codegen16::MachineCode& code, const std::map<const VariableDeclaration*, int>& locals, const std::vector<int>& places = {}) {
        using Home = codegen16::MachineCode::Home;
        ListingNotes::Function& n = options_.notes->functions.emplace_back();
        n.name = *f.name;
        n.symbol = symbol_of(&f);
        n.size = static_cast<std::uint32_t>(code.bytes.size());
        n.body = code.body;
        n.has_frame = !code.no_frame;
        n.is_far = unit_.target.of_code(f.function_type()->distance) == Distance::Far;
        n.last_line = f.end.line;
        n.is_of_source = unit_.files.name(f.end.file) == options_.source;
        // (places without a frame are counted from the return address, which has EBP as it was before it otherwise)
        const std::int32_t below = n.has_frame ? 0 : 4;
        for (const auto& [number, v] : by_number(locals)) {
            const auto i = static_cast<std::size_t>(number);
            Home h;
            if (!code.homes.empty()) h = i < code.homes.size() ? code.homes[i] : Home{};
            else if (i < places.size()) h = {Home::Kind::Frame, places[i]};
            if (h.kind == Home::Kind::Nowhere || v->name == nullptr) continue;
            const bool in_register = h.kind == Home::Kind::Register;
            n.variables.push_back({*v->name, in_register, in_register ? h.at : h.at + below, types_.size_of(v->type)});
        }
        note_arrivals(n, f);
        note_line(n, 0, f.body->at);
        return n;
    }
    // A parameter that is kept in a register was on the stack before.
    void note_arrivals(ListingNotes::Function& n, const FunctionDeclaration& f) const {
        const Convention how = convention_of(unit_, *f.function_type(), f.name);
        if ((how != Convention::Cdecl && how != Convention::Stdcall && how != Convention::Thiscall) || rules_of(unit_, *f.function_type(), f.name) != nullptr) return;
        const std::uint32_t word = is_16_ ? 2 : 4;
        std::int32_t at = is_16_ && !n.is_far ? 4 : is_16_ ? 6 : 8;
        std::vector<ListingNotes::Variable> found;
        for (const ParameterDeclaration* const p : f.parameters) {
            const std::uint32_t size = types_.size_of(p->type);
            if (p->name != nullptr) {
                const auto known = std::ranges::find(n.variables, *p->name, &ListingNotes::Variable::name);
                // (something else came before them, such as where a record is to be put)
                if (known != n.variables.end() && !known->in_register && known->at != at) return;
                if (known != n.variables.end() && known->in_register) found.push_back({*p->name, false, at, size});
            }
            at += static_cast<std::int32_t>((size + word - 1) / word * word);
        }
        if (f.function_type()->result->is_class()) return;
        n.variables.insert(n.variables.end(), found.begin(), found.end());
    }
    void note_line(ListingNotes::Function& n, std::uint32_t where, const Position& place) {
        std::vector<std::string>& files = options_.notes->files;
        const std::string& name = unit_.files.name(place.file);
        const auto known = std::ranges::find(files, name);
        const auto file = static_cast<std::uint32_t>(known - files.begin());
        if (known == files.end()) files.push_back(name);
        if (where == 0 && n.lines.size() == 1) n.lines.pop_back();       // (the way in has the line of the first statement, when that one begins there)
        n.lines.push_back({where, place.line, file});
    }
    void note_value(std::uint32_t offset, ListingNotes::Value::Kind kind, std::uint32_t size) {
        if (options_.notes != nullptr) value_notes_.insert_or_assign(offset, ListingNotes::Value{kind, size});
    }
    void put_notes(int in, std::uint32_t start) {
        if (options_.notes == nullptr) return;
        for (const auto& [offset, v] : value_notes_) options_.notes->value(in, start + offset, v.kind, v.size);
        value_notes_.clear();
    }
    void note_symbols() {
        for (const auto& [number, d] : in_order_) {
            const auto* const f = as<FunctionDeclaration>(d);
            const auto* const v = as<VariableDeclaration>(d);
            if (is_16_ && (f != nullptr ? unit_.target.of_code(f->function_type()->distance) == Distance::Far : v != nullptr && is_far(unit_, *v))) options_.notes->far.insert(number);
            if (d->name != nullptr) options_.notes->names.push_back({*d->name, word_of(d->type), f != nullptr ? 0 : types_.size_of(d->type), number});
            if (f == nullptr) {
                options_.notes->sizes.emplace(number, types_.size_of(d->type));
            } else if (!is_16_) {
                if (const auto taken = taken_by(*f)) options_.notes->taken.emplace(number, *taken);
            }
        }
    }
    // The few words /Fs has for types.
    std::string word_of(QualifiedType type) const {
        switch (type->kind) {
        case TypeKind::Bool: case TypeKind::Char: case TypeKind::SignedChar: return "char";
        case TypeKind::UnsignedChar: return "unsigned char";
        case TypeKind::Short: case TypeKind::Int: case TypeKind::Enum: return "int";
        case TypeKind::UnsignedShort: case TypeKind::UnsignedInt: return "unsigned int";
        case TypeKind::Long: return "long";
        case TypeKind::UnsignedLong: return "unsigned long";
        case TypeKind::Float: return "float";
        case TypeKind::Double: case TypeKind::LongDouble: return "double";
        case TypeKind::Segment: return "_segment";
        case TypeKind::Function: return unit_.target.of_code(static_cast<const FunctionType*>(type.type)->distance) == Distance::Far ? "far function" : "near function";
        case TypeKind::Pointer: {
            const QualifiedType to = static_cast<const PointerType*>(type.type)->to;
            const bool is_huge = !to->is_function() && to.qualifiers.distance == Distance::Huge;
            return is_huge ? "huge pointer" : types_.size_of(type) > 2 ? "far pointer" : "near pointer";
        }
        default: return "struct/array";
        }
    }
    // What a function of 32 bits takes from the stack beside its return address; nothing: not known.
    std::optional<std::uint32_t> taken_by(const FunctionDeclaration& f) const {
        const FunctionType& type = *f.function_type();
        std::uint32_t size = f.of != nullptr && !f.is_static_member ? 4 : 0;
        bool are_numbers = true;
        for (const QualifiedType& p : type.parameters) {
            size += (types_.size_of(p) + 3) & ~3U;
            are_numbers &= types_.size_of(p) <= 4 && p->is_scalar() && !p->is_floating();
        }
        const bool gives_record = type.result->is_class() && !codegen32::whole::in_registers(static_cast<int>(types_.size_of(type.result)));
        constexpr std::uint32_t kInRegisters = 8;
        switch (rules_of(unit_, type, f.name) != nullptr ? Convention::Pascal : convention_of(unit_, type, f.name)) {
        case Convention::Cdecl: return 0;
        case Convention::Stdcall: return gives_record ? std::nullopt : std::optional(size);
        case Convention::Thiscall: return gives_record ? std::nullopt : std::optional(size - 4);
        case Convention::Fastcall: return gives_record || !are_numbers ? std::nullopt : std::optional(size > kInRegisters ? size - kInRegisters : 0);
        default: return std::nullopt;
        }
    }

    // ---- for a debugger
    void add_line(int in, std::uint32_t where, const Position& place) {
        const std::string& name = unit_.files.name(place.file);
        std::uint32_t file = 0;
        if (name != options_.source) {
            const auto known = std::ranges::find(out_.other_sources, name);
            file = static_cast<std::uint32_t>(known - out_.other_sources.begin()) + 1;
            if (known == out_.other_sources.end()) out_.other_sources.push_back(name);
        }
        at(in).lines.push_back({where, place.line, file});
    }
    // The static variables of each function, by the scope of its body.
    void find_statics() {
        for (const ValueDeclaration* d : unit_.defined) {
            const auto* v = as<VariableDeclaration>(d);
            if (v == nullptr || !v->is_local || v->name == nullptr) continue;
            const Scope* outermost = nullptr;
            for (const Scope* s = v->scope; s != nullptr && (s->kind() == ScopeKind::Block || s->kind() == ScopeKind::Function); s = s->outer()) outermost = s;
            statics_[outermost].push_back(v);
        }
    }
    CodeView::Function described(const FunctionDeclaration& f, std::size_t size) {
        CodeView::Function d;
        d.declaration = &f;
        d.symbol = symbol_of(&f);
        d.size = static_cast<std::uint32_t>(size);
        if (const auto known = statics_.find(f.body->scope); known != statics_.end())
            for (const VariableDeclaration* v : known->second)
                if (is_there(*v)) d.statics.push_back({v, symbol_of(v)});
        return d;
    }
    // The variables in the order they were met: the parameters first.
    static std::vector<std::pair<int, const VariableDeclaration*>> by_number(const std::map<const VariableDeclaration*, int>& locals) {
        std::vector<std::pair<int, const VariableDeclaration*>> all;
        for (const auto& [v, number] : locals) all.emplace_back(number, v);
        std::ranges::sort(all);
        return all;
    }
    static void put_homes(CodeView::Function& d, const std::map<const VariableDeclaration*, int>& locals, const codegen16::MachineCode& code) {
        for (const auto& [number, v] : by_number(locals)) {
            if (static_cast<std::size_t>(number) >= code.homes.size()) continue;
            using Home = codegen16::MachineCode::Home;
            const Home& h = code.homes[static_cast<std::size_t>(number)];
            if (h.kind == Home::Kind::Nowhere) continue;
            d.variables.push_back({v, {h.kind == Home::Kind::Frame ? CodeView::Place::Kind::Frame : CodeView::Place::Kind::Register, h.at}});
        }
    }
    // Code that is a block's: the block reaches as far as those in it.
    static void reach(CodeView::Function& d, int block, std::uint32_t begin, std::uint32_t end) {
        for (int n = block; n > 0; n = d.blocks.at(static_cast<std::size_t>(n)).outer) {
            CodeView::Block& to = d.blocks.at(static_cast<std::size_t>(n));
            to.begin = to.end == 0 ? begin : std::min(to.begin, begin);
            to.end = std::max(to.end, end);
        }
    }
    void describe(const FunctionDeclaration& f, const Lowered& l, const codegen16::MachineCode& code) {
        CodeView::Function d = described(f, code.bytes.size());
        d.body = code.body;
        d.end = std::max(code.body, code.end);
        put_homes(d, l.locals, code);
        if (!code.blocks.empty()) {
            for (std::size_t i = 0; i < l.blocks.size(); ++i) d.blocks.push_back({l.blocks[i], l.function.blocks.at(i), 0, 0});
            for (const codegen16::MachineCode::Block& b : code.blocks) reach(d, b.number, b.begin, b.end);
        }
        debug_->function(d);
    }
    void describe(const FunctionDeclaration& f, const LoweredWhole& l, const codegen32::whole::Result& made) {
        CodeView::Function d = described(f, made.code.bytes.size());
        d.body = made.body;
        d.end = made.end;
        if (!made.code.homes.empty()) put_homes(d, l.locals, made.code);
        else for (const auto& [number, v] : by_number(l.locals))
            if (static_cast<std::size_t>(number) < made.places.size()) d.variables.push_back({v, {CodeView::Place::Kind::Frame, made.places[static_cast<std::size_t>(number)]}});
        if (l.blocks.size() > 1) {
            for (const LoweredWhole::Block& b : l.blocks) d.blocks.push_back({b.scope, b.outer, 0, 0});
            for (std::size_t i = 0; i < made.lines.size(); ++i) reach(d, l.lines.block_of(made.lines[i].line), made.lines[i].at, i + 1 < made.lines.size() ? made.lines[i + 1].at : made.end);
        }
        debug_->function(d);
    }
    // .debug$F, as Microsoft's compiler writes it whether a debugger is asked for or not: how a function without EBP as its frame uses the stack.
    struct FrameRecord {
        std::uint32_t begin = 0, size = 0, locals = 0, parameters = 0, prolog = 0, flags = 0;
    };
    static constexpr std::uint32_t kOfTry = 0x08, kUsesEbp = 0x10;     // (of the flags, whose lowest bits count the registers saved)
    void put_record(const FunctionDeclaration& f, int code_section, const FrameRecord& r) {
        if (is_16_ || unit_.target.in_omf) return;
        const auto [known, is_new] = frame_records_.try_emplace(at(code_section).is_common ? code_section : -1);
        if (is_new) {
            Section s;
            s.name = ".debug$F";
            s.kind = Section::Kind::Debug;
            s.alignment = 1;
            if (at(code_section).is_common) {
                s.is_common = true;
                s.belongs_to = code_section;
                s.turn = ++turns_;
            }
            out_.sections.push_back(std::move(s));
            known->second = static_cast<int>(out_.sections.size()) - 1;
        }
        const int in = known->second;
        std::vector<std::uint8_t>& bytes = at(in).bytes;
        at(in).references.push_back({static_cast<std::uint32_t>(bytes.size()), ObjectFile::Reference::Kind::Image32, symbol_of(&f)});
        const auto put = [&](std::uint32_t v, int size) {
            for (; size > 0; --size, v >>= 8) bytes.push_back(static_cast<std::uint8_t>(v));
        };
        put(r.begin, 4);
        put(r.size, 4);
        put(r.locals / 4, 4);
        put(r.parameters / 4, 2);
        put(std::min<std::uint32_t>(r.prolog, 0xFF), 1);
        put(r.flags, 1);
    }
    void frame_record(const FunctionDeclaration& f, int in, std::uint32_t start, const codegen16::MachineCode& code) {
        const codegen16::MachineCode::NoFrame& stack = *code.no_frame;
        put_record(f, in, {.size = at(in).size() - start, .locals = static_cast<std::uint32_t>(stack.room), .parameters = static_cast<std::uint32_t>(stack.parameters),
                           .prolog = code.body, .flags = static_cast<std::uint32_t>(stack.saved) | (stack.saves_ebp ? kUsesEbp : 0)});
    }
    // A filter, or the body of a __finally: the library calls it, with the function's EBP.
    void part_record(const FunctionDeclaration& f, int in, const codegen32::whole::ScopeEntry& s) {
        const std::uint32_t begin = s.is_finally ? s.handler : s.filter;
        if (s.end > begin) put_record(f, in, {.begin = begin, .size = s.end - begin, .flags = kOfTry});
    }
    void debug_sections() {
        for (const ValueDeclaration* d : unit_.defined) {
            // (the compiler's own names begin with a mark of theirs)
            const auto* v = as<VariableDeclaration>(d);
            if (v != nullptr && !v->is_local && v->name != nullptr && !v->name->starts_with('?') && !v->name->starts_with('$') && is_there(*v)) debug_->variable(*v, symbol_of(v));
        }
        CodeView::Parts made = debug_->finish();
        const auto put = [&](std::string_view name, std::string_view class_name, CodeView::Part& part) {
            Section& s = at(section(name, class_name, Section::Kind::Debug, 1, false));
            s.bytes = std::move(part.bytes);
            s.references = std::move(part.references);
        };
        const bool in_omf = is_16_ || unit_.target.in_omf;
        put(in_omf ? "$$SYMBOLS" : ".debug$S", "DEBSYM", made.symbols);
        put(in_omf ? "$$TYPES" : ".debug$T", "DEBTYP", made.types);
    }

    // What the run-time library reads of a __try: the one around it, its filter, its handler.
    void scope_entry(const FunctionDeclaration& f, const codegen32::whole::ScopeEntry& s, bool is_first) {
        const int in = section_of_tables(code_section_, constants_);
        std::vector<std::uint8_t>& bytes = at(in).bytes;
        if (is_first) {
            align(bytes, 8, 0);
            for (const std::uint32_t to : scope_tables_) write(at(code_section_).bytes, to, bytes.size(), 4);
        }
        const std::size_t start = bytes.size();
        bytes.resize(start + 12);
        if (options_.notes != nullptr) options_.notes->value(in, static_cast<std::uint32_t>(start), ListingNotes::Value::Kind::Number, 4);
        write(bytes, start, static_cast<std::uint32_t>(s.parent), 4);
        const auto code = [&](std::size_t where, std::uint32_t place) {
            write(bytes, where, place, 4);
            at(in).references.push_back({static_cast<std::uint32_t>(where), Reference::Kind::Offset32, symbol_of(&f), -1});
        };
        if (!s.is_finally) code(start + 4, s.filter);
        code(start + 8, s.handler);
    }

    // What the linker adds to an instruction of the 8087 to make it an interrupt of the emulator's: names of the library, whose values are that
    // difference. With a segment register of its own there is one for the prefix too.
    void emulator_marks(int in, std::uint32_t where, std::int32_t how) {
        const auto mark = [&](const char* name, std::uint32_t place) { at(in).references.push_back({place, Reference::Kind::Offset16, external(name, false), -1}); };
        switch (how) {
        case codegen16::Fixup::kWaits: mark("FIWRQQ", where); break;
        case 8: mark("FIERQQ", where); break;
        case 9: mark("FICRQQ", where); mark("FJCRQQ", where + 1); break;
        case 10: mark("FISRQQ", where); mark("FJSRQQ", where + 1); break;
        case 11: mark("FIARQQ", where); mark("FJARQQ", where + 1); break;
        default: mark("FIDRQQ", where); break;
        }
    }
    bool is_far_function(const ValueDeclaration& d) const {
        const auto* const f = as<FunctionDeclaration>(&d);
        return f != nullptr && unit_.target.of_code(f->function_type()->distance) == Distance::Far;
    }
    std::uint32_t place(const FunctionDeclaration& f, int in, const codegen16::MachineCode& code, const std::vector<Symbol>& symbols) {
        constexpr std::uint8_t kNop = 0x90;
        align(at(in).bytes, is_16_ ? static_cast<std::size_t>(code_alignment()) : f.options.favour_size || !f.options.optimizes ? 1 : 16, kNop);
        const auto start = static_cast<std::uint32_t>(at(in).bytes.size());
        at(in).bytes.insert(at(in).bytes.end(), code.bytes.begin(), code.bytes.end());
        // (2.0 fills up behind each function, the last one too, unless the function is alone in its section or needs no speed)
        if (!is_16_ && f.options.optimizes && !f.options.favour_size && !at(in).is_common) align(at(in).bytes, 16, kNop);
        define(&f, in, start);
        if (at(in).turn == 0) at(in).turn = ++turns_;
        code_section_ = in;
        scope_tables_.clear();
        std::map<const TextExpression*, Placed> texts;
        std::optional<std::uint32_t> storage;
        for (const codegen16::Fixup& x : code.fixups) {
            Reference r;
            r.at = start + x.at;
            using Kind = codegen16::Fixup::Kind;
            if (x.kind == Kind::Emulator) {
                emulator_marks(in, r.at, x.plus);
                continue;
            }
            switch (x.kind) {
            case Kind::Offset: r.kind = is_16_ ? Reference::Kind::Offset16 : Reference::Kind::Offset32; break;
            case Kind::Segment: r.kind = Reference::Kind::Segment; break;
            case Kind::FarPointer: r.kind = Reference::Kind::FarPointer; break;
            case Kind::NearCall: r.kind = is_16_ ? Reference::Kind::Relative16 : Reference::Kind::Relative32; break;
            case Kind::Emulator: break;
            }
            std::int64_t plus = x.plus;
            if (x.symbol == codegen16::kThisFunction) {
                r.symbol = symbol_of(&f);
            } else if (x.symbol >= codegen16::kFirstLongRoutine) {
                r.symbol = external(std::string(codegen16::kLongRoutineNames.at(x.symbol - codegen16::kFirstLongRoutine)), true);
                plus = 0;
            } else {
                const Symbol& s = symbols.at(x.symbol - 1);
                switch (s.kind) {
                case Symbol::Kind::Declaration:
                    r.symbol = symbol_of(s.declaration);
                    r.is_of_far_function = r.kind == Reference::Kind::Offset16 && is_far_function(*s.declaration);
                    break;
                case Symbol::Kind::Import: r.symbol = external("__imp_" + object_name(unit_, *s.declaration), false); break;
                case Symbol::Kind::Routine: r.symbol = external(*s.name, true); break;
                case Symbol::Kind::DataGroup: break;
                case Symbol::Kind::Thread:
                    r.symbol = symbol_of(s.declaration);
                    r.kind = Reference::Kind::SectionOffset;
                    break;
                case Symbol::Kind::Number: {
                    const Placed p = number(s.number, s.size);
                    r.section = p.section;
                    plus += p.offset;
                    break;
                }
                case Symbol::Kind::Storage: {
                    if (!storage) {
                        std::uint32_t& end = at(zero_).zeros;
                        end = (end + 1) & ~1U;
                        storage = end;
                        end += (static_cast<std::uint32_t>(s.size) + 1) & ~1U;
                    }
                    r.section = zero_;
                    plus += *storage;
                    break;
                }
                case Symbol::Kind::ScopeTable:      // (it is written when the code is there)
                    r.section = section_of_tables(in, constants_);
                    scope_tables_.push_back(r.at);
                    break;
                case Symbol::Kind::Segment: r.section = named_section(*s.name, false); break;
                case Symbol::Kind::Text: {
                    auto known = texts.find(s.text);
                    if (known == texts.end()) known = texts.emplace(s.text, text(*s.text)).first;
                    r.section = known->second.section;
                    plus += known->second.offset;
                    break;
                }
                }
            }
            if (r.kind == Reference::Kind::Segment) plus = 0;
            write(at(in).bytes, r.at, static_cast<std::uint64_t>(plus), is_16_ ? 2 : 4);
            at(in).references.push_back(r);
        }
        return start;
    }

    // ---- data
    struct Placed {
        int section = 0;
        std::uint32_t offset = 0;
    };

    static void write(std::vector<std::uint8_t>& bytes, std::size_t where, std::uint64_t value, std::size_t size) {
        for (std::size_t i = 0; i < size; ++i) bytes[where + i] = static_cast<std::uint8_t>(value >> 8 * i);
    }

    Placed text(const TextExpression& t) {
        if (const auto known = placed_texts_.find(&t); known != placed_texts_.end()) return known->second;
        if (unit_.target.pools_texts)
            if (const auto known = pool_.find(t.bytes); known != pool_.end()) return known->second;
        std::vector<std::uint8_t>& bytes = at(data_).bytes;
        align(bytes, t.is_wide ? 2 : 1, 0);
        const Placed p{data_, static_cast<std::uint32_t>(bytes.size())};
        bytes.insert(bytes.end(), t.bytes.begin(), t.bytes.end());
        if (options_.notes != nullptr) options_.notes->value(data_, p.offset, ListingNotes::Value::Kind::Text, static_cast<std::uint32_t>(t.bytes.size()));
        if (unit_.target.pools_texts) pool_.emplace(t.bytes, p);
        return p;
    }

    static std::vector<std::uint8_t> bytes_of(const Real& v, std::uint32_t its_size) {
        std::vector<std::uint8_t> out(its_size);
        if (its_size == 4) write(out, 0, std::bit_cast<std::uint32_t>(v.to_float()), 4);
        else if (its_size == 8) write(out, 0, std::bit_cast<std::uint64_t>(v.to_double()), 8);
        else std::ranges::copy(v.to_extended(), out.begin());
        return out;
    }

    Placed number(const Real& v, int its_size) {
        const std::vector<std::uint8_t> digits = bytes_of(v, static_cast<std::uint32_t>(its_size));
        const auto [known, is_new] = numbers_.try_emplace(digits);
        if (is_new) {
            std::vector<std::uint8_t>& bytes = at(constants_).bytes;
            const auto size = static_cast<std::size_t>(its_size);
            align(bytes, is_16_ ? 2 : size, 0);
            known->second = {constants_, static_cast<std::uint32_t>(bytes.size())};
            if (options_.notes != nullptr) options_.notes->value(constants_, known->second.offset, ListingNotes::Value::Kind::Real, static_cast<std::uint32_t>(its_size));
            bytes.insert(bytes.end(), digits.begin(), digits.end());
        }
        return known->second;
    }

    void variable(const VariableDeclaration& v) {
        const std::uint32_t size = types_.size_of(v.type);
        if (size == 0) {
            if (!v.type->is_error()) unit_.diagnostics.error(v.at, 2133, "'" + *v.name + "' : unknown size");
            return;
        }
        const Name given = segment_given(v);
        const bool far = is_far(unit_, v), is_static = v.storage == Storage::Static;
        const bool is_common = v.attributes.is_common && !is_static, is_thread = v.attributes.is_thread;
        if (is_thread && (is_16_ || unit_.target.in_omf)) return unit_.diagnostics.error(v.at, 1001, "'" + *v.name + "' : not compiled: a variable of a thread");
        if (v.initializer == nullptr && given == nullptr && !is_common && !is_thread) {
            if (!is_static && !unit_.target.is_cpp()) {
                ObjectSymbol& s = out_.symbols[static_cast<std::size_t>(symbol_of(&v))];
                s.kind = ObjectSymbol::Kind::Common;
                s.size = size;
                s.is_far = far;
                const auto* a = as<ArrayType>(v.type.type);
                s.element = a != nullptr ? types_.size_of(a->element) : size;
                if (is_16_ && far && size > kSegment) start_of_huge(v, size);
                return;
            }
            if (!far) {
                std::uint32_t& end = at(zero_).zeros;
                const std::uint32_t to = alignment_of(v);
                end = (end + to - 1) / to * to;
                define(&v, zero_, end);
                end += size;
                return;
            }
        }
        // (a far table of a class stands among the far functions, as with 1.52c: a program with far data segments runs only once at a time)
        const bool is_far_table = is_common && far && v.is_implicit && given == nullptr && is_constant(v.type);
        const bool is_huge = is_16_ && far && given == nullptr && !is_common && size > kSegment;
        int in = given != nullptr ? (*given == "_CODE" ? among_code(v) : named_section(*given, false))
                       : is_thread ? section(".tls$", "", Section::Kind::Data, 8, false)
                       : is_far_table ? code_
                       : is_huge ? data_                     // (not used)
                       : far ? far_data(size, alignment_of(v))
                       : is_constant(v.type) && (is_static || !is_16_) ? constants_
                                                               : data_;
        if (is_common) in = common_section(in, static_cast<int>(alignment_of(v)));
        if (const auto part = function_of_part_.find(&v); part != function_of_part_.end()) in = section_of_tables(part->second, in);
        // The bytes are made apart: the texts its value names come before it.
        value_.assign(size, 0);
        references_.clear();
        value_notes_.clear();
        if (v.initializer != nullptr) put(v.type, *v.initializer, 0);
        if (is_huge) return huge_variable(v);
        std::vector<std::uint8_t>& bytes = at(in).bytes;
        align(bytes, alignment_of(v), 0);
        if (v.before != nullptr) {
            const std::vector<std::uint8_t> value = std::exchange(value_, std::vector<std::uint8_t>(types_.size_of(v.before->value->type), 0));
            const std::vector<Reference> references = std::exchange(references_, {});
            const std::map<std::uint32_t, ListingNotes::Value> notes = std::exchange(value_notes_, {});
            put(v.before->value->type, *v.before, 0);
            const auto at_word = static_cast<std::uint32_t>(at(in).bytes.size());
            at(in).bytes.insert(at(in).bytes.end(), value_.begin(), value_.end());
            for (Reference r : references_) {
                r.at += at_word;
                at(in).references.push_back(r);
            }
            put_notes(in, at_word);
            value_ = value;
            references_ = references;
            value_notes_ = notes;
        }
        const auto start = static_cast<std::uint32_t>(bytes.size());
        bytes.insert(bytes.end(), value_.begin(), value_.end());
        define(&v, in, start);
        put_notes(in, start);
        if (is_far_table) out_.symbols[static_cast<std::size_t>(symbol_of(&v))].is_far = true;
        for (Reference r : references_) {
            r.at += start;
            at(in).references.push_back(r);
        }
    }

    void put(QualifiedType type, const Initializer& i, std::uint32_t offset) {
        if (i.kind == Initializer::Kind::List) {
            for (const Initializer::Element& e : i.elements) {
                if (e.member != nullptr) {
                    if (e.member->is_bit_field) put_bits(*e.member, *e.value, offset);
                    else put(e.member->type, *e.value, offset + e.member->offset);
                } else {
                    const QualifiedType element = static_cast<const ArrayType*>(type.type)->element;
                    put(element, *e.value, offset + e.index * types_.size_of(element));
                }
            }
            return;
        }
        const std::uint32_t size = types_.size_of(type);
        if (const auto* t = as<TextExpression>(i.value); t != nullptr && type->kind == TypeKind::Array) {
            std::copy_n(t->bytes.begin(), std::min<std::size_t>(size, t->bytes.size()), value_.begin() + offset);
            note_value(offset, ListingNotes::Value::Kind::Text, std::min(size, static_cast<std::uint32_t>(t->bytes.size())));
            return;
        }
        note_value(offset, type->is_floating() ? ListingNotes::Value::Kind::Real : ListingNotes::Value::Kind::Number, size);
        if (const auto* p = as<FramePlaceExpression>(i.value)) return put_place(*p, offset);
        const auto v = known_value(unit_, i.value);
        if (!v || type->is_class()) return not_known(i.at);
        if (v->of == KnownValue::Of::Real) return put_real(type, v->real, offset);
        if (!v->is_address()) return write(value_, offset, static_cast<std::uint64_t>(v->number), std::min(size, 8u));
        // An address.
        if (is_16_ && size >= 4 && v->number >= static_cast<std::int64_t>(kSegment)) return unit_.diagnostics.error(i.at, 1001, "not compiled: the address of something more than 64 KB behind the start of a variable, as a first value");
        Reference r;
        r.at = offset;
        std::uint64_t plus = static_cast<std::uint64_t>(v->number);
        if (v->of == KnownValue::Of::Text) {
            const Placed p = text(*v->text);
            r.section = p.section;
            plus += p.offset;
        } else {
            r.symbol = symbol_of(v->declaration);
        }
        if (is_16_) r.kind = v->segment_only ? Reference::Kind::Segment : size >= 4 ? Reference::Kind::FarPointer : Reference::Kind::Offset16;
        else r.kind = Reference::Kind::Offset32;
        write(value_, offset, v->segment_only ? 0 : plus, is_16_ ? 2 : 4);
        references_.push_back(r);
    }

    // Where something of a function with objects to unwind is: known once its code is made.
    void put_place(const FramePlaceExpression& p, std::uint32_t offset) {
        const auto known = frames_.find(p.function);
        if (known == frames_.end()) return not_known(p.at);
        const Frame& frame = known->second;
        if (p.of == FramePlaceExpression::Of::Local) {
            const auto place = frame.places.find(p.local);
            if (place == frame.places.end()) return not_known(p.at);
            return write(value_, offset, static_cast<std::uint64_t>(static_cast<std::int64_t>(place->second)), 4);
        }
        const std::vector<std::uint32_t>& bodies = p.of == FramePlaceExpression::Of::Cleanup ? frame.cleanups : frame.handlers;
        write(value_, offset, bodies.at(static_cast<std::size_t>(p.index)), 4);
        references_.push_back({offset, Reference::Kind::Offset32, symbol_of(p.function), -1});
    }

    void put_bits(const FieldDeclaration& f, const Initializer& i, std::uint32_t offset) {
        const auto v = i.value != nullptr ? known_value(unit_, i.value) : std::nullopt;
        if (!v || v->of != KnownValue::Of::Number) return not_known(i.at);
        const std::uint32_t size = types_.size_of(f.type);
        std::uint64_t whole = 0;
        for (std::uint32_t b = 0; b < size; ++b) whole |= static_cast<std::uint64_t>(value_[offset + f.offset + b]) << 8 * b;
        const std::uint64_t mask = f.bit_width >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << f.bit_width) - 1;
        whole |= (static_cast<std::uint64_t>(v->number) & mask) << f.bit_offset;
        write(value_, offset + f.offset, whole, size);
        note_value(offset + f.offset, ListingNotes::Value::Kind::Number, size);
    }

    void put_real(QualifiedType type, const Real& v, std::uint32_t offset) { std::ranges::copy(bytes_of(v, types_.size_of(type)), value_.begin() + offset); }

    void not_known(Position position) { unit_.diagnostics.error(position, 2099, "initializer is not a constant"); }

    // ---- what a 32-bit linker is told
    void directives() {
        std::string text;
        for (const std::string& s : out_.libraries) text += "-defaultlib:" + s + " ";
        for (const int s : out_.exports) {
            const ObjectFile::Symbol& e = out_.symbols[static_cast<std::size_t>(s)];
            text += "-export:" + e.name + (e.is_function ? " " : ",data ");
        }
        for (const std::string& s : out_.linker_options) text += s + " ";
        if (text.empty()) return;
        const int in = section(".drectve", "", Section::Kind::Directives, 1, false);
        at(in).bytes.assign(text.begin(), text.end());
    }

    Unit& unit_;
    const TypeTable& types_;
    const bool is_16_;
    bool has_floats_ = false;           // a function works with floating numbers
    bool needs_its_segment_ = false;    // 16 bits: the function made last, whose near calls or CS lead there
    const ModuleOptions& options_;
    const Generators& generators_;
    ObjectFile out_;
    int code_ = 0, data_ = 0, constants_ = 0, zero_ = 0;
    std::vector<int> far_data_;
    int code_now_ = -1;                                         // the segment of the function before
    std::map<const ValueDeclaration*, int> symbols_;
    std::vector<std::pair<int, const ValueDeclaration*>> in_order_;     // the same
    std::map<std::string, int> externals_;
    std::map<std::vector<std::uint8_t>, Placed> numbers_;  // the floating ones among the constants
    struct Frame {
        std::vector<std::uint32_t> cleanups, handlers;          // in the function's code
        std::map<const VariableDeclaration*, int> places;       // from EBP
    };
    std::map<const FunctionDeclaration*, Frame> frames_;        // of the functions with objects to unwind
    std::map<const VariableDeclaration*, int> function_of_part_;    // the section of the function whose table it is a part of
    std::map<std::pair<int, int>, int> tables_;                 // section_of_tables
    std::map<int, int> frame_records_;                          // .debug$F of each common section of code; -1: of the others
    std::vector<std::uint32_t> scope_tables_;                   // where the function made last names its table of __try
    int code_section_ = 0;                                      // ... and its section
    int turns_ = 0;                                             // Section::turn
    std::map<std::string, Placed> pool_;                        // /Gf
    std::unordered_map<const TextExpression*, Placed> placed_texts_;   // before the function that has them (FunctionDeclaration::texts)
    std::map<const ValueDeclaration*, bool> failed_;
    std::optional<CodeView> debug_;                             // /Z7, /Zi
    std::map<const Scope*, std::vector<const VariableDeclaration*>> statics_;
    std::vector<std::uint8_t> value_;                           // the variable's that is made now
    std::vector<Reference> references_;                         // ... its offsets from its own start
    std::map<std::uint32_t, ListingNotes::Value> value_notes_;  // ... for a listing
};

}  // namespace

ObjectFile make_module(Unit& unit, const ModuleOptions& options, const Generators& generators) { return Module(unit, options, generators).run(); }

}  // namespace cb::build::front
