// The object file, in Intel's and Microsoft's object module format: names, segments, groups, names for others and of others, then the bytes with
// the places that the linker fills in.
#include <algorithm>
#include <utility>

#include "build/masm/assembler.hpp"

namespace cb::build::own_masm {

namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint8_t kHeader = 0x80, kComment = 0x88, kEnd = 0x8A, kExternal = 0x8C, kPublic = 0x90, kLines = 0x94, kNames = 0x96, kSegment = 0x98, kGroup = 0x9A, kFixups = 0x9C,
                       kData = 0xA0, kCommon = 0xB0;
constexpr std::uint8_t kWide = 1;                    // a record's kind, when its numbers are of 32 bits
constexpr std::uint8_t kDependency = 0xE9, kDefaultLibrary = 0x9F, kPassTwo = 0xA2, kDataInCode = 0xFD, kLinkerDirective = 0xFE, kWeak = 0xA8, kOmfExtension = 0xA0, kExport = 2, kDebuggerForm = 0xA1, kDosOrder = 0x9E;
constexpr std::size_t kUsualLongest = 1000;          // of a record of names, as MASM has it; our builds take them whole

class Records {
public:
    Bytes out;

    void put(std::uint8_t kind, const Bytes& body) {
        const std::size_t size = body.size() + 1, start = out.size();
        out.push_back(kind);
        out.push_back(static_cast<std::uint8_t>(size));
        out.push_back(static_cast<std::uint8_t>(size >> 8));
        out.insert(out.end(), body.begin(), body.end());
        unsigned sum = 0;
        for (std::size_t i = start; i < out.size(); ++i) sum += out[i];
        out.push_back(static_cast<std::uint8_t>(0u - sum));
    }
};

void put_text(Bytes& to, std::string_view text) {
    text = text.substr(0, 255);
    to.push_back(static_cast<std::uint8_t>(text.size()));
    to.insert(to.end(), text.begin(), text.end());
}
void put_index(Bytes& to, int index) {
    if (index >= 0x80) to.push_back(static_cast<std::uint8_t>(0x80 | index >> 8));
    to.push_back(static_cast<std::uint8_t>(index));
}
void put_plain(Bytes& to, std::uint32_t number, unsigned size) {
    for (unsigned i = 0; i < size; ++i) to.push_back(static_cast<std::uint8_t>(number >> (8 * i)));
}

bool is_of_16_bits(const Symbol& s) { return s.segment != nullptr && !s.segment->is_32; }

// How long a common variable is.
void put_length(Bytes& to, std::uint32_t n) {
    const unsigned size = n < 0x80 ? 0 : n < 0x10000 ? 2 : n < 0x1000000 ? 3 : 4;
    if (size != 0) to.push_back(size == 2 ? 0x81 : size == 3 ? 0x84 : 0x88);
    put_plain(to, n, size == 0 ? 1 : size);
}

}  // namespace

