// /Zi: the records of the debugger, as ML 6.1 makes them of a source: variables, labels, procedures with their parameters and variables, and types.
#include "build/masm/debug_records.hpp"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <map>
#include <tuple>
#include <utility>

#include "build/masm/assembler.hpp"

namespace cb::build::own_masm {

namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint32_t kSignature = 1;
constexpr std::uint16_t kCompiler = 0x0001, kTypeName = 0x0004, kEnd = 0x0006, kObjectName = 0x0009;
// (those with an address, for 16 bits; for 32 bits they are higher by 0x100)
constexpr std::uint16_t kOnStack = 0x0100, kData = 0x0101, kPublicData = 0x0102, kProcedure = 0x0104, kPublicProcedure = 0x0105, kLabel = 0x0109, kFor32 = 0x0100;
constexpr std::uint16_t kPointerType = 0x0002, kStructureType = 0x0005, kProcedureType = 0x0008, kListOfTypes = 0x0201, kFields = 0x0204, kBitsType = 0x0206, kMember = 0x0406;
constexpr std::uint16_t kNoType = 0, kVoid = 0x0003, kFirstType = 0x1000, kNearPointer = 0x0100, kFarPointer = 0x0200;
constexpr std::uint16_t kPublicMember = 3, kPacked = 1;
constexpr std::uint8_t kMasm = 3, kFarReturn = 4;
constexpr std::string_view kProgram = "CodeBreaker's assembler";

void put(Bytes& to, std::uint32_t number, unsigned size) {
    for (unsigned i = 0; i < size; ++i) to.push_back(static_cast<std::uint8_t>(number >> (8 * i)));
}
void put_name(Bytes& to, std::string_view name) {
    name = name.substr(0, 255);
    to.push_back(static_cast<std::uint8_t>(name.size()));
    to.insert(to.end(), name.begin(), name.end());
}
// A number in a type: small ones as they are, others behind a word that says how long they are.
void put_number(Bytes& to, std::uint32_t number) {
    if (number < 0x8000) return put(to, number, 2);
    const bool is_word = number <= 0xFFFF;
    put(to, is_word ? 0x8002 : 0x8004, 2);
    put(to, number, is_word ? 2 : 4);
}
// (types and members end at a multiple of 4)
void fill_up(Bytes& to, std::size_t before) {
    for (std::size_t left = (4 - (to.size() + before) % 4) % 4; left != 0; --left) to.push_back(static_cast<std::uint8_t>(0xF0 + left));
}

class Types {
public:
    explicit Types(bool is_32) : is_32_(is_32) {}

