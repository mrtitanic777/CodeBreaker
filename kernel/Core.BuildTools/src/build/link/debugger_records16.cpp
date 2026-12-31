#include "build/link/debugger_records16.hpp"

#include <algorithm>
#include <string_view>
#include <utility>

#include "build/link/code_view_writer.hpp"
#include "build/link/output.hpp"

namespace cb::build::linking {
namespace {

class Writer : public CodeViewWriter {
public:
    Writer(const Program& program, std::vector<std::string> libraries) : CodeViewWriter(program, with_nameless(program, std::move(libraries))), given_(given_as_objects(program)), numbers_(program.segments().size()) {
        for (std::size_t s = 0; s < numbers_.size(); ++s) in_order_.push_back(s);
        std::ranges::stable_sort(in_order_, {}, [&](std::size_t s) { return std::pair(p_.segments()[s].loaded, p_.segments()[s].offset); });
        for (std::size_t i = 0; i < in_order_.size(); ++i) numbers_[in_order_[i]] = static_cast<std::uint16_t>(i + 1);
    }

private:
    // The libraries that were given as objects, by their files: LINK counts them in front of the others, without a name.
    static std::vector<std::string> given_as_objects(const Program& program) {
        std::vector<std::string> out;
        for (std::size_t m = 0; m < program.modules().size(); ++m)
            if (const ObjectModule& module = program.modules()[m]; module.is_member && program.library_of(m) == 0 && std::ranges::find(out, module.file) == out.end()) out.push_back(module.file);
        return out;
    }
    static std::vector<std::string> with_nameless(const Program& program, std::vector<std::string> libraries) {
        libraries.insert(libraries.begin(), given_as_objects(program).size(), std::string());
        return libraries;
    }
    std::uint16_t number(const CombinedSegment& s) const { return numbers_[static_cast<std::size_t>(&s - p_.segments().data())]; }
    Place place(std::size_t module, std::size_t segment, std::uint32_t offset) const override {
        const CombinedSegment& in = p_.combined(module, segment);
        return {number(in), p_.location(module, segment, offset).offset - in.offset};
    }
    Place number_of_its_own(std::uint32_t value) const override { return {0, value}; }
    std::uint32_t from_base(std::size_t module, std::size_t segment, std::uint32_t offset) const override { return p_.location(module, segment, offset).offset; }
    std::uint16_t library_number(std::size_t module) const override {
        constexpr std::uint16_t kNone = 0x100;
        if (const std::size_t library = p_.library_of(module); library != 0) return static_cast<std::uint16_t>(given_.size() + library);
        const auto given = std::ranges::find(given_, p_.modules()[module].file);
        return given == given_.end() || !p_.modules()[module].is_member ? kNone : static_cast<std::uint16_t>(given - given_.begin() + 1);
    }
    bool joins_lines() const override { return false; }
    bool lists_numbers() const override { return true; }

    // From the last to the first. What only names functions of a DLL is none.
    std::vector<std::size_t> in_order() const override {
        std::vector<std::size_t> out;
        for (std::size_t m = p_.modules().size(); m-- > 0;)
            if (is_from_a_file(m) && (p_.modules()[m].imports.empty() || !p_.modules()[m].segments.empty())) out.push_back(m);
        return out;
    }

    // What stands apart goes before the rest, each in the order of the object. It is one stretch as long as each follows the one before it, and its data
    // are among the stretches as well.
    std::vector<std::vector<Stretch>> code() const override {
        std::vector<std::vector<Stretch>> out(p_.modules().size());
        for (std::size_t m = 0; m < out.size(); ++m) {
            const std::vector<ObjectSegment>& all = p_.modules()[m].segments;
            for (const bool is_apart : {true, false})
                for (std::size_t i = 0; i < all.size(); ++i) {
                    if (all[i].apart.has_value() != is_apart || all[i].size == 0 || p_.is_left_out(m, i) || (!is_apart && !p_.combined(m, i).is_code)) continue;
                    const Place at = place(m, i, 0);
                    const bool goes_on = is_apart && !out[m].empty() && out[m].back().begin.segment == at.segment && out[m].back().begin.offset < at.offset;
                    if (goes_on) out[m].back().size = at.offset + all[i].size - out[m].back().begin.offset;
                    else out[m].push_back({at, all[i].size, i});
                }
        }
        return out;
    }

