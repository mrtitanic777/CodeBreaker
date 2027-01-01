// engine/argument_sizes.cpp -- how many bytes of arguments the functions a module calls remove (engine/argument_sizes.hpp).

#include "engine/argument_sizes.hpp"

#include <map>
#include <mutex>

#include "base/corpus.hpp"
#include "symbols/flat_thunk.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "decompile/describe.hpp"
#include "formats/ne.hpp"
#include "formats/pe.hpp"
#include "formats/pe_functions.hpp"
#include "knowledge/package.hpp"
#include "platforms/decoder.hpp"
#include "symbols/api_arguments.hpp"
#include "symbols/runtime_library.hpp"
#include "symbols/knowledge_tables.hpp"

namespace cb::engine {

namespace stdfs = std::filesystem;
namespace aa = symbols::api_arguments;

namespace {

std::string kit_lower(std::string_view s) {
    std::string r(s);
    for (char& c : r)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return r;
}

// The 32-bit modules of the corpus as the stack walk asks for them: by stem, the first of the usual extensions the corpus has.
class KitModules final : public aa::ModuleSource {
public:
    explicit KitModules(base::Corpus& corpus) : corpus_(corpus) {}

    std::shared_ptr<const aa::ExportingModule> find(std::string_view stem) override {
        const std::string key(stem);
        if (const auto it = found_.find(key); it != found_.end()) return it->second;
        std::shared_ptr<const aa::ExportingModule> module;
        for (const std::string_view ext : aa::module_extensions()) {
            const std::optional<stdfs::path> path = corpus_.retail(kit_lower(stem) + std::string(ext));
            if (!path || path->empty()) continue;
            try {
                module = std::make_shared<aa::ExportingModule>(formats::pe::Image::open(*path));
                break;
            } catch (const Error&) {
                module = nullptr;
            }
        }
        return found_[key] = module;
    }

private:
    base::Corpus& corpus_;
    std::map<std::string, std::shared_ptr<const aa::ExportingModule>> found_;
};

// Where 16-bit modules are looked for: by file name, and all there are.
class Shelf16 {
public:
    virtual ~Shelf16() = default;
    virtual std::optional<stdfs::path> file(const std::string& name) = 0;
    virtual std::vector<stdfs::path> files() = 0;
};

class CorpusShelf16 final : public Shelf16 {
public:
    explicit CorpusShelf16(base::Corpus& corpus) : corpus_(corpus) {}
    std::optional<stdfs::path> file(const std::string& name) override {
        const std::optional<stdfs::path> path = corpus_.retail(name);
        if (!path || path->empty()) return std::nullopt;
        const std::optional<base::Lane> lane = corpus_.lane(*path);
        return lane && *lane == base::Lane::Ne ? path : std::nullopt;
    }
    std::vector<stdfs::path> files() override {
        std::vector<stdfs::path> out;
        for (const base::Corpus::Executable& e : corpus_.executables())
            if (e.lane == base::Lane::Ne) out.push_back(e.path);
        return out;
    }

private:
    base::Corpus& corpus_;
};

// The modules of Windows 1 or 2 in one folder.
class FolderShelf16 final : public Shelf16 {
public:
    explicit FolderShelf16(const stdfs::path& folder) {
        std::error_code failed;
        for (const stdfs::directory_entry& e : stdfs::directory_iterator(folder, failed)) {
            const std::string ext = kit_lower(fs::to_text(e.path().extension()));
            if (ext != ".exe" && ext != ".drv" && ext != ".dll") continue;
            try {
                if (formats::ne::before_windows3(formats::ne::Module::open_file(e.path()).header())) files_.push_back(e.path());
            } catch (const Error&) {   // (not a 16-bit module)
            }
        }
        std::ranges::sort(files_);
    }
    std::optional<stdfs::path> file(const std::string& name) override {
        const auto at = std::ranges::find_if(files_, [&](const stdfs::path& f) { return kit_lower(fs::to_text(f.filename())) == name; });
        return at != files_.end() ? std::optional(*at) : std::nullopt;
    }
    std::vector<stdfs::path> files() override { return files_; }

private:
    std::vector<stdfs::path> files_;
};

// What exports of Windows 1 and 2 remove whose code does not say it in its return: the first two never come back, the next take their return address off and go on
// with words of their own below it, and the last gives its arguments back from a frame it copied them to.
std::optional<std::uint32_t> early_arguments(std::string_view module, std::uint32_t ordinal) {
    if (module == "KERNEL" && (ordinal == 1 || ordinal == 2)) return 2;   // FatalExit, ExitKernel: an exit code
    if (module == "USER") {
        switch (ordinal) {
        case 126:             // InvalidateRgn: a window, a region, whether to erase
        case 127: return 6;   // ValidateRect: a window, a far pointer
        case 128: return 4;   // ValidateRgn: a window, a region
        case 186: return 2;   // SwapMouseButton: whether to
        default: return std::nullopt;
        }
    }
    if (module == "GDI" && ordinal == 211) return 30;   // DMStrBlt: 19 words copied, 4 of them its own
    return std::nullopt;
}

// Whether the far function at `off` takes its return address off the stack before it does anything else with the stack: what its `retf` removes is then not what
// its caller pushed.
bool moves_its_return_address(const decompile::describe::Code16& code, std::int64_t off) {
    constexpr int kMost = 12;
    for (int n = 0; n < kMost; ++n) {
        const decompile::describe::Insn* const here = code.one(off);
        if (here == nullptr) return false;
        const decompile::describe::Insn& i = *here;
        if (i.mn == "pop") return true;
        if (i.mn == "jmp" && i.op_str.starts_with("0x")) {
            const std::optional<std::int64_t> to = text::parse_int<std::int64_t>(std::string_view(i.op_str).substr(2), 16);
            if (!to) return false;
            off = *to & 0xFFFF;
            continue;
        }
        if (i.mn.starts_with("push") || i.mn.starts_with("j") || i.mn.starts_with("ret") || i.mn == "call" || i.mn == "lcall" || i.mn == "enter" || i.op_str.starts_with("sp"))
            return false;
        off += static_cast<std::int64_t>(i.size);
    }
    return false;
}

// How the exports of 16-bit modules return: KERNEL is KRNL386.EXE, DISPLAY a display driver ...
class KitExports16 final : public aa::Win16Exports {
public:
    explicit KitExports16(std::unique_ptr<Shelf16> shelf) : shelf_(std::move(shelf)) {}