    std::uint16_t number_of(const Type* type) {
        if (type == nullptr) return kVoid;
        seen_.push_back(type);
        if (const auto known = numbers_.find(type); known != numbers_.end()) return known->second;
        switch (type->kind) {
        case Type::Kind::Number: return numbers_[type] = type->size == 1 ? 0x20 : type->size == 2 ? 0x21 : type->size == 4 ? 0x22 : type->size == 6 ? 0x44 : type->size == 8 ? 0x76 : 0x42;
        case Type::Kind::Signed: return numbers_[type] = type->size == 1 ? 0x10 : type->size == 2 ? 0x11 : type->size == 4 ? 0x12 : 0x76;
        case Type::Kind::Real: return numbers_[type] = type->size == 4 ? 0x40 : type->size == 8 ? 0x41 : 0x42;
        case Type::Kind::Pointer: return pointer(type);
        case Type::Kind::Structure: case Type::Kind::Union: case Type::Kind::Record: return structure(type);
        case Type::Kind::Procedure: return numbers_[type] = procedure(type->prototype);
        case Type::Kind::Code: break;
        }
        return kNoType;
    }
    std::uint16_t procedure(const Prototype& prototype) {
        const std::uint16_t number = take_number(), list = take_number();
        const auto count = static_cast<std::uint32_t>(prototype.parameters.size());
        Bytes one;
        put(one, kProcedureType, 2);
        put(one, kVoid, 2);
        put(one, 0, 2);
        put(one, count, 2);
        put(one, list, 2);
        set(number, std::move(one));
        Bytes all;
        put(all, kListOfTypes, 2);
        put(all, count, 2);
        for (const Prototype::Parameter& p : prototype.parameters) put(all, p.type != nullptr ? number_of(p.type) : kNoType, 2);
        set(list, std::move(all));
        return number;
    }
    bool has_seen(const Type* type) const { return is_among(seen_, type); }
    Bytes bytes() const {
        Bytes out;
        put(out, kSignature, 4);
        for (const Bytes& one : all_) {
            put(out, static_cast<std::uint32_t>(one.size()), 2);
            out.insert(out.end(), one.begin(), one.end());
        }
        return out;
    }

private:
    std::uint16_t take_number() {
        all_.emplace_back();
        return static_cast<std::uint16_t>(kFirstType + all_.size() - 1);
    }
    void set(std::uint16_t number, Bytes one) {
        fill_up(one, 2);                    // (its length stands before it)
        all_[number - kFirstType] = std::move(one);
    }
    std::uint16_t pointer(const Type* type) {
        const bool is_near_16 = type->distance == Distance::Near16, is_far_16 = type->distance == Distance::Far16;
        if (type->target != nullptr && !is_32_ && (is_near_16 || is_far_16))
            if (const std::uint16_t to = number_of(type->target); to != kNoType && to < 0x100) return numbers_[type] = static_cast<std::uint16_t>(to | (is_far_16 ? kFarPointer : kNearPointer));
        const std::uint16_t number = numbers_[type] = take_number();
        Bytes one;
        put(one, kPointerType, 2);
        put(one, is_near_16 ? 0 : is_far_16 ? 1 : type->distance == Distance::Far32 ? 0x0B : 0x0A, 2);
        put(one, number_of(type->target), 2);
        put(one, 0, 4);
        set(number, std::move(one));
        return number;
    }
    void put_fields(Bytes& to, const Type& in, std::uint32_t at, std::uint32_t& count) {
        for (const Field& f : in.fields) {
            const bool is_record = in.kind == Type::Kind::Record;
            if (f.is_group && f.type != nullptr) {
                put_fields(to, *f.type, at + f.offset, count);
                continue;
            }
            if (f.name.empty()) continue;
            std::uint16_t type = 0;
            if (is_record) {
                type = take_number();
                Bytes bits;
                put(bits, kBitsType, 2);
                put(bits, f.width, 1);
                put(bits, f.shift, 1);
                put(bits, in.size == 1 ? 0x20 : in.size == 2 ? 0x21 : 0x22, 2);
                set(type, std::move(bits));
            } else {
                type = number_of(f.type);
            }
            put(to, kMember, 2);
            put(to, type, 2);
            put(to, kPublicMember, 2);
            put_number(to, is_record ? 0 : at + f.offset);
            put_name(to, f.name);
            fill_up(to, 2);
            ++count;
        }
    }
    std::uint16_t structure(const Type* type) {
        const std::uint16_t number = numbers_[type] = take_number(), fields = take_number();
        std::uint32_t count = 0;
        Bytes all;
        put(all, kFields, 2);
        put_fields(all, *type, 0, count);
        set(fields, std::move(all));
        Bytes one;
        put(one, kStructureType, 2);
        put(one, count, 2);
        put(one, fields, 2);
        put(one, kPacked, 2);
        put(one, 0, 4);
        put_number(one, type->size);
        put_name(one, type->name);
        set(number, std::move(one));
        return number;
    }

    const bool is_32_;
    std::vector<Bytes> all_;
    std::map<const Type*, std::uint16_t> numbers_;
    std::vector<const Type*> seen_;
};

class Symbols {
public:
    Bytes bytes;
    std::vector<DebugRecords::Place> places;

    Symbols() { put(bytes, kSignature, 4); }
    void begin(std::uint16_t kind) {
        start_ = bytes.size();
        put(bytes, 0, 2);
        put(bytes, kind, 2);
    }
    void end() {
        const std::size_t length = bytes.size() - start_ - 2;
        bytes[start_] = static_cast<std::uint8_t>(length);
        bytes[start_ + 1] = static_cast<std::uint8_t>(length >> 8);
    }
    void address(const Symbol* symbol, bool is_wide) {
        places.push_back({static_cast<std::uint32_t>(bytes.size()), symbol});
        put(bytes, 0, 4);
        if (is_wide) put(bytes, 0, 2);
    }

private:
    std::size_t start_ = 0;
};

}  // namespace

