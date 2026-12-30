#include "build/link/code_view_writer.hpp"

#include <algorithm>
#include <map>
#include <tuple>
#include <utility>

#include "build/link/output.hpp"

namespace cb::build::linking {
namespace {

constexpr std::uint16_t kNoModule = 0xFFFF;
constexpr std::uint32_t kPublic16 = 0x103, kPublic32 = 0x203;           // the record of a name
constexpr std::uint32_t kFirstWord = 1;             // records begin with it: the version of the format

}  // namespace

bool is_in_program(const Program& program, std::size_t module, const DebugPart& part) { return !part.with || !program.is_left_out(module, *part.with); }

Bytes finished_records(const Program& program, std::size_t module, const DebugPart& part, const std::function<std::uint32_t(DebugPart::Place::What, std::size_t, std::size_t, std::uint32_t)>& place,
                       const std::function<std::uint32_t(DebugPart::Place::What, std::uint32_t)>& own) {
    Bytes out = part.bytes;
    for (const DebugPart::Place& p : part.places) {
        const int size = p.size;
        const auto put_number = [&](std::uint32_t v) { put_at(out, p.offset, number_at(out, p.offset, size) + v, size); };
        if (p.symbol.empty()) {
            if (!program.is_left_out(module, p.segment)) put_number(place(p.what, module, p.segment, p.displacement));
        } else if (const Symbol* const s = program.symbol(p.symbol); s != nullptr && s->place) {
            const std::uint32_t offset = s->place->offset + (p.what == DebugPart::Place::What::Section ? 0 : p.displacement);
            if (!s->place->segment) put_number(own(p.what, offset));
            else if (!program.is_left_out(s->place->module, *s->place->segment)) put_number(place(p.what, s->place->module, *s->place->segment, offset));
        }
    }
    return out;
}

Bytes CodeViewWriter::run() {
    order_ = in_order();
    made_ = made();
    find_publics();
    append(out_, as_bytes(std::string_view("NB05")));
    put(out_, 0, 4);
    // (LINK has the records of the last number in front)
    for (std::size_t i = order_.size(); i-- > 0;) records(i, DebugPart::Kind::PrecompiledTypes, Kind::PrecompiledTypes);
    for (std::size_t i = order_.size(); i-- > 0;) records(i, DebugPart::Kind::Symbols, Kind::Symbols);
    for (std::size_t i = order_.size(); i-- > 0;) records(i, DebugPart::Kind::Types, Kind::Types);
    for (std::size_t i = 0; i < made_.size(); ++i) module(static_cast<std::uint16_t>(i + 1), 0, {}, made_[i].file);
    const std::vector<std::vector<Stretch>> code = this->code();
    for (std::size_t i = 0; i < order_.size(); ++i) {
        const ObjectModule& m = p_.modules()[order_[i]];
        module(number(i), library_number(order_[i]), code[order_[i]], m.is_member ? m.name : m.file);
    }
    publics();
    libraries();
    segments();
    for (std::size_t i = 0; i < order_.size(); ++i) lines(i);
    directory();
    return std::move(out_);
}

void CodeViewWriter::begin(Kind kind, std::optional<std::uint16_t> module) { entries_.push_back({.kind = kind, .module = module.value_or(kNoModule), .at = static_cast<std::uint32_t>(out_.size())}); }

Bytes CodeViewWriter::finished(std::size_t module, const DebugPart& part) const {
    using What = DebugPart::Place::What;
    return finished_records(
        p_, module, part,
        [&](What what, std::size_t m, std::size_t segment, std::uint32_t offset) {
            if (what == What::FromBase) return from_base(m, segment, offset);
            const Place at = place(m, segment, offset);
            return what == What::Section ? at.segment : at.offset;
        },
        [&](What what, std::uint32_t value) {
            const Place at = number_of_its_own(value);
            return what == What::Section ? at.segment : at.offset;
        });
}

// Each module's names: from the last letter to the first, and behind them the variables that any module may define. The modules of one DLL give theirs together.
void CodeViewWriter::find_publics() {
    publics_.resize(p_.modules().size());
    std::map<std::pair<std::size_t, std::string_view>, std::size_t> first;
    std::vector<std::size_t> speaker(p_.modules().size());
    for (const std::size_t m : order_) speaker[m] = p_.library_of(m) == 0 ? m : first.emplace(std::pair(p_.library_of(m), std::string_view(p_.modules()[m].name)), m).first->second;
    std::vector<std::vector<const Symbol*>> own(p_.modules().size()), common(p_.modules().size());
    for (auto s = p_.symbols().rbegin(); s != p_.symbols().rend(); ++s) {
        const Symbol& symbol = s->second;
        if (!symbol.place || (symbol.place->segment ? p_.is_left_out(symbol.place->module, *symbol.place->segment) : !lists_numbers())) continue;
        if (!p_.is_common(symbol)) own[symbol.place->module].push_back(&symbol);
        else if (!symbol.users.empty()) common[symbol.users.front()].push_back(&symbol);
    }
    for (const std::size_t m : order_) {
        std::ranges::sort(common[m], {}, [&](const Symbol* s) { return p_.location(*s)->offset; });
        auto& all = publics_[speaker[m]];
        all.insert(all.end(), own[m].begin(), own[m].end());
        all.insert(all.end(), common[m].begin(), common[m].end());
    }
}

void CodeViewWriter::records(std::size_t i, DebugPart::Kind wanted, Kind kind) {
    bool is_there = false;
    for (const DebugPart& part : p_.modules()[order_[i]].debug_parts) {
        if (part.kind != wanted || part.bytes.size() <= 4 || !is_in_program(p_, order_[i], part)) continue;
        const Bytes bytes = finished(order_[i], part);
        // (the word at the beginning is there once, and only the first part of a module has it)
        if (!is_there) begin(kind, number(i));
        is_there = true;
        append(out_, bytes);
    }
    if (is_there) end();
}

void CodeViewWriter::module(std::uint16_t number, std::uint16_t library, const std::vector<Stretch>& code, std::string_view name) {
    begin(Kind::Module, number);
    put(out_, 0, 2);                                                    // (no overlay)
    put(out_, library, 2);
    put(out_, static_cast<std::uint32_t>(code.size()), 2);
    append(out_, as_bytes(std::string_view("CV")));
    for (const Stretch& s : code) {
        put(out_, s.begin.segment, 2);
        put(out_, 0, 2);
        put(out_, s.begin.offset, 4);
        put(out_, s.size, 4);
    }
    put_text(out_, name);
    end();
}

void CodeViewWriter::name(std::string_view name, const Place& at, bool is_32, bool is_number) {
    const std::size_t record = out_.size();
    put(out_, 0, 2);
    put(out_, is_32 ? kPublic32 : kPublic16, 2);
    put(out_, at.offset, is_32 ? 4 : 2);
    put(out_, at.segment, 2);
    constexpr std::uint32_t kUnknown = 0, kNumber = 1;
    put(out_, is_number ? kNumber : kUnknown, 2);                       // (its type)
    put_text(out_, name);
    put_at(out_, record, static_cast<std::uint32_t>(out_.size() - record - 2), 2);
}

void CodeViewWriter::publics() {
    for (std::size_t i = 0; i < made_.size(); ++i) {
        begin(Kind::Publics, static_cast<std::uint16_t>(i + 1));
        put(out_, kFirstWord, 4);
        if (!made_[i].name.empty()) name(made_[i].name, made_[i].place, true);
        end();
    }
    for (std::size_t i = 0; i < order_.size(); ++i) {
        if (publics_[order_[i]].empty()) continue;
        begin(Kind::Publics, number(i));
        put(out_, kFirstWord, 4);
        for (const Symbol* const s : publics_[order_[i]]) {
            const Symbol::Place& at = *s->place;
            if (at.segment) name(s->name, place(at.module, *at.segment, at.offset), p_.combined(at.module, *at.segment).is_32);
            else name(s->name, number_of_its_own(at.offset), at.offset > 0xFFFF, true);
        }
        end();
    }
}

void CodeViewWriter::libraries() {
    begin(Kind::Libraries);
    put_text(out_, {});
    for (const std::string& name : libraries_) put_text(out_, name);
    end();
}

// The lines of each source file, by stretches of code.
void CodeViewWriter::lines(std::size_t i) {
    const std::size_t m = order_[i];
    std::vector<std::pair<std::string_view, std::vector<Lines>>> files;
    std::size_t count = 0;
    for (const LineRun& run : p_.modules()[m].line_runs) {
        if (p_.is_left_out(m, run.segment) || run.lines.empty()) continue;
        auto file = std::ranges::find(files, std::string_view(run.file), [](const auto& f) { return f.first; });
        if (file == files.end()) file = files.insert(files.end(), {run.file, {}});
        Lines l{.begin = place(m, run.segment, run.lines.front().offset), .last = place(m, run.segment, run.end).offset - 1, .all = run.lines};
        for (LineRun::Line& line : l.all) line.offset = place(m, run.segment, line.offset).offset;
        // (what goes on where another stretch ends is a part of it)
        const auto before = std::ranges::find_if(file->second, [&](const Lines& o) { return joins_lines() && o.begin.segment == l.begin.segment && o.last + 1 == l.begin.offset; });
        if (before != file->second.end()) {
            before->last = l.last;
            before->all.insert(before->all.end(), l.all.begin(), l.all.end());
            continue;
        }
        file->second.push_back(std::move(l));
        ++count;
    }
    if (files.empty()) return;
    begin(Kind::Lines, number(i));
    const std::size_t top = out_.size();
    const auto here = [&] { return static_cast<std::uint32_t>(out_.size() - top); };
    const auto stretch = [&](const Lines& run) {
        put(out_, run.begin.offset, 4);
        put(out_, run.last, 4);
    };
    const auto fill = [&] {
        while (here() % 4 != 0) out_.push_back(0);
    };
    put(out_, static_cast<std::uint32_t>(files.size()), 2);
    put(out_, static_cast<std::uint32_t>(count), 2);
    const std::size_t places = out_.size();
    for (std::size_t f = 0; f < files.size(); ++f) put(out_, 0, 4);
    for (const auto& [name, runs] : files)
        for (const Lines& run : runs) stretch(run);
    for (const auto& [name, runs] : files)
        for (const Lines& run : runs) put(out_, run.begin.segment, 2);
    fill();
    for (std::size_t f = 0; f < files.size(); ++f) {
        const auto& [name, runs] = files[f];
        put_at(out_, places + 4 * f, here(), 4);
        put(out_, static_cast<std::uint32_t>(runs.size()), 2);
        put(out_, 0, 2);
        const std::size_t tables = out_.size();
        for (std::size_t r = 0; r < runs.size(); ++r) put(out_, 0, 4);
        for (const Lines& run : runs) stretch(run);
        put_text(out_, name);
        fill();
        for (std::size_t r = 0; r < runs.size(); ++r) {
            const Lines& run = runs[r];
            put_at(out_, tables + 4 * r, here(), 4);
            put(out_, run.begin.segment, 2);
            put(out_, static_cast<std::uint32_t>(run.all.size()), 2);
            for (const LineRun::Line& line : run.all) put(out_, line.offset, 4);
            for (const LineRun::Line& line : run.all) put(out_, line.number, 2);
            fill();
        }
    }
    end();
}

void CodeViewWriter::directory() {
    constexpr std::uint32_t kHead = 16, kEntry = 12;
    constexpr Kind kOrder[] = {Kind::Module, Kind::Publics, Kind::Symbols, Kind::Lines, Kind::Types, Kind::PrecompiledTypes, Kind::Libraries, Kind::Segments, Kind::SegmentNames};
    std::ranges::stable_sort(entries_, {}, [&](const Entry& e) { return std::tuple(std::ranges::find(kOrder, e.kind) - std::begin(kOrder), e.module); });
    put_at(out_, 4, static_cast<std::uint32_t>(out_.size()), 4);
    put(out_, kHead, 2);
    put(out_, kEntry, 2);
    put(out_, static_cast<std::uint32_t>(entries_.size()), 4);
    put(out_, 0, 4);
    put(out_, 0, 4);
    for (const Entry& e : entries_) {
        put(out_, static_cast<std::uint32_t>(e.kind), 2);
        put(out_, e.module, 2);
        put(out_, e.at, 4);
        put(out_, e.size, 4);
    }
    // (LINK itself does not write this end; the packing finds the information by it)
    append(out_, as_bytes(std::string_view("NB05")));
    put(out_, static_cast<std::uint32_t>(out_.size()) + 4, 4);
}

}  // namespace cb::build::linking