    // Whether the module of that name is there and made for Windows 1 or 2.
    bool before_windows3(std::string_view module) {
        const std::shared_ptr<const formats::ne::Module> ne = module_named(module);
        return ne && formats::ne::before_windows3(ne->header());
    }

    std::optional<Found> find(std::string_view module, std::uint32_t ordinal) override {
        const std::shared_ptr<const formats::ne::Module> ne = module_named(module);
        if (!ne) return std::nullopt;
        Found found;
        found.file = file_of_[std::string(module)];
        const std::vector<formats::ne::Segment> segments = ne->segments();
        std::optional<formats::ne::Entry> entry;
        for (const formats::ne::Entry& e : ne->entries())
            if (e.ordinal == ordinal && e.kind != formats::ne::Entry::Kind::Unused) entry = e;
        if (!entry || entry->segment == 0) return found;
        found.what = read_return(*ne, segments, entry->segment, entry->offset);
        // (an export that is only a far jump to the module's own code -- Windows 1.01 USER's MessageBeep, `jmp far` to its body -- removes
        // what the code it jumps to removes: read as itself, a far jump that leaves, it removed nothing, and the gate's stub of it left the
        // word its callers pushed on the stack)
        if (found.what && !found.what->far_return && !found.what->forwarded) {
            if (const auto to = far_jump_target(*ne, segments, ne->entries(), entry->segment, entry->offset))
                if (auto there = read_return(*ne, segments, to->first, to->second); there && there->far_return) found.what = there;
        }
        if (const auto published = decompile::describe::published_arguments(module, ordinal); published && found.what) found.what->forwarded = static_cast<std::uint32_t>(*published);
        if (const auto known = early_arguments(module, ordinal); known && found.what && formats::ne::before_windows3(ne->header())) found.what->forwarded = *known;
        return found;
    }