void Assembler::code_goes_on(std::uint32_t from) {
    if (!settings_.has_lines || !settings_.is_coff || procedure_ || is_run_open_) return;
    auto made = std::make_shared<Symbol>();
    made->name = std::format("$$${:05}", code_ranges_.size() + 1);
    made->kind = Symbol::Kind::Label;
    made->pass = pass_;
    made->is_procedure = true;
    made->convention = language_;
    made->segment = segment_;
    made->value = from;
    code_ranges_.push_back({made.get(), made, file_source().file, file_source().line});
    is_run_open_ = true;
}

void Assembler::end_run() {
    if (is_run_open_) code_ranges_.back().made->size = code_ranges_.back().made->segment->at - static_cast<std::uint32_t>(code_ranges_.back().made->value);
    is_run_open_ = false;
}

DebugRecords Assembler::debug_records(const std::string& object_name) const {
    const bool is_flat = model_ == Model::Flat;
    Types types(is_flat);
    Symbols out;
    out.begin(kObjectName);
    put(out.bytes, kSignature, 4);
    put_name(out.bytes, object_name);
    out.end();
    out.begin(kCompiler);
    const std::uint32_t data = model_ == Model::Compact || model_ == Model::Large ? 1 : model_ == Model::Huge ? 2 : 0;
    const std::uint32_t code = model_ == Model::Medium || model_ == Model::Large ? 1 : model_ == Model::Huge ? 2 : 0;
    put(out.bytes, static_cast<std::uint32_t>(std::max(cpu_, 1)), 1);
    put(out.bytes, kMasm | data << 13 | code << 16, 3);
    put_name(out.bytes, kProgram);
    out.end();

    // The names by their places; those of a procedure stand behind it, first its parameters and variables.
    std::map<std::string, std::vector<const Symbol*>> of_procedure;
    std::map<const Symbol*, std::string> key_of;
    std::vector<const Symbol*> outside;
    for (const auto& [name, s] : symbols_) {
        if (s->pass != pass_ || s->name.empty() || s->name.starts_with("@@")) continue;
        const std::size_t inner = name.find('\x01');
        (inner == std::string::npos ? outside : of_procedure[name.substr(0, inner)]).push_back(s.get());
        if (s->is_procedure) key_of[s.get()] = name;
    }
    const auto in_order = [](std::vector<const Symbol*>& all) {
        std::ranges::sort(all, {}, [](const Symbol* s) {
            const bool is_local = s->kind == Symbol::Kind::Local;
            return std::tuple(is_local ? s->value < 0 ? 1 : 0 : 2, s->segment != nullptr ? s->segment->number : 0, is_local ? std::abs(s->value) : s->value, s->name);
        });
    };
    in_order(outside);

    const auto place = [&](const Symbol* s) {       // a variable or a label
        if (s->kind != Symbol::Kind::Label || s->segment == nullptr || s->segment->number == 0) return;
        const bool is_wide = s->segment->is_32;
        if (settings_.is_coff && !is_wide) return;      // (this format has no places of 16 bits for it)
        const bool is_code = s->type == nullptr || s->type->kind == Type::Kind::Code;
        out.begin(static_cast<std::uint16_t>((is_code ? kLabel : s->is_public ? kPublicData : kData) + (is_wide ? kFor32 : 0)));
        out.address(s, is_wide);
        if (is_code) put(out.bytes, 0, 1);
        else put(out.bytes, types.number_of(s->type), 2);
        put_name(out.bytes, s->name);
        out.end();
    };
    const auto begin_code = [&](const Symbol* s) {
        const Prototype none;
        const Prototype& prototype = s->prototype != nullptr ? s->prototype->prototype : none;
        const bool is_wide = s->segment->is_32;
        const unsigned width = is_wide ? 4 : 2;
        out.begin(static_cast<std::uint16_t>((s->is_public ? kPublicProcedure : kProcedure) + (is_wide ? kFor32 : 0)));
        put(out.bytes, 0, 4);               // (the linker writes where the one around it, its end and the next one stand)
        put(out.bytes, 0, 4);
        put(out.bytes, 0, 4);
        put(out.bytes, s->size, width);
        put(out.bytes, std::min(s->first_instruction, s->size), width);
        put(out.bytes, s->size, width);
        out.address(s, is_wide);
        put(out.bytes, types.procedure(prototype), 2);
        put(out.bytes, is_far(prototype.distance) ? kFarReturn : 0, 1);
        put_name(out.bytes, s->name);
        out.end();
    };
    const auto end_code = [&] {
        out.begin(kEnd);
        out.end();
    };
    for (const Symbol* s : outside) {
        if (!s->is_procedure || s->segment == nullptr) {
            place(s);
            continue;
        }
        if (settings_.is_coff && !s->segment->is_32) continue;
        begin_code(s);
        std::vector<const Symbol*>& inner = of_procedure[key_of[s]];
        in_order(inner);
        for (const Symbol* one : inner) {
            if (one->kind != Symbol::Kind::Local) {
                place(one);
                continue;
            }
            out.begin(static_cast<std::uint16_t>(kOnStack + (s->segment->is_32 ? kFor32 : 0)));
            put(out.bytes, static_cast<std::uint32_t>(one->value), s->segment->is_32 ? 4 : 2);
            put(out.bytes, one->type != nullptr ? types.number_of(one->type) : kNoType, 2);
            put_name(out.bytes, one->name);
            out.end();
        }
        end_code();
    }
    for (const CodeRange& r : code_ranges_) {
        if (r.made == nullptr || !r.symbol->segment->is_32) continue;
        begin_code(r.symbol);
        end_code();
    }
    for (const Symbol* s : outside) {
        if (s->kind != Symbol::Kind::Type || s->type == nullptr || !types.has_seen(s->type)) continue;
        out.begin(kTypeName);
        put(out.bytes, types.number_of(s->type), 2);
        put_name(out.bytes, s->name);
        out.end();
    }
    return {std::move(out.bytes), types.bytes(), std::move(out.places)};
}

