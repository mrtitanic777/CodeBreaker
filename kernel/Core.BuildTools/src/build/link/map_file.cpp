#include "build/link/map_file.hpp"

#include <algorithm>
#include <format>
#include <string_view>

namespace cb::build::linking {
namespace {

class Map {
public:
    Map(const Program& program, const std::vector<Library>& libraries) : p_(program), libraries_(libraries) {}

    std::string run(const std::string& output) {
        out_ = "WinCompiler linker\nExecutable Image: " + output + "\n";
        groups();
        segments();
        names();
        missing();
        imports();
        if (!libraries_.empty()) {
            title("Libraries");
            for (const Library& l : libraries_) line(l.name());
        }
        numbers();
        return in_lines_of_dos(out_);
    }

private:
    // (on every system)
    static std::string in_lines_of_dos(std::string_view text) {
        std::string out;
        for (const char c : text) {
            if (c == '\n') out += '\r';
            out += c;
        }
        return out;
    }
    void line(std::string_view text) { (out_ += text) += '\n'; }
    void title(std::string_view text) { out_ += std::format("\n\n{}\n{}\n\n", text, std::string(text.size(), '-')); }
    std::string place(const Location& at) const {
        if (p_.plan().format == Format::RawBinary) return std::format("{:08x}", p_.linear(at));
        if (p_.is_for_dos()) return std::format("{:04x}:{:04x}", p_.paragraph(at.loaded), p_.linear(at) - p_.paragraph(at.loaded) * 16u);
        if (p_.is_flat()) return std::format("{:08x}", p_.plan().base_address() + p_.loaded()[at.loaded].address + at.offset);
        return std::format("{:04x}:{:0{}x}", p_.number(at.loaded), at.offset, p_.is_driver() ? 8 : 4);
    }

    void groups() {
        title("Groups");
        line(std::format("{:<31} {:<20} {}", "Group", "Address", "Size"));
        std::vector<std::string> done;
        for (const CombinedSegment& first : p_.segments()) {
            if (first.group.empty() || std::ranges::find(done, first.group) != done.end()) continue;
            done.push_back(first.group);
            std::uint32_t end = 0;
            for (const CombinedSegment& s : p_.segments())
                if (s.group == first.group) end = std::max(end, s.offset + s.size);
            line(std::format("{:<31} {:<20} {:08x}", first.group, place({first.loaded, first.offset}), end - first.offset));
        }
    }
    void segments() {
        title("Segments");
        line(std::format("{:<22} {:<14} {:<14} {:<15} {}", "Segment", "Class", "Group", "Address", "Size"));
        for (const CombinedSegment& s : p_.segments())
            line(std::format("{:<22} {:<14} {:<14} {:<15} {:08x}", s.name, s.class_name, s.group.empty() ? "AUTO" : s.group, place({s.loaded, s.offset}), s.size));
    }
    // Each module's names in the order of its object.
    void names() {
        title("Memory Map");
        line("* = unreferenced symbol\n+ = symbol only referenced locally\n");
        line("Address        Symbol");
        for (std::size_t m = 0; m < p_.modules().size(); ++m) {
            const ObjectModule& module = p_.modules()[m];
            std::vector<const Symbol*> mine;
            for (const PublicName& p : module.publics)
                if (const Symbol* const s = p.is_local ? nullptr : p_.symbol(p.name); s != nullptr && s->place && s->place->module == m && std::ranges::find(mine, s) == mine.end()) mine.push_back(s);
            for (const ExternalName& e : module.externals)
                if (const Symbol* const s = e.common_size ? p_.symbol(e.name) : nullptr; s != nullptr && p_.is_common(*s) && s->users.front() == m) mine.push_back(s);
            if (mine.empty()) continue;
            line(std::format("Module: {}", module.called()));
            for (const Symbol* const s : mine) {
                const char mark = s->users.empty() ? '*' : std::ranges::all_of(s->users, [&](std::size_t u) { return u == m; }) ? '+' : ' ';
                if (p_.is_flat() && s->place && s->place->segment && p_.is_left_out(m, *s->place->segment)) continue;        // (in 16 bits LINK lists it, at 0000:0000)
                const auto at = p_.location(*s);
                line(std::format("{}{}     {}", at ? place(*at) : p_.is_flat() ? std::format("{:08x}", s->place->offset) : std::format("0000:{:04x}", s->place->offset), s->is_wanted ? ' ' : mark, s->name));
            }
        }
    }
    void missing() {
        const auto all = p_.undefined();
        if (all.empty()) return;
        title("Unresolved References");
        for (const Symbol* const s : all) line(std::format("{:<31} {}", s->name, s->users.empty() ? std::string() : p_.modules()[s->users.front()].called()));
    }
    void imports() {
        std::vector<const Symbol*> all;
        for (const auto& [key, s] : p_.symbols())
            if (s.import != nullptr && (p_.is_flat() || !s.users.empty())) all.push_back(&s);
        if (all.empty()) return;
        title("Imported Symbols");
        for (const Symbol* const s : all) line(std::format("{:<35} {}", s->name, s->import->module));
    }
    void numbers() {
        title("Sizes");
        std::uint32_t memory = 0;
        for (const LoadedSegment& l : p_.loaded()) memory = p_.is_for_dos() ? std::max(memory, l.address + l.size - p_.first_address()) : memory + l.size;
        line(std::format("Stack size:  {0:0{1}x} ({0}.)", p_.stack_size(), p_.is_flat() && p_.stack_size() != 0 ? 8 : 4));
        line(std::format("Memory size:  {0:04x} ({0}.)", memory));
        if (const auto start = p_.is_flat() || p_.is_for_dos() ? p_.start() : std::nullopt) line("Entry point address: " + place(*start));
    }

    const Program& p_;
    const std::vector<Library>& libraries_;
    std::string out_;
};

}  // namespace

std::string map_file(const Program& program, const std::string& output, const std::vector<Library>& libraries) { return Map(program, libraries).run(output); }

}  // namespace cb::build::linking