    // The number a module exports `name` under.
    std::optional<std::uint32_t> ordinal_of(std::string_view module, std::string_view name) {
        const std::shared_ptr<const formats::ne::Module> ne = module_named(module);
        if (!ne) return std::nullopt;
        const std::string wanted = text::upper(name);
        for (const std::vector<formats::ne::Name>& table : {ne->resident_names(), ne->nonresident_names()})
            for (std::size_t i = 1; i < table.size(); ++i)   // (the first is the module's own name)
                if (text::upper(table[i].name) == wanted) return table[i].ordinal;
        return std::nullopt;
    }

private:
    // Where the far jump at seg:off goes, when it is the first instruction there and a relocation names a place in this module.
    static std::optional<std::pair<std::uint8_t, std::uint16_t>> far_jump_target(const formats::ne::Module& ne,
                                                                                const std::vector<formats::ne::Segment>& segments,
                                                                                const std::vector<formats::ne::Entry>& entries,
                                                                                std::uint8_t seg, std::uint16_t off) {
        const formats::ne::Segment* segment = nullptr;
        for (const formats::ne::Segment& s : segments)
            if (s.index == seg) segment = &s;
        if (segment == nullptr || segment->is_data() || segment->file_offset == 0) return std::nullopt;
        const ByteView data = ne.data();
        const std::size_t at = static_cast<std::size_t>(segment->file_offset) + off;
        if (at >= data.size() || data[at] != 0xEA) return std::nullopt;
        for (const formats::ne::Relocation& r : ne.relocations(*segment)) {
            if (r.offset != off + 1 && r.offset != off + 3) continue;
            const auto* in = std::get_if<formats::ne::InternalRef>(&r.target);
            if (in == nullptr) return std::nullopt;
            if (in->segment != 0xFF) return std::pair{in->segment, in->entry};
            for (const formats::ne::Entry& e : entries)
                if (e.ordinal == in->entry && e.kind != formats::ne::Entry::Kind::Unused) return std::pair{e.segment, e.offset};
            return std::nullopt;
        }
        return std::nullopt;
    }

    // How the code at seg:off returns, read from the module's own bytes; nullopt for a place that is not code in the file.
    static std::optional<aa::ExportReturn> read_return(const formats::ne::Module& ne, const std::vector<formats::ne::Segment>& segments,
                                                       std::uint8_t seg, std::uint16_t off) {
        const formats::ne::Segment* segment = nullptr;
        for (const formats::ne::Segment& s : segments)
            if (s.index == seg) segment = &s;
        if (segment != nullptr && !segment->is_data() && segment->file_offset != 0) {
            const ByteView data = ne.data();
            const ByteView code = data.subspan(std::min<std::size_t>(segment->file_offset, data.size()),
                                               std::min<std::size_t>(segment->length, data.size() - std::min<std::size_t>(segment->file_offset, data.size())));
            // (a thunk that puts a word of its own under the return address and goes on: what its callers push is what the body removes less
            // what it added -- Win95 USER.471, lstrcmpi, read as its body's `retf 0Ah` gave the C two arguments too many)
            decompile::describe::NeDescription own;
            for (const formats::ne::Segment& g : segments) {
                if (g.is_data() || g.file_offset == 0) continue;
                const std::size_t from = std::min<std::size_t>(g.file_offset, data.size());
                const ByteView bytes = data.subspan(from, std::min<std::size_t>(g.length, data.size() - from));
                own.segment_bytes[g.index] = Bytes(bytes.begin(), bytes.end());
            }
            decompile::describe::relocate_far_pointers(own, ne, seg);
            const std::optional<std::int64_t> forwarded = decompile::describe::forwards(own, seg, off, decompile::describe::Distance::Far);
            // (memory past the file's bytes is zeros when loaded, and a linker leaves trailing zeros out of the file: Windows 1.01 GDI's
            // GetTextMetrics ends its segment with `retf 6` whose last byte, 00, is not in the file -- read short, it had no return)
            Bytes loaded(code.begin(), code.end());
            if (segment->min_alloc > loaded.size()) loaded.resize(std::min<std::size_t>(segment->min_alloc, 0x10000), 0);
            const decompile::describe::Code16 code16{std::move(loaded)};
            const decompile::describe::Return ret = decompile::describe::returns(code16, off);
            aa::ExportReturn r;
            if (forwarded && *forwarded >= 0) r.forwarded = static_cast<std::uint32_t>(*forwarded);
            r.far_return = ret.kind && *ret.kind == decompile::describe::Distance::Far;
            r.pop = ret.pops;
            const std::optional<std::int64_t> by_hand = decompile::describe::popped_by_hand(code16, off, decompile::describe::Distance::Far);
            if (!by_hand && !r.forwarded && formats::ne::before_windows3(ne.header()) && moves_its_return_address(code16, off)) return aa::ExportReturn{};
            // (and what it takes off by hand before its return: Windows 1.01 USER's IsWindow pops its return address, its handle into BX,
            // and pushes the return address back -- its `retf` removes nothing more, and the gate's stub left the handle on the stack)
            if (r.far_return && r.pop >= 0) r.pop += by_hand.value_or(0);
            return r;
        }
        return std::nullopt;
    }