// In OMF the records are two segments of their own.
void Assembler::add_debug_segments(const std::string& object_name) {
    if (!settings_.has_types) return;
    DebugRecords made = debug_records(object_name);
    const auto add = [&](const char* name, const char* kind, Bytes bytes) -> Segment& {
        auto s = std::make_unique<Segment>();
        s->name = name;
        s->class_name = kind;
        s->alignment = 0;
        s->is_32 = true;
        s->number = ++segment_count_;
        s->size = s->at = static_cast<std::uint32_t>(bytes.size());
        s->bytes = std::move(bytes);
        // (a piece ends where a record does: no address is cut in two)
        constexpr std::uint32_t kMost = 1000;
        std::uint32_t start = 0;
        for (std::uint32_t at = 4; at < s->size;) {
            const std::uint32_t next = at + 2 + (s->bytes[at] | std::uint32_t{s->bytes[at + 1]} << 8);
            if (next - start > kMost && at != start) {
                pieces_.push_back({s.get(), start, at});
                start = at;
            }
            at = next;
        }
        for (; start < s->size; start += kMost) pieces_.push_back({s.get(), start, std::min(start + kMost, s->size)});
        segments_.push_back(std::move(s));
        return *segments_.back();
    };
    Segment& symbols = add("$$SYMBOLS", "DEBSYM", std::move(made.symbols));
    add("$$TYPES", "DEBTYP", std::move(made.types));
    for (const DebugRecords::Place& p : made.places) {
        Fixup f;
        f.at = p.at;
        f.segment = p.symbol->segment;
        f.kind = f.segment->is_32 ? Fixup::Kind::Far32 : Fixup::Kind::Far16;
        f.frame_segment = f.segment;
        f.plus = f.origin = static_cast<std::uint32_t>(p.symbol->value);
        symbols.fixups.push_back(f);
    }
}

}  // namespace cb::build::own_masm
