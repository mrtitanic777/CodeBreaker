// Segments and groups, the names other files know, the processor, OPTION, and how names are kept.
#include <algorithm>
#include <cstdint>
#include <format>
#include <tuple>
#include <utility>

#include "build/masm/assembler.hpp"
#include "build/masm/instructions.hpp"
#include "build/masm/registers.hpp"

namespace cb::build::own_masm {

namespace {

const Type kNear{.kind = Type::Kind::Code, .name = "near"};
const Type kFar{.kind = Type::Kind::Code, .name = "far", .distance = Distance::Far16};

// What is only about the listing, or was never needed.
constexpr std::string_view kSaidOnly[] = {"title",  "subtitle", "subttl",  "page",   "name",   ".list",   ".xlist",        ".nolist",          ".listall", ".listif",
                                          ".cref",  ".xcref",   ".nocref", ".lall",  ".sall",  ".xall",   ".listmacro",    ".listmacroall",    ".nolistif", ".nolistmacro",
                                          ".lfcond", ".sfcond", ".tfcond", ".seq",   ".alpha"};

constexpr std::string_view kSimpleSegments[] = {".code", ".data", ".data?", ".const", ".stack", ".fardata", ".fardata?"};

bool are_alike(const Type* a, const Type* b) { return a == b || (a != nullptr && b != nullptr && a->kind == b->kind && a->size == b->size && a->distance == b->distance); }

int assumed_place(int reg) {
    switch (reg) {
    case x86asm::R_ES: return 0;
    case x86asm::R_CS: return 1;
    case x86asm::R_SS: return 2;
    case x86asm::R_DS: return 3;
    case x86asm::R_FS: return 4;
    case x86asm::R_GS: return 5;
    default: return -1;
    }
}

}  // namespace

Assembler::Assembler(Settings settings, FileReader read_file)
    : settings_(std::move(settings)), read_file_(std::move(read_file)), encoder_(std::make_unique<InstructionEncoder>()) {
    if (settings_.listing.is_made) listing_.emplace(settings_.listing);
    const auto add = [&](std::string_view name, Type::Kind kind, std::uint32_t size, Distance distance = Distance::None) {
        auto type = std::make_unique<Type>();
        type->kind = kind;
        type->name = std::string(name);
        type->size = size;
        type->distance = distance;
        basic_types_.emplace(std::string(name), type.get());
        basics_.push_back(std::move(type));
    };
    for (const auto& [name, size] : {std::pair{"byte", 1u}, {"word", 2u}, {"dword", 4u}, {"fword", 6u}, {"qword", 8u}, {"tbyte", 10u}, {"oword", 16u}})
        add(name, Type::Kind::Number, size);
    for (const auto& [name, size] : {std::pair{"sbyte", 1u}, {"sword", 2u}, {"sdword", 4u}}) add(name, Type::Kind::Signed, size);
    for (const auto& [name, size] : {std::pair{"real4", 4u}, {"real8", 8u}, {"real10", 10u}}) add(name, Type::Kind::Real, size);
    for (const auto& [name, distance] : {std::pair{"near", Distance::None}, {"far", Distance::Far16}, {"near16", Distance::Near16}, {"near32", Distance::Near32},
                                         {"far16", Distance::Far16}, {"far32", Distance::Far32}, {"proc", Distance::None}})
        add(name, Type::Kind::Code, 0, distance);
}

Assembler::~Assembler() = default;

void Assembler::one_pass(const std::vector<std::string>& lines) {
    has_ended_ = false;
    source_ = nullptr;
    if (listing_) listing_->begin();
    conditions_.clear();
    comment_until_ = 0;
    segment_ = nullptr;
    open_.clear();
    externals_.clear();
    publics_.clear();
    exports_.clear();
    assumed_ = {};
    assumed_types_.clear();
    radix_ = 10;
    cpu_ = 0;
    is_privileged_ = false;
    model_ = Model::None;
    language_ = settings_.language;
    is_stack_far_ = false;
    leave_procedures();
    blocks_.clear();
    labels_ = macro_labels_ = unnamed_ = 0;
    open_types_.clear();
    jumps_ = 0;
    pieces_.clear();
    code_ranges_.clear();
    is_run_open_ = false;
    open_piece_.reset();
    open_data_.reset();
    entry_.reset();
    has_ljmp_ = true;
    is_510_ = has_old_structures_ = has_old_macros_ = settings_.is_510;
    is_scoped_ = settings_.is_scoped && !is_510_;
    is_emulated_ = settings_.is_emulated;
    is_dosseg_ = has_no_prologue_ = has_no_epilogue_ = offsets_of_segment_ = are_offsets_flat_ = are_procedures_private_ = false;
    usual_width_.reset();
    is_processor_wide_ = false;
    no_keywords_.clear();
    change_letters(settings_.letters);
    earlier_types_ = std::exchange(types_, {});
    pointers_.clear();
    later_targets_.clear();
    encoder_->set_processor(cpu_, true);
    encoder_->set_waits(true);
    for (const auto& s : segments_) {
        s->at = s->size = 0;
        s->bytes.clear();
        s->is_written.clear();
        s->is_instruction.clear();
        s->is_written_twice = false;
        s->fixups.clear();
        s->lines.clear();
        s->group = nullptr;
        s->number = 0;
    }
    for (const auto& g : groups_) {
        g->segments.clear();
        g->number = 0;
    }
    segment_count_ = group_count_ = 0;
    for (const auto& [name, value] : settings_.definitions) {
        const auto n = number_of(value, 10);
        if (n && !value.empty()) define_number(name, *n, true);
        else define_text(name, value);
    }
    Source source;
    source.lines = &lines;
    source.file = &settings_.source_name;
    play(source);
    end_piece();
    end_data();
    end_run();
    for (const auto& [pointer, name] : later_targets_) pointer->target = type_named(name);
    if (procedure_) report({1010, procedure_->name});
    if (!open_types_.empty()) report({1010, open_types_.back().type->name});
    if (!blocks_.empty()) report({1010, ".if"});
    if (!open_.empty()) report({1010, open_.back()->name});
    if (!has_ended_ && !settings_.is_for_builds) report({2088, ""});
    for (Symbol* const s : publics_)
        if (pass_ > 1 && (s->kind == Symbol::Kind::None || s->pass != pass_)) report({2006, s->name});
}

// ---- Names

std::string Assembler::key(std::string_view name) const { return letters_ == Settings::Case::Keep ? std::string(name) : in_small(name); }

Symbol& Assembler::symbol(std::string_view name, bool is_local) {
    const std::string k = is_local && procedure_ ? procedure_->key + "\x01" + key(name) : key(name);
    auto& slot = symbols_[k];
    if (slot == nullptr) {
        slot = std::make_unique<Symbol>();
        slot->name = std::string(name);
        slot->order = static_cast<std::uint32_t>(symbols_.size() + hidden_symbols_.size());
    }
    return *slot;
}

void Assembler::refuse_known(std::string_view name) const {
    if (settings_.is_for_builds) return;
    const auto known = symbols_.find(key(name));
    if (known == symbols_.end()) return;
    const Symbol& s = *known->second;
    if (s.pass == pass_ && s.kind != Symbol::Kind::None) throw Fault{2005, s.name};
}

void Assembler::spell(Symbol& s, std::string_view name, Symbol::Spelling by) {
    if (by < s.spelling || (by == s.spelling && by != Symbol::Spelling::Seen)) return;
    s.spelling = by;
    s.name = std::string(name);
}

// From here on names are the same, or are not, when only their case differs. Those known already are found in the new way: of several that
// have become one it is the last, and where a pass begins, the first.
void Assembler::change_letters(Settings::Case to) {
    const bool was_kept = letters_ == Settings::Case::Keep;
    letters_ = to;
    if (was_kept == (to == Settings::Case::Keep) && hidden_symbols_.empty()) return;
    auto all = std::exchange(hidden_symbols_, {});
    while (!symbols_.empty()) {
        auto node = symbols_.extract(symbols_.begin());
        all.emplace_back(node.key().substr(0, node.key().find('\x01') + 1), std::move(node.mapped()));     // (a procedure's own names have its name before them)
    }
    const auto rank = [&](const Symbol& s) {
        const bool is_of_pass = s.pass == pass_ && s.kind != Symbol::Kind::None;
        return std::tuple(!is_of_pass, s.kind == Symbol::Kind::None, is_of_pass ? -static_cast<std::int64_t>(s.order) : static_cast<std::int64_t>(s.order));
    };
    std::ranges::sort(all, [&](const auto& a, const auto& b) { return rank(*a.second) < rank(*b.second); });
    for (auto& [before, s] : all)
        if (!symbols_.try_emplace(before + key(s->name), std::move(s)).second) hidden_symbols_.emplace_back(std::move(before), std::move(s));
}

Symbol* Assembler::find(std::string_view name) {
    const std::string k = key(name);
    if (procedure_) {
        const auto inner = symbols_.find(procedure_->key + "\x01" + k);
        if (inner != symbols_.end() && inner->second->kind != Symbol::Kind::None && inner->second->pass >= pass_ - 1) return inner->second.get();
    }
    const auto known = symbols_.find(k);
    return known != symbols_.end() ? known->second.get() : nullptr;
}

Symbol* Assembler::find_defined(std::string_view name) {
    Symbol* const s = find(name);
    return s != nullptr && s->kind != Symbol::Kind::None && s->pass == pass_ ? s : nullptr;
}

void Assembler::define_label(std::string_view name, const Type* type, std::uint32_t count, bool is_local) {
    Segment& in = here();
    if (is_local) refuse_known(name);
    Symbol& s = symbol(name, is_local);
    if (s.pass == pass_ && s.kind != Symbol::Kind::None && !(s.is_soft || s.kind == Symbol::Kind::External)) {
        if (s.kind == Symbol::Kind::Label && s.segment == &in && s.value == in.at) return;
        throw Fault{2005, s.name};
    }
    const bool was_soft = s.is_soft && s.pass == pass_;
    if (s.kind != Symbol::Kind::Label || s.segment != &in || s.value != in.at || !are_alike(s.type, type) || s.count != count) has_moved_ = true;
    if (listing_) listing_->defined(key(name));
    s.kind = Symbol::Kind::Label;
    s.is_soft = false;
    spell(s, name, Symbol::Spelling::Seen);
    s.pass = pass_;
    s.segment = &in;
    s.value = in.at;
    s.type = type;
    s.count = s.first_count = count;
    if (was_soft) {                         // EXTERNDEF of what is defined here: others may use it
        s.is_public = true;
        if (!is_among(publics_, &s)) publics_.push_back(&s);
        std::erase(externals_, &s);
    }
}

void Assembler::define_number(std::string_view name, std::int64_t value, bool is_changeable) {
    Symbol& s = symbol(name);
    if (s.pass == pass_ && s.kind != Symbol::Kind::None && s.kind != Symbol::Kind::Number && !s.is_soft) throw Fault{2005, std::string(name)};
    if (s.pass == pass_ && s.kind == Symbol::Kind::Number && !s.is_changeable && s.value != value) throw Fault{2005, std::string(name)};
    if (!is_changeable && (s.kind != Symbol::Kind::Number || s.value != value)) has_moved_ = true;
    if (listing_) listing_->defined(key(name));
    s.kind = Symbol::Kind::Number;
    spell(s, name, Symbol::Spelling::Seen);
    s.pass = pass_;
    s.value = value;
    s.type = nullptr;
    s.is_difference = false;
    s.is_changeable = is_changeable;
    s.is_soft = false;
}

void Assembler::define_value(const std::string& name, const Value& v, bool is_changeable) {
    if (v.is_number()) {
        define_number(name, v.number, is_changeable);
        symbol(name).is_difference = v.is_difference;
        return;
    }
    if (v.kind != Value::Kind::Address || v.segment == nullptr || v.has_registers() || v.is_segment_itself || v.external != nullptr) throw Fault{2026, ""};
    Symbol& s = symbol(name);
    const bool had_moved = has_moved_;
    if (is_changeable && s.is_changeable && s.pass == pass_) {      // given again with `=`
        s.kind = Symbol::Kind::None;
        s.is_changed = true;
    }
    Segment* const now = std::exchange(segment_, v.segment);
    const std::uint32_t at = std::exchange(v.segment->at, static_cast<std::uint32_t>(v.number));
    define_label(name, v.type, 1, false);
    v.segment->at = at;
    segment_ = now;
    s.is_changeable = is_changeable;
    if (s.is_changed) has_moved_ = had_moved;                       // (its values differ in every pass)
}

void Assembler::define_text(std::string_view name, std::string text) {
    Symbol& s = symbol(name);
    if (s.pass == pass_ && s.kind != Symbol::Kind::None && s.kind != Symbol::Kind::Text) throw Fault{2005, std::string(name)};
    if (listing_) listing_->defined(key(name));
    s.kind = Symbol::Kind::Text;
    s.name = std::string(name);
    s.pass = pass_;
    s.text = std::move(text);
}

void Assembler::use_external(Symbol& s) {
    if (!s.is_soft || s.kind != Symbol::Kind::External) return;
    if (!is_among(externals_, &s)) externals_.push_back(&s);
}

std::string Assembler::written_name(const Symbol& s) const {
    std::string name = s.name;
    if (letters_ == Settings::Case::Capitals) name = in_capitals(name);
    switch (s.convention) {
    case Convention::C: return "_" + name;
    case Convention::StdCall:               // (what is said to be a procedure has its arguments' size behind it)
        if (!settings_.is_for_builds && !s.is_procedure && s.prototype == nullptr) return "_" + name;
        return std::format("_{}@{}", name, s.parameter_bytes);
    case Convention::Pascal: case Convention::Fortran: case Convention::Basic: return in_capitals(name);
    default: return name;
    }
}

// ---- Segments

Segment& Assembler::here() {
    if (segment_ == nullptr) throw Fault{2034, ""};
    return *segment_;
}

bool Assembler::is_wide() const { return segment_ != nullptr ? segment_->is_32 : usual_width_.value_or(cpu_ >= 3 && (model_ == Model::None || model_ == Model::Flat)); }

bool Assembler::is_usually_wide() const {
    if (model_ == Model::Flat) return true;
    return usual_width_.value_or(model_ == Model::None ? (settings_.is_for_builds ? cpu_ >= 3 : is_processor_wide_) : is_wide_model_);
}

// MASM looks at what the register is assumed to hold: DS:[5] has an address of 32 bits in a segment of 16, where nothing is said of DS and .386 stands in front.
bool Assembler::is_number_wide_in(int reg) const {
    if (reg == x86asm::R_CS) return is_wide();      // (the segment worked on, whatever is said)
    const Assumed& a = assumed_[static_cast<std::size_t>(assumed_place(reg))];
    switch (a.kind) {
    case Assumed::Kind::Flat: return true;
    case Assumed::Kind::Segment: return a.segment == nullptr ? is_wide() : a.segment->is_32;
    case Assumed::Kind::Group: return a.group == nullptr || a.group->segments.empty() ? is_wide() : a.group->segments.front()->is_32;
    case Assumed::Kind::External:
    case Assumed::Kind::Nothing: break;
    }
    return is_usually_wide();
}

Distance Assembler::usual_distance() const {
    const bool is_far_code = model_ == Model::Medium || model_ == Model::Large || model_ == Model::Huge;
    return is_wide() ? (is_far_code ? Distance::Far32 : Distance::Near32) : is_far_code ? Distance::Far16 : Distance::Near16;
}

Segment& Assembler::segment_named(const std::string& name) {
    Symbol& s = symbol(name);
    if (s.pass == pass_ && s.kind != Symbol::Kind::Segment && s.kind != Symbol::Kind::None) throw Fault{2005, name};
    if (s.segment == nullptr || s.kind != Symbol::Kind::Segment) {
        const auto known = std::ranges::find_if(segments_, [&](const auto& g) { return key(g->name) == key(name); });
        if (known == segments_.end()) {
            auto made = std::make_unique<Segment>();
            made->name = name;
            segments_.push_back(std::move(made));
            s.segment = segments_.back().get();
        } else {
            s.segment = known->get();
        }
    }
    s.kind = Symbol::Kind::Segment;
    s.pass = pass_;
    return *s.segment;
}

Group& Assembler::group_named(const std::string& name) {
    Symbol& s = symbol(name);
    if (s.pass == pass_ && s.kind != Symbol::Kind::Group && s.kind != Symbol::Kind::None) throw Fault{2005, name};
    if (s.group == nullptr) {
        auto made = std::make_unique<Group>();
        made->name = name;
        made->is_flat = same_name(name, "flat");
        groups_.push_back(std::move(made));
        s.group = groups_.back().get();
    }
    s.kind = Symbol::Kind::Group;
    s.pass = pass_;
    if (s.group->number == 0) {
        s.group->number = ++group_count_;
        s.group->segments_before = segment_count_;
    }
    return *s.group;
}

void Assembler::open_segment(Segment& s) {
    end_run();
    open_.push_back(&s);
    segment_ = &s;
    encoder_->set_width(s.is_32);
}

void Assembler::close_segment() {
    end_run();
    open_.pop_back();
    segment_ = open_.empty() ? nullptr : open_.back();
    if (segment_ != nullptr) encoder_->set_width(segment_->is_32);
}

void Assembler::segment_statement(const std::string& name, Cursor& c) {
    Segment& s = segment_named(name);
    const bool is_first = s.number == 0;
    if (is_first) {
        s.number = ++segment_count_;
        s.alignment = 4;
        s.combine = Segment::Combine::Private;
        s.class_name.clear();
        s.is_absolute = s.is_flat = false;
        s.is_32 = model_ == Model::None || model_ == Model::Flat ? is_usually_wide() : usual_width_.value_or(false);
    }
    while (!c.is_end()) {
        const Word w = c.take();
        if (w.kind == Word::Kind::Text) {
            s.class_name = w.text;
            continue;
        }
        const std::string& how = w.small;
        if (how == "byte") s.alignment = 0;
        else if (how == "word") s.alignment = 1;
        else if (how == "dword") s.alignment = 2;
        else if (how == "para") s.alignment = 4;
        else if (how == "page") s.alignment = 8;
        else if (how == "public" || how == "memory") s.combine = Segment::Combine::Public;
        else if (how == "private") s.combine = Segment::Combine::Private;
        else if (how == "stack") s.combine = Segment::Combine::Stack;
        else if (how == "common") s.combine = Segment::Combine::Common;
        else if (how == "use16") s.is_32 = false;
        else if (how == "use32") s.is_32 = true;
        else if (how == "flat") {
            s.is_32 = s.is_flat = true;
            group_named("FLAT");
        }
        else if (how == "readonly") s.is_read_only = true;
        else if (how == "at") {
            s.is_absolute = true;
            s.frame = static_cast<std::uint32_t>(number(c));
        } else throw Fault{2015, w.text};
    }
    open_segment(s);
}

void Assembler::simple_segment(std::string_view directive, Cursor& c) {
    if (model_ == Model::None) throw Fault{2013, ""};
    if (!open_.empty() && open_.size() == 1) close_segment();
    const bool is_wide_model = model_ == Model::Flat || (cpu_ >= 3 && usual_width_.value_or(false)) || is_wide_model_;
    const bool is_far_code = model_ == Model::Medium || model_ == Model::Large || model_ == Model::Huge;
    std::string name;
    if (c.peek().kind == Word::Kind::Name && directive != ".stack" && directive != ".data" && directive != ".data?" && directive != ".const") name = c.take().text;
    // (16 bytes for a processor that reads so many at once; named behind .MODEL it changes nothing)
    const unsigned alignment = !is_wide_model ? 1 : model_cpu_ >= 4 ? 4 : 2;
    const unsigned far_alignment = is_wide_model ? alignment : 4;
    const auto go_to = [&](const std::string& called, std::string_view class_name, Segment::Combine combine, unsigned to, bool is_in_group) {
        Segment& s = segment_named(called);
        if (s.number == 0) {
            s.number = ++segment_count_;
            s.alignment = to;
            s.combine = combine;
            s.class_name = std::string(class_name);
            s.is_32 = is_wide_model;
            s.is_flat = model_ == Model::Flat;
            s.is_absolute = false;
            if (is_in_group && model_ != Model::Flat) {
                Group& g = group_named("DGROUP");
                if (!is_among(g.segments, &s)) g.segments.push_back(&s);
                s.group = &g;
            }
        }
        return &s;
    };
    using Combine = Segment::Combine;
    if (directive == ".code") {
        if (name.empty()) name = is_far_code ? known_text("@code").value_or("_TEXT") : "_TEXT";
        Segment* const s = go_to(name, "CODE", Combine::Public, alignment, model_ == Model::Tiny);
        open_segment(*s);
        assumed_[1] = {s->group != nullptr ? Assumed::Kind::Group : Assumed::Kind::Segment, s, s->group, nullptr};
        if (model_ == Model::Flat) assumed_[1].kind = Assumed::Kind::Flat;
        return;
    }
    if (directive == ".stack") {
        const std::int64_t size = c.is_end() ? 1024 : number(c);
        Segment* const s = go_to("STACK", "STACK", Combine::Stack, far_alignment, !is_stack_far_);
        open_segment(*s);
        s->at = s->size;
        if (s->size == 0 && !settings_.is_coff) put_nothing(static_cast<std::uint32_t>(size));      // (with /coff the linker is told how large it is)
        close_segment();
        return;
    }
    if (directive == ".data") open_segment(*go_to("_DATA", "DATA", Combine::Public, alignment, true));
    else if (directive == ".data?") open_segment(*go_to("_BSS", "BSS", Combine::Public, alignment, true));
    else if (directive == ".const") {
        open_segment(*go_to("CONST", "CONST", Combine::Public, alignment, true));
        segment_->is_read_only = true;
    } else if (directive == ".fardata") open_segment(*go_to(name.empty() ? "FAR_DATA" : name, "FAR_DATA", Combine::Private, far_alignment, false));
    else open_segment(*go_to(name.empty() ? "FAR_BSS" : name, "FAR_BSS", Combine::Private, far_alignment, false));
}

void Assembler::model(Cursor& c) {
    constexpr std::pair<std::string_view, Model> kModels[] = {{"tiny", Model::Tiny},     {"small", Model::Small}, {"compact", Model::Compact}, {"medium", Model::Medium},
                                                             {"large", Model::Large}, {"huge", Model::Huge},   {"flat", Model::Flat}};
    const std::string name = c.take().small;
    const auto known = std::ranges::find(kModels, std::string_view(name), &std::pair<std::string_view, Model>::first);
    if (known == std::ranges::end(kModels)) throw Fault{2008, name};
    if (known->second == Model::Flat && cpu_ < 3) throw Fault{2085, ""};
    model_ = known->second;
    is_wide_model_ = cpu_ >= 3 && usual_width_.value_or(true);
    model_cpu_ = cpu_;
    while (c.take_mark(",")) {
        Convention language = Convention::None;
        if (takes_language(c, language)) language_ = language;
        else if (c.take_name("nearstack")) is_stack_far_ = false;
        else if (c.take_name("farstack")) is_stack_far_ = true;
        else if (c.take_name("os_dos") || c.take_name("os_os2")) continue;
        else throw Fault{2008, c.peek().text};
    }
    if (model_ == Model::Flat) {
        for (Assumed& a : assumed_) a = {Assumed::Kind::Flat, nullptr, nullptr, nullptr};
        assumed_[4] = assumed_[5] = {};
        group_named("FLAT");
    }
    // The code and the data segment are there from here on.
    Cursor none{words_of("")};
    simple_segment(".code", none);
    close_segment();
    simple_segment(".data", none);
    close_segment();
    if (model_ == Model::Flat) return;
    Group& g = group_named("DGROUP");
    assumed_[3] = {Assumed::Kind::Group, nullptr, &g, nullptr};
    if (!is_stack_far_) assumed_[2] = assumed_[3];
}

void Assembler::processor(std::string_view name) {
    std::string_view digits = name.substr(1);
    if (digits == "no87") {
        has_coprocessor_ = false;
        return;
    }
    if (digits.ends_with("87")) {
        has_coprocessor_ = true;
        encoder_->set_waits(digits == "8087" && cpu_ < 2);
        return;
    }
    if (digits == "mmx" || digits == "xmm") {
        encoder_->set_processor(6, true);
        return;
    }
    is_privileged_ = digits.ends_with('p') || digits.ends_with('c');
    if (is_privileged_) digits.remove_suffix(1);
    cpu_ = digits == "8086" ? 0 : digits[0] - '0';
    if (segment_ == nullptr) is_processor_wide_ = cpu_ >= 3;
    encoder_->set_processor(cpu_, is_privileged_ || cpu_ == 0);
    encoder_->set_waits(cpu_ < 2);
}

void Assembler::assume(Cursor& c) {
    if (c.take_name("nothing")) {
        assumed_ = {};
        assumed_types_.clear();
        return;
    }
    do {
        const std::string name = c.take().small;
        const int reg = register_named(name);
        if (reg == 0) throw Fault{2008, name};
        if (!c.take_mark(":")) throw Fault{2008, c.peek().text};
        if (!is_segment_register(reg)) {
            if (c.take_name("nothing") || c.take_name("error")) {
                assumed_types_.erase(reg);
                continue;
            }
            const Type* const type = take_type(c);
            if (type == nullptr) throw Fault{2008, c.peek().text};
            assumed_types_[reg] = type->kind == Type::Kind::Pointer ? type->target : nullptr;
            continue;
        }
        Assumed& to = assumed_[static_cast<std::size_t>(assumed_place(reg))];
        if (c.take_name("nothing") || c.take_name("error")) {
            to = {};
            continue;
        }
        if (c.take_name("seg")) {
            const Value v = operand(c);
            to = v.external != nullptr ? Assumed{Assumed::Kind::External, nullptr, nullptr, v.external} : Assumed{Assumed::Kind::Segment, v.segment, nullptr, nullptr};
            continue;
        }
        const Value v = operand(c);
        if (v.is_flat) to = {Assumed::Kind::Flat, nullptr, nullptr, nullptr};
        else if (v.group != nullptr) to = {Assumed::Kind::Group, nullptr, v.group, nullptr};
        else if (v.is_segment_itself) to = {Assumed::Kind::Segment, v.segment, nullptr, nullptr};
        else if (v.kind == Value::Kind::Register && is_segment_register(v.reg)) to = assumed_[static_cast<std::size_t>(assumed_place(v.reg))];
        else if (!v.is_unknown) throw Fault{2008, name};
    } while (c.take_mark(","));
}

// The register to be written before an operand: none where its usual one reaches it.
int Assembler::override_of(const Value& v) {
    const bool is_stack = v.base == x86asm::R_BP || v.base == x86asm::R_EBP || v.base == x86asm::R_ESP;
    const int usual = is_stack ? x86asm::R_SS : x86asm::R_DS;
    if (v.frame_register != 0) return v.frame_register == usual ? 0 : v.frame_register;
    if (v.is_flat || v.is_unknown) return 0;
    if (v.segment == nullptr && v.external == nullptr && v.frame_group == nullptr && v.frame_segment == nullptr) return 0;
    const Segment* const segment = v.frame_segment != nullptr ? v.frame_segment : v.external != nullptr ? v.external->segment : v.segment;
    const auto reaches = [&](const Assumed& a) {
        switch (a.kind) {
        case Assumed::Kind::Flat: return true;
        case Assumed::Kind::Group: return v.frame_group != nullptr ? a.group == v.frame_group : segment != nullptr && segment->group == a.group;
        case Assumed::Kind::Segment: return v.frame_group == nullptr && segment != nullptr && a.segment == segment;
        case Assumed::Kind::External: return v.external == a.external;
        case Assumed::Kind::Nothing: return false;
        }
        return false;
    };
    // (an external name that was declared outside of any segment is taken to be reached)
    if (segment == nullptr && v.frame_group == nullptr) return 0;
    if (reaches(assumed_[static_cast<std::size_t>(assumed_place(usual))])) return 0;
    for (const int reg : {x86asm::R_DS, x86asm::R_SS, x86asm::R_ES, x86asm::R_CS, x86asm::R_FS, x86asm::R_GS})
        if (reaches(assumed_[static_cast<std::size_t>(assumed_place(reg))])) return reg;
    throw Fault{2074, v.symbol != nullptr ? v.symbol->name : ""};
}

void Assembler::align(std::uint32_t to) {
    if (to == 0 || (to & (to - 1)) != 0) throw Fault{2063, std::to_string(to)};
    Segment& s = here();
    if (to > 1u << s.alignment && !s.is_absolute) throw Fault{2189, std::to_string(to)};
    std::uint32_t left = (to - s.at % to) % to;
    const bool is_code = in_small(s.class_name).ends_with("code") || in_small(s.name).ends_with("text");
    if (!is_code) {
        const std::uint8_t kNothing[16] = {};
        for (; left > 0; left -= std::min(left, 16u)) put_bytes(std::span(kNothing).first(std::min(left, 16u)));
        return;
    }
    encoder_->fill(left, [&](std::span<const std::uint8_t> bytes) { put_bytes(bytes); });
}

void Assembler::origin(Cursor& c) {
    const Value v = expression(c);
    Segment& s = here();
    if (v.segment != nullptr && v.segment != &s && !v.is_unknown) throw Fault{2047, ""};
    // (ML begins at 0 again without a word: what is written there would lie over the first instructions)
    if (v.number > 0 && is_beyond(s, static_cast<std::size_t>(v.number))) throw Fault{2103, s.name};
    s.at = static_cast<std::uint32_t>(v.number) & (s.is_32 || v.number > 0 ? 0xFFFFFFFFu : 0xFFFFu);
    s.size = std::max(s.size, s.at);
}

bool Assembler::takes_language(Cursor& c, Convention& to) const {
    constexpr std::pair<std::string_view, Convention> kNames[] = {{"c", Convention::C},           {"syscall", Convention::SysCall}, {"stdcall", Convention::StdCall},
                                                                {"pascal", Convention::Pascal}, {"fortran", Convention::Fortran}, {"basic", Convention::Basic}};
    if (c.peek().kind != Word::Kind::Name || no_keywords_.contains(c.peek().small)) return false;
    const auto known = std::ranges::find(kNames, std::string_view(c.peek().small), &std::pair<std::string_view, Convention>::first);
    if (known == std::ranges::end(kNames)) return false;
    to = known->second;
    c.take();
    return true;
}

bool Assembler::takes_distance(Cursor& c, Distance& to) const {
    const std::string& name = c.peek().small;
    if (c.peek().kind != Word::Kind::Name) return false;
    if (name == "near") to = is_wide() ? Distance::Near32 : Distance::Near16;
    else if (name == "far") to = is_wide() ? Distance::Far32 : Distance::Far16;
    else if (name == "near16") to = Distance::Near16;
    else if (name == "near32") to = Distance::Near32;
    else if (name == "far16") to = Distance::Far16;
    else if (name == "far32") to = Distance::Far32;
    else return false;
    c.take();
    return true;
}

// ---- Names of other files

void Assembler::publics(Cursor& c) {
    do {
        Convention language = language_;
        takes_language(c, language);
        const Word w = c.take();
        if (w.kind != Word::Kind::Name) throw Fault{2008, w.text};
        Symbol& s = symbol(w.text);
        if (const Symbol* const inner = find(w.text); inner != nullptr && inner != &s && inner->kind != Symbol::Kind::None)       // (the procedure's own)
            throw Fault{inner->kind == Symbol::Kind::Label ? 2203 : 2014, inner->name};
        if (s.is_private) throw Fault{2203, s.name};
        if (s.kind == Symbol::Kind::Type || s.kind == Symbol::Kind::Macro || s.kind == Symbol::Kind::Segment) throw Fault{2014, s.name};
        s.is_public = true;
        spell(s, w.text, Symbol::Spelling::Public);
        if (language != Convention::None) s.convention = language;
        if (!is_among(publics_, &s)) publics_.push_back(&s);
    } while (c.take_mark(","));
}

void Assembler::externals(Cursor& c, std::string_view directive) {
    const bool is_soft = directive == "externdef";
    do {
        Convention language = language_;
        takes_language(c, language);
        Distance distance = Distance::None;
        if (directive == "comm") takes_distance(c, distance);
        const Word w = c.take();
        if (w.kind != Word::Kind::Name) throw Fault{2008, w.text};
        std::string second;
        if (c.take_mark("(")) {
            second = c.take().text;
            if (!c.take_mark(")")) throw Fault{2157, ""};
        }
        if (directive == "comm") {
            Symbol& s = symbol(w.text);
            if (!c.take_mark(":")) throw Fault{2008, c.peek().text};
            s.name = w.text;
            const Type* const type = take_type(c);
            if (type == nullptr) throw Fault{2008, c.peek().text};
            s.kind = Symbol::Kind::Common;
            s.type = type;
            s.count = c.take_mark(":") ? static_cast<std::uint32_t>(number(c)) : 1;
            s.is_far_common = distance == Distance::Far16 || distance == Distance::Far32;
            s.pass = pass_;
            s.convention = language;
            s.segment = nullptr;
            externals_.push_back(&s);
            continue;
        }
        if (!c.take_mark(":")) throw Fault{2008, c.peek().text};
        if (c.take_name("proto")) {
            // (a prototype, and all that follows are its arguments)
            const Convention usual = std::exchange(language_, language);
            prototype_statement(w.text, c);
            language_ = usual;
            Symbol& s = symbol(w.text);
            if (!is_soft && s.kind == Symbol::Kind::External) {
                use_external(s);
                s.is_soft = false;
                s.second = second;
            }
            continue;
        }
        const Type* type = nullptr;
        bool is_number = false;
        if (c.take_name("abs")) is_number = true;
        else {
            type = take_type(c);
            if (type == nullptr) {
                const std::string_view name = c.peek().text;
                if (pass_ == 1 && c.peek().kind == Word::Kind::Name) type = &kNear;
                else throw Fault{2008, std::string(name)};
                c.take();
            }
            if (type->kind == Type::Kind::Code && type->name == "proc") type = is_far(usual_distance()) ? &kFar : &kNear;
        }
        Symbol& s = symbol(w.text);
        if (s.pass == pass_ && s.kind != Symbol::Kind::None) {
            if (is_soft) {                  // it is known already: others may use it
                if (s.kind == Symbol::Kind::Label) {
                    s.is_public = true;
                    if (!is_among(publics_, &s)) publics_.push_back(&s);
                }
                continue;
            }
            if (s.kind == Symbol::Kind::External) {
                if (s.is_soft) use_external(s);
                s.is_soft = false;
                continue;
            }
            throw Fault{2005, w.text};
        }
        // (EXTERNDEF of what comes later in this file: what it was in the pass before still tells where it is)
        if (is_soft && s.kind == Symbol::Kind::Label && s.pass == pass_ - 1) {
            s.is_public = true;
            if (language != Convention::None) s.convention = language;
            if (!is_among(publics_, &s)) publics_.push_back(&s);
            continue;
        }
        s.kind = Symbol::Kind::External;
        spell(s, w.text, Symbol::Spelling::Declared);
        s.pass = pass_;
        s.type = is_number ? nullptr : type;
        s.value = 0;
        s.segment = segment_;               // (it is thought to be in the segment it is declared in)
        s.is_soft = is_soft;
        s.second = second;
        s.convention = language;
        s.count = s.first_count = 1;
        if (!is_soft) externals_.push_back(&s);
    } while (c.take_mark(","));
}

// ---- OPTION

void Assembler::option(Cursor& c, const std::string&) {
    do {
        const std::string name = c.take().small;
        std::string value;
        if (c.take_mark(":")) value = c.take().small;
        if (name == "casemap") {
            if (value != "none" && value != "notpublic" && value != "all") throw Fault{2008, value};
            change_letters(value == "none" ? Settings::Case::Keep : value == "notpublic" ? Settings::Case::KeepOutside : Settings::Case::Capitals);
        } else if (name == "ljmp") has_ljmp_ = true;
        else if (name == "noljmp") has_ljmp_ = false;
        else if (name == "scoped") is_scoped_ = true;
        else if (name == "noscoped") is_scoped_ = false;
        else if (name == "dotname") has_dotted_names_ = true;
        else if (name == "nodotname") has_dotted_names_ = false;
        else if (name == "language") {
            --c.at;
            Convention language = Convention::None;
            if (!takes_language(c, language)) throw Fault{2008, value};
            language_ = language;
        } else if (name == "prologue") {
            if (value != "none" && value != "prologuedef") throw Fault{2199, "PROLOGUE:" + value};
            has_no_prologue_ = value == "none";
        } else if (name == "epilogue") {
            if (value != "none" && value != "epiloguedef") throw Fault{2199, "EPILOGUE:" + value};
            has_no_epilogue_ = value == "none";
        } else if (name == "offset") {
            offsets_of_segment_ = value == "segment";
            are_offsets_flat_ = value == "flat";
            if (are_offsets_flat_) group_named("FLAT");
        } else if (name == "proc") {
            are_procedures_private_ = value == "private";
        } else if (name == "segment") {
            if (value == "use16") usual_width_ = false;
            else if (value == "use32" || value == "flat") usual_width_ = true;
            else throw Fault{2008, value};
        } else if (name == "nokeyword") {
            // <word word>
            while (!c.is_end() && !c.take_mark(">")) no_keywords_.insert(c.take().small);
        } else if (name == "m510" || name == "oldmacros" || name == "oldstructs" || name == "expr16" || name == "expr32" || name == "emulator" || name == "noemulator" ||
                   name == "readonly" || name == "noreadonly" || name == "nom510" || name == "nooldmacros" || name == "nooldstructs" || name == "nosignextend" || name == "setif2") {
            if (name == "emulator" || name == "noemulator") is_emulated_ = name == "emulator";
            if (name == "m510" || name == "nom510") {
                if (const bool is_old = name == "m510"; is_old || is_510_) {
                    is_510_ = is_old;
                    is_scoped_ = !is_old;
                    if (is_old && !settings_.are_letters_said) change_letters(Settings::Case::Capitals);
                }
                has_old_structures_ = has_old_macros_ = name == "m510";
            }
            if (name == "oldmacros" || name == "nooldmacros") has_old_macros_ = name == "oldmacros";
            if (name == "oldstructs" || name == "nooldstructs") has_old_structures_ = name == "oldstructs";
        } else {
            throw Fault{2008, name};
        }
    } while (c.take_mark(","));
}

// ---- What begins with a directive's own word

bool Assembler::directive(const std::string& line, Cursor& c) {
    if (c.peek().kind != Word::Kind::Name) return false;
    const std::string name = c.peek().small, first_as_written = c.peek().text;
    // (a name of the source's own that is called like one: `name proc`, `page equ`)
    const std::string_view rest = trimmed(std::string_view(line).substr(c.peek().end));
    if (is_among(kSaidOnly, std::string_view(name))) {
        if (listing_) listing_directive(name, rest);
        return true;
    }
    if (name == "dosseg" || name == ".dosseg") {        // (the linker puts the segments into the order of a DOS program)
        is_dosseg_ = true;
        return true;
    }
    if (no_keywords_.contains(name)) return false;
    const auto done = [&] {
        if (!c.is_end()) throw Fault{2008, c.peek().text};
        return true;
    };
    if (name.starts_with('.')) {
        c.take();
        if (name.size() > 1 && name[1] >= '0' && name[1] <= '9') {
            processor(name);
            return done();
        }
        if (name == ".no87" || name == ".mmx" || name == ".xmm") {
            processor(name);
            return done();
        }
        if (is_among(kSimpleSegments, std::string_view(name))) {
            std::string full = name;
            if ((name == ".data" || name == ".fardata") && c.take_mark("?")) full += '?';
            const Listing::Silence silence(full == ".stack" ? told() : nullptr);
            simple_segment(full, c);
            list_place();
            return done();
        }
        if (name == ".model") {
            model(c);
            return done();
        }
        if (name == ".radix") {
            const int before = std::exchange(radix_, 10);
            try {
                radix_ = static_cast<int>(number(c));
            } catch (...) {
                radix_ = before;
                throw;
            }
            if (radix_ < 2 || radix_ > 16) {
                radix_ = before;
                throw Fault{2113, ""};
            }
            return done();
        }
        if (name == ".startup") {
            define_label("@Startup", &kNear, 1, false);
            Cursor here_name{words_of("@Startup")};
            entry_ = expression(here_name);
            if (model_ == Model::Tiny || model_ == Model::Flat) return true;
            if (is_stack_far_) {
                write("mov dx, DGROUP");
                write("mov ds, dx");
                return true;
            }
            write("mov dx, DGROUP");
            write("mov ds, dx");
            if (cpu_ == 0) {
                for (const char* one : {"mov bx, ss", "sub bx, dx", "shl bx, 1", "shl bx, 1", "shl bx, 1", "shl bx, 1", "cli", "mov ss, dx", "add sp, bx", "sti"}) write(one);
            } else {
                for (const char* one : {"mov bx, ss", "sub bx, dx", "shl bx, 4", "mov ss, dx", "add sp, bx"}) write(one);
            }
            return true;
        }
        if (name == ".exit") {
            if (rest.empty()) {
                write("mov ah, 4Ch");
            } else {
                Cursor inside{words_of(rest)};
                const Value v = expression(inside);
                if (v.is_number()) write(std::format("mov ax, {}", 0x4C00 + (v.number & 0xFF)));
                else {
                    write("mov al, " + std::string(rest));
                    write("mov ah, 4Ch");
                }
            }
            write("int 21h");
            return true;
        }
        if (name.starts_with(".err")) {
            const std::string kind = name.substr(4);
            const auto fail = [&](int number) { throw Fault{number, std::string(rest)}; };
            if (kind.empty()) fail(2052);
            if (kind == "nz" || kind == "e") {
                const Value v = expression(c);
                if (v.is_unknown) return true;
                const bool is_zero = v.number == 0;
                if (kind == "nz" && !is_zero) fail(2054);
                if (kind == "e" && is_zero) fail(2053);
                return true;
            }
            if (kind == "def" || kind == "ndef") {
                const bool is_defined = find_defined(rest.substr(0, rest.find_first_of(" \t,"))) != nullptr;
                if (is_defined == (kind == "def")) fail(kind == "def" ? 2056 : 2055);
                return true;
            }
            const std::vector<std::string> items = text_items(rest);
            if (kind == "b" || kind == "nb") {
                if (trimmed(items[0]).empty() == (kind == "b")) fail(kind == "b" ? 2057 : 2058);
                return true;
            }
            if (kind == "idn" || kind == "idni" || kind == "dif" || kind == "difi") {
                if (items.size() < 2) throw Fault{2051, ""};
                const bool is_same = kind.ends_with('i') ? same_name(items[0], items[1]) : items[0] == items[1];
                if (is_same == kind.starts_with("idn")) fail(kind.starts_with("idn") ? 2060 : 2059);
                return true;
            }
        }
        if (block_statement(name, rest)) return true;
        throw Fault{2008, name};
    }

    // (`x db 5` is one of data, whatever x is called)
    if (name == "end") {
        c.take();
        if (!c.is_end()) entry_ = operand(c);
        if (settings_.is_coff && entry_ && entry_->symbol != nullptr) {
            // (the linker sees its name)
            Symbol& start = symbol(entry_->symbol->name);
            if (start.convention == Convention::None) start.convention = language_;
            if (!written_name(start).starts_with('_')) warn(4022, start.name);
        }
        has_ended_ = true;
        if (procedure_) {
            const std::string open = procedure_->name;
            leave_procedures();
            throw Fault{1010, open};
        }
        while (!open_.empty() && open_.size() == 1 && model_ != Model::None) close_segment();
        return true;
    }
    if (name == "assume") {
        c.take();
        assume(c);
        return done();
    }
    if (name == "public") {
        c.take();
        publics(c);
        return done();
    }
    if (name == "extrn" || name == "extern" || name == "externdef" || name == "comm") {
        c.take();
        externals(c, name);
        return done();
    }
    if (name == "org") {
        c.take();
        origin(c);
        return done();
    }
    if (name == "align" || name == "even") {
        c.take();
        const Listing::Silence silence(told());
        align(name == "even" ? 2 : c.is_end() ? 1u << here().alignment : static_cast<std::uint32_t>(number(c)));
        return done();
    }
    if (name == "option") {
        c.take();
        option(c, line);
        return true;
    }
    if (name == "local" && c.peek(1).kind == Word::Kind::Name) {
        if (!procedure_) throw Fault{2012, ""};
        c.take();
        local_statement(c);
        return done();
    }
    if (name == "invoke") {
        invoke(rest);
        return true;
    }
    if (name == "includelib") {
        libraries_seen(rest);
        return true;
    }
    if (name == "struc" || name == "struct" || name == "union" || name == "ends") return false;
    if (name == "popcontext" || name == "pushcontext" || name == ".seq") throw Fault{2199, name};
    // Data without a name.
    const Word second = c.peek(1);
    if (const Type* const type = data_type(first_as_written); type != nullptr && !(second.kind == Word::Kind::Name && second.small == "ptr") &&
                                                  !(second.kind == Word::Kind::Name && (second.small == "typedef" || second.small == "ends" || second.small == "proto"))) {
        if (c.is_end() || rest.empty()) throw Fault{2008, name};
        data("", *type, rest, false);
        return true;
    }
    return false;
}

void Assembler::libraries_seen(std::string_view name) {
    std::string text(name);
    if (text.starts_with('<') && text.ends_with('>')) text = text.substr(1, text.size() - 2);
    if (pass_ == 1 && !is_among(libraries_, text)) libraries_.push_back(text);
}

// DB and the like, and the types by their names.
const Type* Assembler::data_type(std::string_view name) const {
    constexpr std::pair<std::string_view, std::string_view> kOld[] = {{"db", "byte"}, {"dw", "word"}, {"dd", "dword"}, {"df", "fword"}, {"dp", "fword"}, {"dq", "qword"}, {"dt", "tbyte"}};
    const auto old = std::ranges::find(kOld, in_small(name), &std::pair<std::string_view, std::string_view>::first);
    const Type* const type = type_named(old != std::ranges::end(kOld) ? old->second : name);
    return type != nullptr && type->kind != Type::Kind::Code && type->kind != Type::Kind::Procedure ? type : nullptr;
}

// ---- What stands behind a name

bool Assembler::named_directive(const std::string& line, Cursor& c) {
    const Word first = c.peek(), second = c.peek(1);
    if (first.kind != Word::Kind::Name && first.kind != Word::Kind::Mark) return false;
    if (second.kind != Word::Kind::Name) return false;
    const std::string& how = second.small;
    const std::string name = first.text;
    const std::string_view rest = trimmed(std::string_view(line).substr(second.end));
    const auto done = [&] {
        if (!c.is_end()) throw Fault{2008, c.peek().text};
        return true;
    };
    if (how == "segment") {
        c.at += 2;
        segment_statement(name, c);
        list_place();
        return done();
    }
    if (how == "ends") {
        c.at += 2;
        if (open_.empty() || !is_same(open_.back()->name, name)) throw Fault{1010, name};
        const Segment& closed = *open_.back();
        close_segment();
        if (segment_ != nullptr) list_place();
        else if (listing_) listing_->place(closed.at, are_places_wide());
        return done();
    }
    if (how == "group") {
        if (settings_.is_coff) throw Fault{2214, ""};
        c.at += 2;
        Group& g = group_named(name);
        do {
            c.take_name("seg");
            const std::string segment = c.take().text;
            Segment& s = segment_named(segment);
            if (!is_among(g.segments, &s)) g.segments.push_back(&s);
            s.group = &g;
        } while (c.take_mark(","));
        return done();
    }
    if (how == "proc") {
        c.at += 2;
        procedure_statement(name, c);
        list_place();
        return done();
    }
    if (how == "endp") {
        c.at += 2;
        list_place();
        end_procedure(name);
        return done();
    }
    if (how == "proto") {
        c.at += 2;
        prototype_statement(name, c);
        return done();
    }
    if (how == "label") {
        c.at += 2;
        const Type* type = take_type(c);
        if (type == nullptr) throw Fault{2008, c.peek().text};
        if (type->kind == Type::Kind::Code && type->name == "proc") type = is_far(usual_distance()) ? &kFar : &kNear;
        define_label(name == "@@" ? "@@" + std::to_string(++unnamed_) : name, type, 1, false);
        list_place();
        return done();
    }
    if (how == "struc" || how == "struct" || how == "union") {
        c.at += 2;
        structure_statement(name, how == "union", c);
        return true;
    }
    if (how == "record") {
        record_statement(name, rest);
        return true;
    }
    if (how == "typedef") {
        c.at += 2;
        Symbol& s = symbol(name);
        if (c.is_name("proto") || (c.is_name("ptr") && c.is_name("proto", 1))) {
            const bool is_pointer = c.take().small == "ptr";
            if (is_pointer) c.take();
            auto type = std::make_unique<Type>();
            type->kind = Type::Kind::Procedure;
            type->name = name;
            type->prototype = read_prototype(c, true, nullptr);
            s.type = is_pointer ? pointer_to(type.get(), type->prototype.distance) : type.get();
            types_.push_back(std::move(type));
        } else {
            const Type* const type = take_type(c);
            if (type == nullptr) throw Fault{2008, c.peek().text};
            s.type = type;
        }
        s.kind = Symbol::Kind::Type;
        s.name = name;
        s.pass = pass_;
        return done();
    }
    if (const Type* const type = c.is_name("ptr", 2) ? nullptr : data_type(second.text)) {        // (not PUSH WORD PTR x)
        if (rest.empty()) throw Fault{2008, how};
        data(name, *type, rest, true);
        return true;
    }
    if (!is_instruction_name(first.small) && (how == "ptr" || ((how == "near" || how == "far") && c.is_name("ptr", 2)))) {     // x PTR BYTE 0
        c.at += 1;
        const Type* const type = take_type(c);
        if (type != nullptr && !c.is_end()) {
            data(name, *type, trimmed(std::string_view(line).substr(c.peek().at)), true);
            return true;
        }
    }
    return false;
}

void Assembler::warn(int number, const std::string& about) {
    const std::string file = known_text("@filecur").value_or(settings_.source_name);
    messages_.push_back({file, source_ != nullptr ? source_->line : 0, number, about});
    if (listing_) listing_->message(messages_.size() - 1);
}

void Assembler::report(const Fault& f) {
    std::uint32_t line = 0;
    std::string file = settings_.source_name;
    for (const Source* s = source_; s != nullptr; s = s->caller) {
        if (s->file == nullptr) continue;
        file = *s->file;
        line = s->line;
        break;
    }
    messages_.push_back({file, line, f.number, f.about});
    if (listing_) listing_->message(messages_.size() - 1);
}

}  // namespace cb::build::own_masm