    // (a driver exports under its interface's name, not its file's: Setup's display driver is VGA.DRV, module DISPLAY)
    std::shared_ptr<const formats::ne::Module> module_named(std::string_view name_in) {
        const std::string name(name_in);
        if (const auto it = modules_.find(name); it != modules_.end()) return it->second;
        static const std::map<std::string, std::vector<std::string>> kFiles = {
            {"KERNEL", {"krnl386.exe", "kernel.exe"}},
            {"USER", {"user.exe"}},
            {"GDI", {"gdi.exe"}},
            {"DISPLAY", {"vga.drv", "display.drv"}},
            {"MOUSE", {"msmous31.drv", "lmouse31.drv", "mouse.drv"}},
        };
        std::vector<std::string> candidates;
        if (const auto it = kFiles.find(name); it != kFiles.end()) candidates = it->second;
        for (const char* ext : {".dll", ".exe", ".drv"}) candidates.push_back(kit_lower(name) + ext);
        std::shared_ptr<const formats::ne::Module> found;
        for (const std::string& candidate : candidates) {
            const std::optional<stdfs::path> path = shelf_->file(candidate);
            if (!path) continue;
            try {
                found = std::make_shared<formats::ne::Module>(formats::ne::Module::open_file(*path));
                file_of_[name] = kit_lower(fs::to_text(path->filename()));
                break;
            } catch (const Error&) {
                found = nullptr;
            }
        }
        if (!found) {
            // (else a module of the product whose own name is the one asked for, whatever its file is called: Windows 1.01's display
            // drivers are CGA.DRV, EGAHIRES.DRV, ..., each module DISPLAY, and its USER's DISPLAY.102 -- SetCursor, `retf 4` -- was read as
            // removing nothing: the gate's run of every function that calls it unwound into the wrong return address)
            for (const auto& [path, own] : named_modules()) {
                if (own != name) continue;
                try {
                    found = std::make_shared<formats::ne::Module>(formats::ne::Module::open_file(path));
                    file_of_[name] = kit_lower(fs::to_text(path.filename()));
                    break;
                } catch (const Error&) {
                    found = nullptr;
                }
            }
        }
        return modules_[name] = found;
    }

    // Each 16-bit module of the product, by path, with the name it gives itself (capitals), read once.
    const std::vector<std::pair<stdfs::path, std::string>>& named_modules() {
        if (named_) return *named_;
        named_.emplace();
        for (const stdfs::path& path : shelf_->files()) {
            try {
                const std::vector<formats::ne::Name> names = formats::ne::Module::open_file(path).resident_names();
                if (!names.empty()) named_->emplace_back(path, text::upper(names.front().name));
            } catch (const Error&) {   // (not a module that reads: not one to find)
            }
        }
        return *named_;
    }

