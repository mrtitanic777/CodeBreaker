// The modules of a link put together: which module has each name, and where every segment stands.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "build/link/object_module.hpp"
#include "build/link/plan.hpp"

namespace cb::build::linking {

struct Symbol {
    std::string name;
    struct Place {
        std::size_t module = 0;
        std::optional<std::size_t> segment;             // none: `offset` is a number of its own
        std::uint32_t offset = 0;
    };
    std::optional<Place> place;
    const ImportedName* import = nullptr;               // a DLL has it
    std::vector<std::size_t> users;                     // the modules that ask for it, each once
};

// Segments of one name and class out of all modules.
struct CombinedSegment {
    struct Part {
        std::size_t module = 0, segment = 0;
        std::uint32_t offset = 0;                       // in the combined segment
    };
    std::string name, class_name, group;                // `group` empty: it is in none
    std::vector<Part> parts;
    std::uint32_t alignment = 1, size = 0;
    std::uint32_t stored = 0;                           // so much of it has bytes
    bool is_code = false, is_32 = false;
    SegmentTraits traits;
    std::size_t loaded = 0;                             // the loaded segment that it is in, from 0 on
    std::uint32_t offset = 0;                           // in there
};

// What the loader knows as one segment.
struct LoadedSegment {
    std::vector<std::size_t> combined;
    std::uint32_t size = 0, stored = 0;
    bool is_code = false, is_32 = false;
    SegmentTraits traits;
};

struct Location {
    std::size_t loaded = 0;
    std::uint32_t offset = 0;
};

class Program {
public:
    using FindModule = std::function<std::optional<ObjectModule>(const std::string& symbol)>;       // in the libraries; each once
    using Say = std::function<void(int number, const std::string& text)>;                           // a warning

    Program(Plan plan, std::vector<ObjectModule> modules, const FindModule& find, Say warn);

    const Plan& plan() const { return plan_; }
    const std::vector<ObjectModule>& modules() const { return modules_; }
    const std::vector<CombinedSegment>& segments() const { return segments_; }
    const std::vector<LoadedSegment>& loaded() const { return loaded_; }
    const std::map<std::string, Symbol>& symbols() const { return symbols_; }

    const Symbol* symbol(const std::string& name) const;
    // The symbol that an external of a module is.
    const Symbol& external(std::size_t module, std::size_t index) const { return *externals_[module][index]; }

    std::optional<Location> location(const Symbol& symbol) const;                      // none: imported, not defined, or a number
    Location location(std::size_t module, std::size_t segment, std::uint32_t offset) const;
    std::uint32_t stack_size() const { return stack_size_; }
    bool has_stack() const { return has_stack_; }                                      // a module has a segment for it, or its size was said
    std::optional<std::size_t> group(const std::string& name) const;                   // its loaded segment
    // The names nothing defines, with the modules that ask for them.
    std::vector<const Symbol*> undefined() const;

private:
    std::string key(const std::string& name) const;
    void define(std::size_t module);
    void ask(std::size_t module);
    void resolve(const FindModule& find);
    void make_commons();
    void combine();
    void put_in_order();
    void load();

    Plan plan_;
    Say warn_;
    std::vector<ObjectModule> modules_;
    std::map<std::string, Symbol> symbols_;             // by key()
    std::vector<std::unique_ptr<Symbol>> local_;
    std::vector<std::vector<Symbol*>> externals_;       // by module
    std::vector<CombinedSegment> segments_;
    std::vector<std::vector<std::pair<std::size_t, std::size_t>>> placed_;      // by module and segment: the combined segment and the part
    std::vector<LoadedSegment> loaded_;
    std::uint32_t stack_size_ = 0;
    bool has_stack_ = false;
};

}  // namespace cb::build::linking