    void segments() override {
        constexpr std::uint32_t kRead = 1, kWrite = 2, kExecute = 4, kIs32 = 8, kSelector = 0x100, kGroup = 0x1000, kNoName = 0xFFFF;
        const std::uint32_t kind = p_.is_for_dos() ? 0 : kSelector;
        struct Group {
            std::string_view name;
            std::size_t loaded = 0;
            std::uint32_t size = 0;
        };
        std::vector<Group> groups;
        for (const std::size_t i : in_order_) {
            const CombinedSegment& s = p_.segments()[i];
            if (s.group.empty()) continue;
            auto its = std::ranges::find(groups, std::string_view(s.group), &Group::name);
            if (its == groups.end()) its = groups.insert(groups.end(), {.name = s.group, .loaded = s.loaded});
            // (LINK counts the segments of a program for DOS without the gaps between them)
            its->size = p_.is_for_dos() ? its->size + s.size : s.offset + s.size;
        }
        Bytes names;
        const auto name = [&](std::string_view text) {
            const auto at = static_cast<std::uint32_t>(names.size());
            append(names, as_bytes(text));
            names.push_back(0);
            return at;
        };
        begin(Kind::Segments);
        put(out_, static_cast<std::uint32_t>(in_order_.size() + groups.size()), 2);
        put(out_, static_cast<std::uint32_t>(in_order_.size()), 2);
        const auto one = [&](std::uint32_t flags, std::uint32_t group, std::uint32_t frame, std::uint32_t called, std::uint32_t class_name, std::uint32_t offset, std::uint32_t size) {
            put(out_, flags | kind, 2);
            put(out_, 0, 2);                                            // (no overlay)
            for (const std::uint32_t word : {group, frame, called, class_name}) put(out_, word, 2);
            put(out_, offset, 4);
            put(out_, size, 4);
        };
        for (const std::size_t i : in_order_) {
            const CombinedSegment& s = p_.segments()[i];
            const auto group = std::ranges::find(groups, std::string_view(s.group), &Group::name);
            const std::uint32_t called = name(s.name), class_name = name(s.class_name);
            one((s.is_code ? kRead | kExecute : kRead | kWrite) | (s.is_32 ? kIs32 : 0), group == groups.end() ? 0 : static_cast<std::uint32_t>(in_order_.size() + static_cast<std::size_t>(group - groups.begin())), frame(s.loaded),
                called, class_name, from_frame(s), s.size);
        }
        for (const Group& g : groups) one(kGroup, 0, frame(g.loaded), name(g.name), kNoName, 0, g.size);
        end();
        begin(Kind::SegmentNames);
        append(out_, names);
        end();
    }
    // What a segment register has, or the number that the loader puts something for.
    std::uint32_t frame(std::size_t loaded) const { return p_.is_for_dos() ? p_.paragraph(loaded) : static_cast<std::uint32_t>(p_.number(loaded)); }
    std::uint32_t from_frame(const CombinedSegment& s) const {
        constexpr std::uint32_t kParagraph = 16;
        return p_.is_for_dos() ? p_.linear({s.loaded, s.offset}) - frame(s.loaded) * kParagraph : s.offset;
    }

    std::vector<std::string> given_;
    std::vector<std::size_t> in_order_;                                 // the segments, as the loaded ones have them
    std::vector<std::uint16_t> numbers_;                                // of each
};

}  // namespace

Bytes code_view_of_segments(const Program& program, std::vector<std::string> libraries) { return Writer(program, std::move(libraries)).run(); }

}  // namespace cb::build::linking