    std::unique_ptr<Shelf16> shelf_;
    std::map<std::string, std::shared_ptr<const formats::ne::Module>> modules_;
    std::map<std::string, std::string> file_of_;
    std::optional<std::vector<std::pair<stdfs::path, std::string>>> named_;
};

}  // namespace

// ---- the sizes ---------------------------------------------------------------------------------------------------------------

struct ArgumentSizes::Impl {
    Impl(base::Corpus& c, knowledge::Knowledge& k) : corpus(c), kb(k), modules(c), scanner(modules), exports16(std::make_unique<CorpusShelf16>(c)), or_shipped(exports16, [this](std::string_view module, std::uint32_t ordinal) {
          return shipped_bytes(module, ordinal);
      }) {}

    base::Corpus& corpus;
    knowledge::Knowledge& kb;
    std::mutex lock;   // the scanner keeps decoders and the modules what was found in them: one walk at a time
    KitModules modules;
    aa::StackScanner scanner;
    KitExports16 exports16;
    aa::Win16ExportsOrShipped or_shipped;   // (a module the corpus has not got: as ordinal_names.json has it)
    std::unique_ptr<aa::Win32Memory> memory32;
    std::unique_ptr<aa::Win16Memory> memory16;
    std::map<stdfs::path, std::unique_ptr<KitExports16>> beside;   // the modules of Windows 1 or 2 in a folder
    std::map<stdfs::path, bool> early;                             // before_windows3
    std::map<stdfs::path, std::shared_ptr<const aa::ExportingModule>> by_path;
    std::map<stdfs::path, std::vector<std::uint64_t>> stubs;

    // What ordinal_names.json says of a module's exports: `key` is "exports" ({number: name}) or "argument_bytes" ({number: bytes}).
    std::optional<knowledge::Value> shipped(std::string_view module, std::string_view key) {
        const std::optional<knowledge::Value> row = kb.known("windows", "ordinal_names", aa::stem(module));
        const knowledge::Value* table = row ? row->get(key) : nullptr;
        return table != nullptr ? std::optional(*table) : std::nullopt;
    }
    std::optional<std::uint32_t> shipped_bytes(std::string_view module, std::uint32_t ordinal) {
        const std::optional<knowledge::Value> table = shipped(module, "argument_bytes");
        const knowledge::Value* bytes = table ? table->get(std::to_string(ordinal)) : nullptr;
        return bytes != nullptr && bytes->integer() ? std::optional(static_cast<std::uint32_t>(*bytes->integer())) : std::nullopt;
    }
    // The number a module exports `name` under: the corpus's module says, else the shipped names.
    std::optional<std::uint32_t> ordinal_of(std::string_view module, std::string_view name) {
        if (const auto own = exports16.ordinal_of(module, name)) return own;
        const std::optional<knowledge::Value> table = shipped(module, "exports");
        if (!table || table->map() == nullptr) return std::nullopt;
        const std::string wanted = text::upper(name);
        for (const auto& [number, known] : *table->map())
            if (known.text() != nullptr && text::upper(*known.text()) == wanted) return text::parse_int<std::uint32_t>(number, 10);
        return std::nullopt;
    }

