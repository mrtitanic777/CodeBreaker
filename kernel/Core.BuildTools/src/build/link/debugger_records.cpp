#include "build/link/debugger_records.hpp"

#include <algorithm>
#include <tuple>
#include <utility>

#include "build/link/code_view_writer.hpp"
#include "build/link/output.hpp"

namespace cb::build::linking {
namespace {

std::uint32_t address_of(const Program& program, const Location& at) { return program.loaded()[at.loaded].address + at.offset; }

class Writer : public CodeViewWriter {
public:
    Writer(const Program& program, const SectionsForDebugger& sections, const std::vector<std::string>& libraries) : CodeViewWriter(program, libraries), sections_(sections) {}

private:
    Place place(std::size_t module, std::size_t segment, std::uint32_t offset) const override {
        const Location at = p_.location(module, segment, offset);
        return {sections_.numbers[at.loaded], at.offset};
    }
    // (it is in the last segment of the table, which is none)
    Place number_of_its_own(std::uint32_t value) const override { return {static_cast<std::uint16_t>(sections_.all.size() + 1), value}; }
    std::uint32_t from_base(std::size_t module, std::size_t segment, std::uint32_t offset) const override { return address_of(p_, p_.location(module, segment, offset)); }
    std::uint16_t library_number(std::size_t module) const override {
        const std::size_t library = p_.library_of(module);
        return static_cast<std::uint16_t>(library == 0 ? 0 : library + 1);
    }
    bool joins_lines() const override { return true; }
    bool lists_numbers() const override { return false; }

    // LINK numbers the modules of the objects and then those of each library, from the last to the first.
    std::vector<std::size_t> in_order() const override {
        std::vector<std::size_t> out;
        for (std::size_t m = p_.modules().size(); m-- > 0;)
            if (is_from_a_file(m)) out.push_back(m);
        std::ranges::stable_sort(out, {}, [&](std::size_t m) { return p_.library_of(m); });
        return out;
    }

    // What LINK turns into objects or makes itself: the .exp file that it makes with the import library, and the resources.
    std::vector<Made> made() const override {
        std::vector<Made> out;
        if (sections_.exports) {
            const std::string& output = p_.plan().output;
            const std::string stem = output.substr(0, std::min(output.rfind('.'), output.size()));
            out.push_back({.file = stem + ".exp", .name = stem.substr(stem.find_last_of("/\\:") + 1) + "_EXPORTS", .place = {*sections_.exports, 0}});
        }
        if (!p_.plan().resources.empty()) out.push_back({.file = p_.plan().resources, .name = {}, .place = {}});
        return out;
    }

    // The code of each module: what fills the gap up to the next module belongs to the one before it.
    std::vector<std::vector<Stretch>> code() const override {
        std::vector<std::vector<Stretch>> out(p_.modules().size());
        for (const LoadedSegment& l : p_.loaded()) {
            if (!l.is_code) continue;
            const std::uint16_t section = sections_.numbers[static_cast<std::size_t>(&l - p_.loaded().data())];
            std::vector<std::tuple<std::uint32_t, std::uint32_t, std::size_t, std::size_t>> parts;  // from, to, module, segment
            for (const std::size_t c : l.combined)
                for (const CombinedSegment::Part& part : p_.segments()[c].parts) {
                    const std::uint32_t at = p_.segments()[c].offset + part.offset;
                    parts.emplace_back(at, at + p_.modules()[part.module].segments[part.segment].size, part.module, part.segment);
                }
            std::ranges::sort(parts);
            for (std::size_t i = 0; i < parts.size();) {
                const auto [from, to, module, segment] = parts[i];
                std::uint32_t last = to;
                std::size_t first = segment;
                for (++i; i < parts.size() && std::get<2>(parts[i]) == module; ++i) {
                    last = std::get<1>(parts[i]);
                    first = std::min(first, std::get<3>(parts[i]));
                }
                if (i < parts.size()) last = std::get<0>(parts[i]);
                out[module].push_back({{section, from}, last - from, first});
            }
        }
        // (LINK has the last of an object's sections in front)
        for (std::vector<Stretch>& c : out) std::ranges::stable_sort(c, std::ranges::greater{}, &Stretch::first);
        return out;
    }

    void segments() override {
        constexpr std::uint32_t kRead = 1, kWrite = 2, kExecute = 4, kIs32 = 8, kSelector = 0x100, kAbsolute = 0x200, kNone = 0xFFFF;
        begin(Kind::Segments);
        const auto count = static_cast<std::uint32_t>(sections_.all.size()) + 1;
        put(out_, count, 2);
        put(out_, count, 2);
        const auto one = [&](std::uint32_t flags, std::uint32_t frame, std::uint32_t size) {
            put(out_, flags, 2);
            put(out_, 0, 2);
            put(out_, 0, 2);
            put(out_, frame, 2);
            put(out_, kNone, 2);
            put(out_, kNone, 2);
            put(out_, 0, 4);
            put(out_, size, 4);
        };
        std::uint32_t frame = 0;
        for (const auto& [flags, size] : sections_.all) {
            using namespace section_flags;
            one(kSelector | kIs32 | ((flags & kReadable) != 0 ? kRead : 0) | ((flags & kWritable) != 0 ? kWrite : 0) | ((flags & kExecutable) != 0 ? kExecute : 0), ++frame, size);
        }
        one(kAbsolute | kIs32, 0, 0xFFFFFFFF);
        end();
    }

    const SectionsForDebugger& sections_;
};

}  // namespace

Bytes frame_records(const Program& program) {
    constexpr std::size_t kSize = 16;
    using What = DebugPart::Place::What;
    const auto address = [&](What, std::size_t m, std::size_t segment, std::uint32_t offset) { return address_of(program, program.location(m, segment, offset)); };
    std::vector<Bytes> all;
    for (std::size_t m = 0; m < program.modules().size(); ++m)
        for (const DebugPart& part : program.modules()[m].debug_parts) {
            if (part.kind != DebugPart::Kind::Frames || !is_in_program(program, m, part)) continue;
            const Bytes bytes = finished_records(program, m, part, address, [](What, std::uint32_t value) { return value; });
            for (std::size_t at = 0; at + kSize <= bytes.size(); at += kSize) all.emplace_back(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(at + kSize));
        }
    std::ranges::stable_sort(all, {}, [](const Bytes& record) { return number_at(record, 0, 4); });
    Bytes out;
    for (const Bytes& record : all) append(out, record);
    return out;
}

Bytes code_view(const Program& program, const SectionsForDebugger& sections, const std::vector<std::string>& libraries) { return Writer(program, sections, libraries).run(); }

}  // namespace cb::build::linking