std::vector<std::uint8_t> Assembler::object_file(const std::string& module_name, std::span<const SourceFile> sources) const {
    const std::size_t kLongest = sources.empty() ? kUsualLongest : 60000;
    const std::size_t kLongestFixups = sources.empty() ? kUsualLongest : 1012;
    Records r;
    Bytes body;
    put_text(body, module_name);
    r.put(kHeader, body);
    if (is_dosseg_) r.put(kComment, {0x80, kDosOrder});
    if (settings_.has_types) r.put(kComment, {0, kDebuggerForm, 1, 'C', 'V'});
    if (!sources.empty()) {
        for (const SourceFile& s : sources) {
            body = {0x80, kDependency};
            put_plain(body, s.time, 4);
            put_text(body, s.name);
            r.put(kComment, body);
        }
        r.put(kComment, {0x80, kDependency});
    }

    std::vector<const Segment*> segments;
    for (const auto& s : segments_)
        if (s->number != 0) segments.push_back(s.get());
    std::ranges::sort(segments, {}, &Segment::number);
    std::vector<const Group*> groups;
    for (const auto& g : groups_)
        if (g->number != 0 && !(g->is_flat && std::ranges::none_of(segments, [](const Segment* s) { return s->is_32; }))) groups.push_back(g.get());
    std::ranges::sort(groups, {}, &Group::number);
    const auto number_of_group = [&](const Group* g) { return static_cast<int>(std::ranges::find(groups, g) - groups.begin()) + 1; };

    const auto flat_one = std::ranges::find_if(groups, &Group::is_flat);
    const Group* const flat = flat_one != groups.end() ? *flat_one : nullptr;

    // The names: none first, then each once in the order of its first use. (For our builds a class has a name of its own, also where a segment has the same.)
    std::vector<std::string> names = {""};
    std::map<std::pair<bool, std::string>, int> number_of_name;
    const auto name = [&](const std::string& text, bool is_class = false) {
        int& number = number_of_name[{is_class && !sources.empty(), text}];
        if (number == 0) {
            if (text.empty()) return number = 1;
            names.push_back(text);
            number = static_cast<int>(names.size());
        }
        return number;
    };
    auto next_group = groups.begin();
    const auto name_groups = [&](int before) {
        for (; next_group != groups.end() && (sources.empty() || (*next_group)->segments_before <= before); ++next_group) name(shown((*next_group)->name));
    };
    for (const Segment* s : segments) {
        name_groups(s->number - 1);
        name(shown(s->class_name), true);
        name(shown(s->name));
    }
    name_groups(static_cast<int>(segments.size()));
    body.clear();
    for (const std::string& n : names) {
        if (body.size() + n.size() + 1 > kLongest) {
            r.put(kNames, body);
            body.clear();
        }
        put_text(body, n);
    }
    r.put(kNames, body);

    for (const Segment* s : segments) {
        body.clear();
        const bool is_full = !s->is_32 && s->size == 0x10000;
        const unsigned alignment = s->is_absolute ? 0 : s->alignment == 0 ? 1 : s->alignment == 1 ? 2 : s->alignment == 2 ? 5 : s->alignment == 4 ? 3 : 4;
        body.push_back(static_cast<std::uint8_t>(alignment << 5 | static_cast<unsigned>(s->combine) << 2 | (is_full ? 2 : 0) | (s->is_32 ? 1 : 0)));
        if (s->is_absolute) {
            put_plain(body, s->frame, 2);
            body.push_back(0);
        }
        const bool needs_wide = s->is_32 && (s->size > 0xFFFF || !sources.empty());
        put_plain(body, s->size, needs_wide ? 4 : 2);
        put_index(body, name(shown(s->name)));
        put_index(body, name(shown(s->class_name), true));
        put_index(body, 1);
        r.put(needs_wide ? kSegment | kWide : kSegment, body);
        if (is_among(s->is_instruction, true) && !sources.empty()) r.put(kComment, {0x80, kLinkerDirective, 'O', static_cast<std::uint8_t>(s->number)});
    }
    for (const Group* g : groups) {
        body.clear();
        put_index(body, name(shown(g->name)));
        for (const Segment* s : g->segments) {
            if (s->number == 0) continue;
            body.push_back(0xFF);
            put_index(body, s->number);
        }
        r.put(kGroup, body);
    }

    // The names of others, numbered.
    std::vector<int> external_numbers;
    std::map<const Symbol*, int> number_of_external;
    int next = 0;
    body.clear();
    const auto flush = [&](std::uint8_t kind) {
        if (!body.empty()) r.put(kind, body);
        body.clear();
    };
    bool are_common = false;
    for (const Symbol* s : externals_) {
        const std::string written = written_name(*s);
        const bool is_common = s->kind == Symbol::Kind::Common;
        if (is_common != are_common || body.size() + written.size() + 16 > kLongest) flush(are_common ? kCommon : kExternal);
        are_common = is_common;
        put_text(body, written);
        body.push_back(0);
        if (is_common) {
            body.push_back(s->is_far_common ? 0x61 : 0x62);
            if (s->is_far_common) {
                put_length(body, s->count);
                put_length(body, s->type->size);
            } else {
                put_length(body, s->count * s->type->size);
            }
        }
        number_of_external[s] = ++next;
    }
    flush(are_common ? kCommon : kExternal);
    for (const Symbol* s : externals_) {            // (the name taken when nobody has another one may be one of this file)
        const auto other = s->second.empty() ? symbols_.end() : symbols_.find(key(s->second));
        if (other == symbols_.end() || !other->second->is_public || number_of_external.contains(other->second.get())) continue;
        put_text(body, written_name(*other->second));
        body.push_back(0);
        number_of_external[other->second.get()] = ++next;
    }
    flush(kExternal);

    // Those others may use: one record for each run in the same segment. (Our builds' objects have at most so many in one.)
    const std::size_t most = sources.empty() ? SIZE_MAX : 101;
    std::size_t count = 0;
    const Segment* in = nullptr;
    bool is_of_number = false, is_open = false, are_wide = false;
    const auto end_publics = [&] {
        if (is_open) r.put(are_wide ? kPublic | kWide : kPublic, body);
        is_open = false;
        body.clear();
    };
    for (const Symbol* s : publics_) {
        if (s->kind != Symbol::Kind::Label && s->kind != Symbol::Kind::Number) continue;
        const bool is_number = s->kind == Symbol::Kind::Number;
        const Segment* const where = is_number ? nullptr : s->segment;
        const std::string written = written_name(*s);
        const bool needs_wide = s->value > 0xFFFF;
        if (!is_open || where != in || is_number != is_of_number || needs_wide != are_wide || count == most || body.size() + written.size() + 8 > kLongest) {
            end_publics();
            const Group* const base = where == nullptr ? nullptr : where->is_flat ? flat : where->group;
            put_index(body, base != nullptr ? number_of_group(base) : 0);
            put_index(body, where != nullptr ? where->number : 0);
            if (where == nullptr) put_plain(body, 0, 2);
            is_open = true;
            count = 0;
            in = where;
            is_of_number = is_number;
            are_wide = needs_wide;
        }
        ++count;
        put_text(body, written);
        put_plain(body, static_cast<std::uint32_t>(s->value), are_wide ? 4 : 2);
        body.push_back(0);
    }
    end_publics();
    for (const Symbol* s : exports_) {
        body = {0, kOmfExtension, kExport, static_cast<std::uint8_t>(std::min(s->parameter_bytes / (is_of_16_bits(*s) ? 2 : 4), 31u))};
        put_text(body, written_name(*s));
        body.push_back(0);
        r.put(kComment, body);
    }
    for (const std::string& library : libraries_) {
        body = {0x80, kDefaultLibrary};
        body.insert(body.end(), library.begin(), library.end());
        r.put(kComment, body);
    }
    for (const Symbol* s : externals_) {
        if (s->second.empty()) continue;
        const auto other = symbols_.find(key(s->second));
        if (other == symbols_.end() || !number_of_external.contains(other->second.get())) continue;
        body = {0x80, kWeak};
        put_index(body, number_of_external[s]);
        put_index(body, number_of_external[other->second.get()]);
        r.put(kComment, body);
    }
    if (settings_.is_for_builds || !entry_) r.put(kComment, {0, kPassTwo, 1});      // (the place to start at stands behind it)

    // MASM's way: the place of the name stands in the fixup, only what is added to it in the bytes.
    const auto is_apart = [&](const Fixup& f) { return sources.empty() && f.origin != 0; };
    const auto put_target = [&](Bytes& to, const Fixup& f, std::uint8_t first) {
        // The frame: a group, a segment, or the target's own; the target: a segment, a group, or a name of another file.
        std::uint8_t how = 0;
        Bytes frame, target;
        if (f.frame_group != nullptr) {
            how = 1 << 4;
            put_index(frame, number_of_group(f.frame_group));
        } else if (f.frame_segment != nullptr) {
            put_index(frame, f.frame_segment->number);
        } else {
            how = 5 << 4;
        }
        if (f.external != nullptr) {
            how |= 2;
            put_index(target, number_of_external[f.external]);
        } else if (f.group != nullptr) {
            how |= 1;
            put_index(target, number_of_group(f.group));
        } else {
            put_index(target, f.segment->number);
        }
        if (!is_apart(f)) how |= 4;         // (all that is added stands in the bytes themselves)
        to.push_back(first);
        return std::tuple{how, std::move(frame), std::move(target)};
    };

    // The places of each segment in their order, and what is added to them written into the bytes.
    std::map<const Segment*, std::pair<std::vector<Fixup>, Bytes>> filled;
    for (const Segment* s : segments) {
        auto& [fixups, bytes] = filled[s];
        fixups = s->fixups;
        bytes = s->bytes;
        std::ranges::stable_sort(fixups, {}, &Fixup::at);
        for (const Fixup& f : fixups) {
            const unsigned width = f.kind == Fixup::Kind::Far16 || f.kind == Fixup::Kind::Offset16 ? 2 : f.kind == Fixup::Kind::Far32 || f.kind == Fixup::Kind::Offset32 ? 4 : f.kind == Fixup::Kind::Segment ? 2 : 1;
            // (with a segment's number, `plus` is what is added alone)
            const std::uint32_t added = f.plus - (is_apart(f) && f.kind != Fixup::Kind::Segment ? f.origin : 0);
            const std::uint32_t plus = f.kind == Fixup::Kind::High8 ? added >> 8 : added;
            for (unsigned i = 0; i < width; ++i) bytes[f.at + i] = static_cast<std::uint8_t>(plus >> (8 * i));
        }
    }
    std::map<const Segment*, bool> has_instructions;
    for (const Segment* s : segments) has_instructions[s] = is_among(s->is_instruction, true);
    for (const Piece& piece : pieces_to_write()) {
        const Segment* const s = piece.segment;
        if (piece.is_data_place) {
            // (far calls into the segment itself may become near ones, wherever there are instructions, and not data)
            if (sources.empty() || !has_instructions[s]) continue;
            const bool needs_wide = piece.end > 0xFFFF;
            body = {0x80, kDataInCode, static_cast<std::uint8_t>(needs_wide ? 'S' : 's')};
            put_index(body, s->number);
            put_plain(body, piece.start, needs_wide ? 4 : 2);
            put_plain(body, piece.end, needs_wide ? 4 : 2);
            r.put(kComment, body);
            continue;
        }
        const auto& [fixups, bytes] = filled[s];
        auto next_fixup = std::ranges::lower_bound(fixups, piece.start, {}, &Fixup::at);
        for (std::uint32_t at = piece.start; at < piece.end;) {
            std::uint32_t end = piece.end;
            // (no place to be filled in is cut in two)
            for (auto f = next_fixup; f != fixups.end() && f->at < end; ++f)
                if (f->at + f->width() > end) end = f->at > at ? f->at : f->at + f->width();
            const bool needs_wide = at > 0xFFFF;
            body.clear();
            put_index(body, s->number);
            put_plain(body, at, needs_wide ? 4 : 2);
            body.insert(body.end(), bytes.begin() + at, bytes.begin() + end);
            r.put(needs_wide ? kData | kWide : kData, body);
            body.clear();
            // (the numbers of one record are all as wide as the widest needs)
            bool is_kind_wide = s->is_32 && !sources.empty();
            for (auto f = next_fixup; f != fixups.end() && f->at < end; ++f) is_kind_wide |= is_apart(*f) && f->origin > 0xFFFF;
            const std::uint8_t kind = is_kind_wide ? kFixups | kWide : kFixups;
            for (; next_fixup != fixups.end() && next_fixup->at < end; ++next_fixup) {
                const Fixup& f = *next_fixup;
                constexpr std::uint8_t kPlaces[] = {0, 4, 1, 2, 3, 9, 11};
                const std::uint32_t where = f.at - at;
                const auto first = static_cast<std::uint8_t>(0x80 | (f.is_relative ? 0 : 0x40) | kPlaces[static_cast<std::size_t>(f.kind)] << 2 | where >> 8);
                auto [how, frame, target] = put_target(body, f, first);
                body.push_back(static_cast<std::uint8_t>(where));
                body.push_back(how);
                body.insert(body.end(), frame.begin(), frame.end());
                body.insert(body.end(), target.begin(), target.end());
                if (is_apart(f)) put_plain(body, f.origin, is_kind_wide ? 4 : 2);
                if (body.size() > kLongestFixups) {
                    r.put(kind, body);
                    body.clear();
                }
            }
            if (!body.empty()) r.put(kind, body);
            at = end;
        }
    }
    // (the lines of a file that was included stand behind its name)
    const std::string* file = &settings_.source_name;
    const auto now_of = [&](const std::string* next) {
        if (next == nullptr || next == file) return;
        file = next;
        Bytes name_of_file;
        put_text(name_of_file, next == &settings_.source_name ? module_name : *next);
        r.put(kHeader, name_of_file);
    };
    for (const Segment* s : segments) {
        if (s->lines.empty()) continue;
        const bool is_wide = s->size > 0xFFFF || (s->is_32 && settings_.is_for_builds);
        body.clear();
        for (std::size_t line = 0; line < s->lines.size(); ++line) {
            if (s->lines[line].file != nullptr && s->lines[line].file != file) {
                if (!body.empty()) r.put(is_wide ? kLines | kWide : kLines, body);
                body.clear();
                now_of(s->lines[line].file);
            }
            if (body.empty()) {
                put_index(body, s->group != nullptr ? number_of_group(s->group) : 0);
                put_index(body, s->number);
            }
            put_plain(body, s->lines[line].line, 2);
            put_plain(body, s->lines[line].at, is_wide ? 4 : 2);
            if (body.size() > kLongest) {
                r.put(is_wide ? kLines | kWide : kLines, body);
                body.clear();
            }
        }
        if (!body.empty()) r.put(is_wide ? kLines | kWide : kLines, body);
    }
    now_of(&settings_.source_name);

    if (!entry_) {
        r.put(kEnd, {0});
    } else {
        Fixup f = const_cast<Assembler*>(this)->fixup_of(*entry_, 0, Fixup::Kind::Far16, false);
        if (sources.empty() && f.frame_group != nullptr && f.frame_group->is_flat) f.frame_group = nullptr;
        body.clear();
        auto [how, frame, target] = put_target(body, f, 0xC1);
        // (here the distance is written behind it)
        const bool needs_wide = f.segment != nullptr && f.segment->is_32;
        body.push_back(static_cast<std::uint8_t>(how & ~4));
        body.insert(body.end(), frame.begin(), frame.end());
        body.insert(body.end(), target.begin(), target.end());
        put_plain(body, f.plus, needs_wide ? 4 : 2);
        r.put(needs_wide ? kEnd | kWide : kEnd, body);
    }
    return std::move(r.out);
}

}  // namespace cb::build::own_masm