    aa::Win32Memory& m32() {
        if (!memory32) memory32 = symbols::win32_memory(kb, corpus.current() + ":" + kit_lower(fs::to_text(corpus.root())) + "|");   // (a product's own, as below)
        return *memory32;
    }
    aa::Win16Memory& m16() {
        if (!memory16) {
            // One table per product, and per way of reading it: USER.171 is not the same function in every Windows.
            // (and per way of finding the module that answers: "2" finds a driver by the name it gives itself, and what the first way could
            // not find -- every DISPLAY export of Windows 1.01, whose display drivers are CGA.DRV, EGAHIRES.DRV, ... -- is not kept as unknown)
            // (and "3": an export that takes its arguments off by hand or is a far jump to its body -- Windows 1.01 USER's IsWindow and
            // MessageBeep -- is read again, no longer as removing none; "4": a stub whose first move is a number under 10 -- Win95 USER.173;
            // "5": a return address popped into one 32-bit register -- Win95 USER's IsWindow; "6": SetTimer, KillTimer and DestroyIcon as published;
            // "7": a stub that jumps far to its body in another segment -- Win95 KEYBOARD.1, Inquire;
            // "8": a module that is not there has the sizes ordinal_names.json gives; "9": an export that takes its arguments off the stack and puts others on
            // it -- Win95 USER.55, EnumChildWindows; "10": VkKeyScan and MapVirtualKey as published; "11": what a program with "10" kept beside an older ordinal_names.json --
            // USER.47 as removing none -- is not taken over: a remembered size goes before the table, so a corrected table needs a new number here;
            // "12": an export of Windows 1 or 2 that moves its return address -- USER.126, InvalidateRgn)
            const std::string scope = "12:" + corpus.current() + ":" + kit_lower(fs::to_text(corpus.root()));
            memory16 = symbols::win16_memory(kb, scope);
        }
        return *memory16;
    }
};

ArgumentSizes::ArgumentSizes(base::Corpus& corpus, knowledge::Knowledge& knowledge) : impl_(std::make_unique<Impl>(corpus, knowledge)) {}
ArgumentSizes::~ArgumentSizes() = default;

std::optional<std::uint32_t> ArgumentSizes::stack_bytes(std::string_view dll, std::string_view name) {
    std::lock_guard hold(impl_->lock);
    return aa::Win32Arguments(impl_->m32(), impl_->scanner).stack_bytes(dll, name);
}

std::optional<std::int64_t> ArgumentSizes::argc(std::string_view dll, std::string_view name) {
    std::lock_guard hold(impl_->lock);
    const std::optional<std::uint32_t> n = aa::Win32Arguments(impl_->m32(), impl_->scanner).argc(dll, name);
    return n ? std::optional<std::int64_t>(*n) : std::nullopt;
}

std::optional<std::int64_t> ArgumentSizes::argc_in(const stdfs::path& folder, std::string_view dll, std::string_view name) {
    std::optional<std::uint32_t> bytes;
    for (const std::string_view ext : aa::module_extensions()) {
        const std::string wanted = kit_lower(aa::stem(dll)) + std::string(ext);
        stdfs::path file;
        std::error_code failed;
        for (const stdfs::directory_entry& e : stdfs::directory_iterator(folder, failed))
            if (kit_lower(fs::to_text(e.path().filename())) == wanted) file = e.path();
        if (file.empty()) continue;
        try {
            const formats::pe::ExportTable exports = formats::pe::Image::open(file).export_table();
            for (const formats::pe::ExportSymbol& x : exports.symbols)
                if (!x.forward && (name.starts_with('#') ? name.substr(1) == std::to_string(x.ordinal) : x.name == name)) bytes = pe_function_pop(file, x.rva);
        } catch (const FormatError&) {   // (not a 32-bit module: another may have the name)
            continue;
        }
        break;
    }
    return bytes && *bytes % 4 == 0 ? std::optional<std::int64_t>(*bytes / 4) : std::nullopt;
}

std::optional<std::uint32_t> ArgumentSizes::header_bytes(std::string_view name) {
    std::lock_guard hold(impl_->lock);
    return impl_->m32().header_bytes(name);
}

std::optional<std::uint32_t> ArgumentSizes::pe_function_pop(const stdfs::path& module, std::uint32_t rva) {
    std::lock_guard hold(impl_->lock);
    std::shared_ptr<const aa::ExportingModule>& m = impl_->by_path[module];
    if (!m) m = std::make_shared<aa::ExportingModule>(formats::pe::Image::open(module));
    try {
        return impl_->scanner.scan(*m, rva, 4);
    } catch (const NotFoundError&) {
        throw;   // (no capstone is not "no pop count")
    } catch (const Error&) {
        return std::nullopt;
    }
}

std::optional<std::uint32_t> ArgumentSizes::win16_bytes(std::string_view api) {
    std::lock_guard hold(impl_->lock);
    // (an import by name, `VERX.GETFILEVERSIONINFOSIZE`: SUWIN has five, and its C passed one argument of two)
    std::string by_number(api);
    if (const std::size_t dot = api.find('.'); dot != std::string_view::npos && dot + 1 < api.size() && api[dot + 1] != '@' && (api[dot + 1] < '0' || api[dot + 1] > '9')) {
        const std::optional<std::uint32_t> ordinal = impl_->ordinal_of(api.substr(0, dot), api.substr(dot + 1));
        if (!ordinal) return std::nullopt;
        by_number = std::format("{}.@{}", api.substr(0, dot), *ordinal);
    }
    return aa::Win16Arguments(impl_->m16(), impl_->or_shipped).of(by_number);
}

bool ArgumentSizes::before_windows3(const stdfs::path& original) {
    std::lock_guard hold(impl_->lock);
    const auto known = impl_->early.find(original);
    if (known != impl_->early.end()) return known->second;
    bool early = false;
    try {
        early = formats::ne::before_windows3(formats::ne::Module::open_file(original).header());
    } catch (const Error&) {   // (not a 16-bit module)
    }
    return impl_->early[original] = early;
}

std::optional<std::uint32_t> ArgumentSizes::win16_bytes_for(const stdfs::path& original, std::string_view api) {
    if (!before_windows3(original)) return win16_bytes(api);
    const auto name = aa::parse_api_name(api);   // (Windows 1 and 2 import by number)
    if (!name) return win16_bytes(api);
    {
        std::lock_guard hold(impl_->lock);
        if (!impl_->exports16.before_windows3(name->module)) {
            std::unique_ptr<KitExports16>& beside = impl_->beside[original.parent_path()];
            if (!beside) beside = std::make_unique<KitExports16>(std::make_unique<FolderShelf16>(original.parent_path()));
            const auto found = beside->find(name->module, name->ordinal);
            if (!found || !found->what) return std::nullopt;
            const aa::ExportReturn& r = *found->what;
            if (r.forwarded) return r.forwarded;
            return r.far_return && r.pop >= 0 ? std::optional<std::uint32_t>(static_cast<std::uint32_t>(r.pop)) : std::nullopt;
        }
    }
    return win16_bytes(api);
}

std::string ArgumentSizes::win16_table_text() {
    std::lock_guard hold(impl_->lock);
    return aa::Win16Arguments(impl_->m16(), impl_->or_shipped).table_text();
}

std::vector<std::uint64_t> ArgumentSizes::flat_thunk_stubs(const stdfs::path& module) {
    {
        std::lock_guard hold(impl_->lock);
        if (const auto it = impl_->stubs.find(module); it != impl_->stubs.end()) return it->second;
    }
    std::vector<std::uint64_t> out;
    try {
        const build::flat_thunk::Classification c = build::flat_thunk::classify(module);
        if (c.subtype == build::flat_thunk::Subtype::FlatThunk) {
            const formats::pe_functions::PeCarve carve = formats::pe_functions::PeCarve::open(module);
            std::vector<symbols::runtime_library::CodeRegion> regions;
            for (const formats::pe_functions::CodeSection& s : carve.sections()) regions.push_back({static_cast<std::uint64_t>(s.va), s.data});
            std::vector<std::uint64_t> starts;
            for (const auto& [va, function] : carve.functions()) starts.push_back(static_cast<std::uint64_t>(va));
            platforms::DecoderSet decoders;
            out = symbols::runtime_library::flat_thunk_stubs(regions, starts, decoders);
        }
    } catch (const Error&) {   // (not readable as one: not one)
        out.clear();
    }
    std::lock_guard hold(impl_->lock);
    return impl_->stubs[module] = std::move(out);
}

}  // namespace cb::engine
