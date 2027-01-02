// engine/lane_kit_symbols.cpp -- what the decompiler and the lanes ask of the symbol tables, the analyses and the format readers, answered
// from the corpus and the knowledge base (see lane_kit.hpp).
#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <mutex>

#include "store/knowledge_proposals.hpp"
#include "build/library_routines32.hpp"
#include "build/own_front.hpp"
#include "analyze/call_graph.hpp"
#include "analyze/classes.hpp"
#include "analyze/conventions.hpp"
#include "analyze/image.hpp"
#include "analyze/structures.hpp"
#include "symbols/flat_thunk.hpp"
#include "core/error.hpp"
#include "core/fs.hpp"
#include "core/text.hpp"
#include "decompile/describe.hpp"
#include "decompile/environment.hpp"
#include "formats/powerpc_image.hpp"
#include "naming/names.hpp"
#include "naming/workbench.hpp"
#include "symbols/demangle.hpp"
#include "symbols/ordinals.hpp"
#include "engine/lane_kit_internal.hpp"
#include "formats/detect.hpp"
#include "formats/ne.hpp"
#include "formats/omf.hpp"
#include "formats/pe_functions.hpp"
#include "platforms/decoder.hpp"
#include "naming/identify.hpp"
#include "engine/analysis/function_evidence.hpp"
#include "analyze/strings.hpp"
#include "naming/proposals.hpp"
#include "source/dos_image.hpp"
#include "source/plain_names.hpp"
#include "source/readable.hpp"
#include "toolchain/imports.hpp"
#include "toolchain/wincompiler.hpp"
#include "symbols/runtime_library.hpp"
#include "symbols/knowledge_tables.hpp"

namespace cb::engine::kit_detail {

namespace stdfs = std::filesystem;
namespace aa = symbols::api_arguments;

std::shared_ptr<base::Corpus> corpus_of(const config::Config& config) {
    return std::make_shared<base::Corpus>(config.products(), base::standard_probes());
}


// ---- what the decompiler asks ------------------------------------------------------------------------------------------------------

namespace {

// What the describer asks of the symbol tables.
class KitKnowledge final : public decompile::describe::Knowledge {
public:
    KitKnowledge(ArgumentSizes& sizes, knowledge::Knowledge& kb, base::Corpus& corpus, toolchain::ImportMaps& imports, KitEnvironment& env,
                 symbols::prototypes::HeaderFolders folders)
        : sizes_(sizes), kb_(kb), corpus_(corpus), imports_(imports), env_(env), folders_(std::move(folders)) {}

    std::optional<std::int64_t> win16_argument_bytes(std::string_view api) override { return widen(sizes_.win16_bytes(api)); }
    std::optional<std::int64_t> win32_argument_bytes(std::string_view module_stem, std::string_view api) override {
        return widen(sizes_.stack_bytes(module_stem, api));
    }
    std::optional<std::int64_t> declared_argument_bytes(std::string_view name) override { return widen(sizes_.header_bytes(name)); }
    std::optional<decompile::describe::Declared> declared(std::string_view name) override { return decompile::describe::declared_of(symbols::prototype(kb_, "win64", name)); }
    std::optional<std::string> constant16(std::string_view function, std::size_t index, std::size_t count, std::int64_t value) override {
        // (the families of the readable pass are by the Win32 prototype's parameter names: the one at the same place, where it has as many)
        const source::readable::Sdk& s = sdk();
        const symbols::prototypes::Prototype* p = s.prototype(function);
        if (p == nullptr || p->parameters.size() != count || index >= count) return std::nullopt;
        return s.constant(function, p->parameters[index].name, value);
    }
    std::optional<std::uint32_t> constant_value(std::string_view name) override { return sdk().value(name); }
    std::optional<std::string> result_constant16(std::string_view function, std::int64_t value) override {
        // the headers that name their functions' results: lzexpand.h's errors (negative)
        static const std::map<std::string, std::string, std::less<>> kResults = {{"lzexpand.h", "LZERROR_"}};
        if (value >= 0) return std::nullopt;
        const symbols::prototypes::Prototype* p = symbols::prototype(kb_, "win16", function);
        if (p == nullptr) p = symbols::prototype(kb_, "win16", symbols::spelling(kb_, function));
        if (p == nullptr) return std::nullopt;
        const auto prefix = kResults.find(text::lower(p->header));
        if (prefix == kResults.end()) return std::nullopt;
        const auto wanted = static_cast<std::uint32_t>(static_cast<std::int32_t>(value));
        for (const source::readable::Define& d : sdk().defines())
            if (d.name.starts_with(prefix->second) && d.value == wanted) return d.name;
        return std::nullopt;
    }
    std::optional<decompile::describe::Declared> declared16(std::string_view name) override {
        const symbols::prototypes::Prototype* p = symbols::prototype(kb_, "win16", name);
        return p != nullptr && p->convention == "stdcall" ? decompile::describe::declared_of(p) : std::nullopt;
    }
    std::string export_returns16(std::string_view name) override {
        const symbols::prototypes::Prototype* p = symbols::prototype(kb_, "win16", name);
        if (p == nullptr) p = symbols::prototype(kb_, "win16", symbols::spelling(kb_, name));
        const std::optional<decompile::describe::Declared> declared = p != nullptr ? decompile::describe::declared_of(p) : std::nullopt;
        return declared ? declared->returns : std::string();
    }
    std::optional<std::string> import_name(std::string_view module, std::uint32_t ordinal) override {
        // the export's name as the module's own tables give it (ordinal_names.json: {module: {from, names: {ordinal: name}}})
        const std::string stem = aa::stem(module);
        const std::optional<knowledge::Value> row = kb_.known("windows", "ordinal_names", stem);
        if (!row) return std::nullopt;
        const knowledge::Value* names = row->get("names");
        if (names == nullptr) return std::nullopt;
        const knowledge::Value* name = names->get(std::to_string(ordinal));
        if (name == nullptr || name->text() == nullptr) return std::nullopt;
        const std::string spelled = symbols::spelling(kb_, *name->text());
        return is_identifier(spelled) ? std::optional<std::string>(spelled) : std::nullopt;
    }
    std::optional<std::string> export_name(std::string_view module, std::uint32_t ordinal) override {
        // (the corpus's copy of the exporting module first: KERNEL's names are in KRNL386.EXE, not in a shipped table)
        std::lock_guard hold(ordinals_lock_);
        if (!ordinals_) {
            modules_ = std::make_shared<decompile::environment::CorpusModules>(corpus_);
            knowledge::Knowledge& base = kb_;
            ordinals_ = std::make_unique<symbols::ordinals::Ordinals>(*modules_, decompile::environment::shipped_tables(base),
                                                                      [&base](std::string_view name) { return symbols::spelling(base, name); });
        }
        return ordinals_->identifier(module, ordinal);
    }
    std::string driver_service_label(std::uint32_t device, std::uint32_t service) override {
        return decompile::describe::Knowledge::driver_service_label(device, service);
    }
    std::set<std::string> imported_names(const stdfs::path& module) override {
        std::set<std::string> out;
        for (const auto& [name, dll] : *imports_.of(module)) out.insert(name);
        return out;
    }
    Conventions conventions(const stdfs::path& module) override {
        // (one module's are asked for several times in a row -- its description, its headings, its calls -- and each is the whole program decoded)
        const std::string key = std::format("{}|{}|{}", fs::to_text(module), stdfs::file_size(module), fs::last_write_time(module).time_since_epoch().count());
        const std::lock_guard hold(conventions_lock_);
        if (conventions_key_ != key) {
            conventions_ = conventions_read(module);
            conventions_key_ = key;
        }
        return conventions_;
    }
    Conventions conventions_read(const stdfs::path& module) {
        const formats::pe::Image pe = formats::pe::Image::open(module);
        analyze::Image image = analyze::image::load_pe(pe, decompile::environment::function_starts(pe));
        const analyze::call_graph::Graph graph = analyze::call_graph::build(image);
        const analyze::conventions::Facts facts = analyze::conventions::functions(image, graph);
        return decompile::environment::conventions_of(image, facts, *this);
    }
    std::optional<std::int64_t> pe_function_pop(const stdfs::path& module, std::uint32_t rva) override {
        return widen(sizes_.pe_function_pop(module, rva));
    }
    std::map<core16::Va, std::string> class_method_names(const stdfs::path& module) override { return env_.method_names(module); }
    std::map<core16::Va, std::string> recovered_names(const stdfs::path& module) override {
        std::map<core16::Va, std::string> out;
        for (const auto& [va, name] : env_.recovered_names(module)) out.emplace(static_cast<core16::Va>(va), name);
        return out;
    }

    // The SDK's constants, prototypes and structures, read when first asked for.
    const source::readable::Sdk& sdk() {
        std::lock_guard hold(sdk_lock_);
        if (!sdk_) sdk_ = std::make_unique<source::readable::Sdk>(source::readable::Sdk::read(folders_, symbols::prototypes_of(kb_)));
        return *sdk_;
    }

private:
    symbols::prototypes::HeaderFolders folders_;
    std::mutex conventions_lock_;
    std::string conventions_key_;   // the module conventions_ is of
    Conventions conventions_;
    std::mutex sdk_lock_;
    std::unique_ptr<source::readable::Sdk> sdk_;
    std::mutex ordinals_lock_;
    std::shared_ptr<decompile::environment::CorpusModules> modules_;
    std::unique_ptr<symbols::ordinals::Ordinals> ordinals_;
    static std::optional<std::int64_t> widen(const std::optional<std::uint32_t>& v) { return v ? std::optional<std::int64_t>(*v) : std::nullopt; }
    static bool is_identifier(std::string_view s) {
        if (s.empty() || (s[0] >= '0' && s[0] <= '9')) return false;
        return std::all_of(s.begin(), s.end(), [](char c) { return c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); });
    }

    ArgumentSizes& sizes_;
    knowledge::Knowledge& kb_;
    base::Corpus& corpus_;
    toolchain::ImportMaps& imports_;
    KitEnvironment& env_;
};

}  // namespace

struct KitEnvironment::Impl {
    Impl(const config::Config& c, base::Corpus& k, knowledge::Knowledge& kn, ArgumentSizes& s)
        : config(c), corpus(k), kb(kn), sizes(s), imports([](const stdfs::path& module) {
              std::vector<toolchain::ImportedName> out;
              for (const formats::pe::Import& i : formats::pe::Image::open(module).imports()) out.push_back({i.dll, i.name});
              return out;
          }) {}

    const config::Config& config;
    base::Corpus& corpus;
    knowledge::Knowledge& kb;
    ArgumentSizes& sizes;
    toolchain::ImportMaps imports;
    std::unique_ptr<KitKnowledge> describing;
    std::mutex lock;
    std::optional<translate::native_l2::Library> library;
    // The runtime library's functions of the 32-bit module last asked for: one decompilation asks five times. Good while the file is as it was.
    struct Identified32 {
        stdfs::path module;
        std::uintmax_t size = 0;
        stdfs::file_time_type changed;
        std::map<std::string, std::pair<std::string, std::string>> functions;
    };
    std::optional<Identified32> identified;
    // The names of the methods in the virtual tables of the 32-bit module last asked for, and the structures its functions use: both are read of the same
    // analysis of the whole program, made once.
    struct Analysed32 {
        std::string of;   // the module, its size and time
        std::map<core16::Va, std::string> methods;
        std::optional<std::vector<decompile::struct_text::Structure>> structures;
    };
    std::mutex analysed_lock;
    std::optional<Analysed32> analysed;
    Analysed32& analysed32(const stdfs::path& module);
    std::map<stdfs::path, std::unordered_map<std::string, toolchain::NumberedImport>> numbered;   // by module: what the description said

    // PowerPC images read (the last few: the facts, the functions and the names are asked in turn for one), and what names their functions.
    std::mutex ppc_lock;
    std::map<stdfs::path, std::shared_ptr<const formats::powerpc_image::Image>> ppc_images;
    std::shared_ptr<decompile::environment::CorpusModules> ppc_modules;
    std::unique_ptr<symbols::ordinals::Ordinals> ppc_ordinals;
    std::unique_ptr<naming::names::Namer> ppc_namer;

    std::shared_ptr<const formats::powerpc_image::Image> ppc_image(const stdfs::path& module) {
        std::lock_guard hold(ppc_lock);
        auto& slot = ppc_images[module];
        if (!slot) {
            if (ppc_images.size() > 4) {
                for (auto it = ppc_images.begin(); it != ppc_images.end();) it = (it->first != module) ? ppc_images.erase(it) : std::next(it);
            }
            slot = std::make_shared<const formats::powerpc_image::Image>(formats::powerpc_image::Image::read(module));
        }
        return slot;
    }

    // The namer, made when first asked (naming a PowerPC image's functions needs no ordinal table, but the namer holds one).
    naming::names::Namer& namer() {
        std::lock_guard hold(ppc_lock);
        if (!ppc_namer) {
            ppc_modules = std::make_shared<decompile::environment::CorpusModules>(corpus);
            knowledge::Knowledge& base = kb;
            ppc_ordinals = std::make_unique<symbols::ordinals::Ordinals>(*ppc_modules, decompile::environment::shipped_tables(base),
                                                                         [&base](std::string_view name) { return symbols::spelling(base, name); });
            naming::names::Namer::Services services{corpus, *ppc_ordinals, nullptr};
            services.powerpc = [this](const stdfs::path& module) -> std::optional<symbols::names::PowerPcNames> {
                const std::shared_ptr<const formats::powerpc_image::Image> image = ppc_image(module);   // (ppc_lock is not held when the namer asks)
                symbols::names::PowerPcNames out;
                if (image->entry() != 0) out.entry = image->entry();
                out.functions.assign(image->functions().begin(), image->functions().end());
                for (const formats::powerpc_image::VirtualMethod& m : formats::powerpc_image::virtual_methods(*image))
                    out.methods.push_back({m.address, m.class_name, m.slot});
                return out;
            };
            ppc_namer = std::make_unique<naming::names::Namer>(std::move(services));
        }
        return *ppc_namer;
    }
};

KitEnvironment::KitEnvironment(const config::Config& config, base::Corpus& corpus, knowledge::Knowledge& kb, ArgumentSizes& sizes)
    : impl_(std::make_unique<Impl>(config, corpus, kb, sizes)) {}
KitEnvironment::~KitEnvironment() = default;

decompile::describe::Knowledge& KitEnvironment::knowledge() {
    std::lock_guard hold(impl_->lock);
    if (!impl_->describing)
        impl_->describing = std::make_unique<KitKnowledge>(
            impl_->sizes, impl_->kb, impl_->corpus, impl_->imports, *this,
            symbols::prototypes::HeaderFolders::standard(impl_->corpus.reference(), impl_->config.checkout_root()));
    return *impl_->describing;
}

const translate::native_l2::Library& KitEnvironment::library() {
    std::lock_guard hold(impl_->lock);
    if (!impl_->library) impl_->library = translate::native_l2::Library::builtin();
    return *impl_->library;
}

std::map<std::string, std::string> KitEnvironment::import_dlls(const stdfs::path& module) {
    std::map<std::string, std::string> out;
    for (const auto& [name, dll] : *impl_->imports.of(module)) out[name] = dll;
    return out;
}

std::optional<std::uint32_t> KitEnvironment::argument_bytes(std::string_view dll, std::string_view name) { return impl_->sizes.stack_bytes(dll, name); }

namespace {

std::optional<std::vector<decompile::struct_text::Structure>> structures_of(analyze::Image& image, const analyze::call_graph::Graph& graph,
                                                                            const analyze::ConventionFacts& conventions) {
    namespace st = decompile::struct_text;
    try {   // (the analysis may throw: the plan is then empty)
        std::vector<st::Structure> out;
        for (const analyze::structures::Structure& s : analyze::structures::recover(image, graph, conventions)) {
            st::Structure t;
            t.name = s.name;
            for (const analyze::structures::Root& r : s.roots) {
                if (r.kind == analyze::structures::Root::Kind::Arg) t.roots.push_back({st::RootKind::Arg, static_cast<std::uint64_t>(r.at), r.index});
                else if (r.kind == analyze::structures::Root::Kind::This) t.roots.push_back({st::RootKind::This, static_cast<std::uint64_t>(r.at), std::nullopt});
            }
            out.push_back(std::move(t));
        }
        return out;
    } catch (const Error&) {
        return std::nullopt;
    }
}

}  // namespace

KitEnvironment::Impl::Analysed32& KitEnvironment::Impl::analysed32(const stdfs::path& module) {
    const std::string of = std::format("{}|{}|{}", fs::to_text(module), stdfs::file_size(module), fs::last_write_time(module).time_since_epoch().count());
    if (analysed && analysed->of == of) return *analysed;
    analysed.emplace().of = of;
    try {
        analyze::Image image = analyze::image::load_pe(formats::pe::Image::open(module));
        const analyze::call_graph::Graph graph = analyze::call_graph::build(image);
        const analyze::ConventionFacts conventions = analyze::conventions::summary(analyze::conventions::functions(image, graph));
        analysed->structures = structures_of(image, graph, conventions);
        analysed->methods = analyze::classes::module_method_names(image, graph, conventions);
    } catch (const std::exception&) {   // isolation boundary: a module whose analysis fails has no such names and no structures
    }
    return *analysed;
}

std::map<core16::Va, std::string> KitEnvironment::method_names(const stdfs::path& module) {
    const std::lock_guard hold(impl_->analysed_lock);
    return impl_->analysed32(module).methods;
}

std::optional<std::vector<decompile::struct_text::Structure>> KitEnvironment::recover_structures(const stdfs::path& module) {
    const std::lock_guard hold(impl_->analysed_lock);
    return impl_->analysed32(module).structures;
}

decompile::describe::PowerPcFacts KitEnvironment::powerpc_facts(const stdfs::path& module) {
    const std::shared_ptr<const formats::powerpc_image::Image> image = impl_->ppc_image(module);
    decompile::describe::PowerPcFacts out;
    for (const formats::powerpc_image::Span& s : image->spans()) out.spans.push_back({s.va, s.file_offset, s.size});
    out.imports.insert(image->imports().begin(), image->imports().end());
    out.inlined.insert(image->inlined().begin(), image->inlined().end());
    // what run-time type information and the entry point name for certain
    for (const auto& [address, named] : impl_->namer().powerpc_names(module)) out.names[static_cast<decompile::decompiler::Va>(address)] = named.name;
    return out;
}

std::vector<decompile::decompiler::Va> KitEnvironment::powerpc_functions(const stdfs::path& module) {
    const std::shared_ptr<const formats::powerpc_image::Image> image = impl_->ppc_image(module);
    return std::vector<decompile::decompiler::Va>(image->functions().begin(), image->functions().end());
}

// what the builders ask of a module that was decompiled: the imports it has by number
void KitEnvironment::described(const stdfs::path& module, const decompile::describe::PeDescription& d) {
    std::unordered_map<std::string, toolchain::NumberedImport> numbered;
    for (const auto& [name, imp] : d.by_number) {
        toolchain::NumberedImport n;
        n.dll = imp.module;
        n.number = static_cast<std::uint32_t>(imp.number);
        if (imp.pop && *imp.pop >= 0) n.argument_bytes = static_cast<std::uint32_t>(*imp.pop);
        numbered[name] = std::move(n);
    }
    std::lock_guard hold(impl_->lock);
    impl_->numbered[module] = std::move(numbered);
}

// The settings, the data folder and the corpus (each file by its size and time), the headers, and the names given to the module.
std::optional<std::string> KitEnvironment::answers_from(const stdfs::path& module) {
    std::vector<std::string> parts;
    for (const std::string& key : impl_->config.keys()) parts.push_back(key + "=" + impl_->config.text(key));
    parts.push_back(base::cache::folder_id(impl_->config.checkout_root() / "config"));
    try {
        const stdfs::path root = impl_->corpus.root();
        parts.push_back(fs::to_text(root) + "=" + base::cache::folder_id(root));
    } catch (const Error&) {   // (no corpus: nothing is asked of one)
        parts.emplace_back("no corpus");
    }
    const knowledge::HeaderFolders& headers = impl_->kb.header_folders();
    parts.push_back(symbols::prototypes::stamp(headers));
    parts.push_back(symbols::prototypes::stamp64(headers));
    for (const auto& [address, name] : program_names(module)) parts.push_back(std::to_string(address) + "=" + name);
    try {
        naming::Workbench bench(symbols::Environment{&impl_->corpus, &impl_->config});
        for (const stdfs::path& file : bench.namer().symbol_files(module)) parts.push_back(fs::to_text(file) + "=" + base::cache::tool_id(file));
    } catch (const Error&) {   // (no reference folder: no symbol files)
        parts.emplace_back("no symbol files");
    }
    return base::cache::key({parts});
}

std::string KitEnvironment::digest(const knowledge::Read& read) { return impl_->kb.store().digest(read); }

// The functions of a real-mode program that came with its compiler, by signature. The 16-bit table is shared with the Windows 3 modules': a library's
// bytes are the same wherever the function was linked, and the rows name the library each came from.
std::map<decompile::decompiler::Va, decompile::decompiler::LibraryFunction> KitEnvironment::dos_library(
    const formats::dos::Program& program, std::span<const decompile::decompiler::Va> starts) {
    symbols::runtime_library::DosImage image{program.image, {}, static_cast<std::uint32_t>(program.base), {}};
    for (const formats::dos::Entry& e : program.entries)
        if (e.address >= program.base) image.entries.push_back(static_cast<std::uint32_t>(e.address - program.base));
    const auto base = static_cast<decompile::decompiler::Va>(program.base);
    for (const decompile::decompiler::Va va : starts)
        if (va >= base && va - base < static_cast<decompile::decompiler::Va>(program.image.size())) image.function_starts.push_back(static_cast<std::uint32_t>(va - base));
    std::sort(image.function_starts.begin(), image.function_starts.end());
    std::map<decompile::decompiler::Va, decompile::decompiler::LibraryFunction> out;
    std::lock_guard hold(impl_->lock);
    for (const auto& [offset, found] : symbols::runtime_library::identify_dos(symbols::signature_table(impl_->kb, "win16"), image)) out[base + offset] = {found.name, found.library, found.bytes};
    return out;
}

// The names accepted for a program's functions (names MODULE --suggest ... --accept): proposals the knowledge base keeps under the
// program's hash, by the namer's key (a real-mode program's: its function's linear address in hex).
// A PC's ROM has those its own code is recognised by besides (source/rom_notes.hpp), as in its assembly.
std::map<decompile::decompiler::Va, std::string> KitEnvironment::program_names(const stdfs::path& module) {
    std::map<decompile::decompiler::Va, std::string> out;
    Bytes head(0x200);
    std::ifstream file(module, std::ios::binary);
    file.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
    head.resize(static_cast<std::size_t>(std::max<std::streamsize>(file.gcount(), 0)));
    if (formats::dos::fixed_segment(head)) {
        const formats::dos::Program program = formats::dos::read_program(fs::read_file(module), fs::to_text(module.filename()));
        platforms::DecoderSet decoders;
        for (const auto& [address, name] : source::dos_image::DosImage(program, fs::to_text(module.filename()), symbols::dos_interrupts::ServiceTable::standard(),
                                                                      decoders.get(platforms::Arch::X86, 16, true)).rom_routines())
            out[address] = name;
    }
    const std::optional<std::string> sha = impl_->corpus.sha(module);
    if (!sha) return out;
    store::KnowledgeProposals proposals(impl_->kb.store());
    for (const store::Proposal& p : proposals.of_module(*sha)) {
        if (p.state != store::ProposalState::Accepted || p.key.find(':') != std::string::npos) continue;
        if (const auto va = text::parse_int<decompile::decompiler::Va>(p.key, 16)) out[*va] = p.name;
    }
    return out;
}

std::function<std::vector<std::string>(ByteView)> KitEnvironment::import_lines(const stdfs::path& module, const std::vector<std::string>& used) {
    const std::shared_ptr<const toolchain::ImportMap> map = impl_->imports.of(module);
    std::unordered_map<std::string, toolchain::NumberedImport> numbered;
    {
        std::lock_guard hold(impl_->lock);
        if (const auto it = impl_->numbered.find(module); it != impl_->numbered.end()) numbered = it->second;
    }
    std::vector<std::string> named = used;
    std::vector<std::string> all;
    for (const auto& [name, dll] : *map) all.push_back(name);
    std::ranges::move(build::imported_routines32(all), std::back_inserter(named));
    return [this, map, numbered = std::move(numbered), used = std::move(named), module](ByteView object) {
        const std::vector<std::string> externs = formats::omf::externs(object);
        const std::string text = toolchain::import_lines(externs, used, *map, impl_->imports, &numbered);
        std::vector<std::string> lines;
        for (const std::string_view line : text::lines(text::trim(text))) lines.emplace_back(line);
        return lines;
    };
}

// {function key: {name, library}} of the functions of a 32-bit module that belong to a runtime library: by signature, the thunk compiler's stubs, and for a
// module that is itself a runtime library its exports. A 16-bit module's are found among the functions its describer finds, keyed as the 16-bit lane keys them.
std::set<decompile::decompiler::Va> KitEnvironment::runtime_functions(const stdfs::path& module) {
    std::set<decompile::decompiler::Va> out;
    for (const auto& [address, what] : identify(module))
        if (address.find(':') == std::string::npos) out.insert(static_cast<decompile::decompiler::Va>(std::stoul(address, nullptr, 16)));
    return out;
}

std::map<decompile::decompiler::Va, decompile::decompiler::LibraryFunction> KitEnvironment::pe_library(const stdfs::path& module) {
    std::map<decompile::decompiler::Va, decompile::decompiler::LibraryFunction> out;
    try {
        const formats::pe::Image image = formats::pe::Image::open(module);
        if (image.header().machine == formats::pe::kMachineI386) {   // (a 32-bit module: the carve's functions, by signature)
            for (const auto& [key, found] : identify(module))
                if (const auto va = text::parse_int<std::uint64_t>(key, 16)) out[static_cast<decompile::decompiler::Va>(*va)] = {found.first, found.second, 0};
            return out;
        }
        if (image.header().machine != formats::pe::kMachineX64) return out;
        std::lock_guard hold(impl_->lock);
        for (const auto& [va, found] : naming::identify::identify_x64(image, aa::stem(fs::to_text(module.filename())), symbols::signature_table(impl_->kb, "win64")))
            out[static_cast<decompile::decompiler::Va>(va)] = {found.name, found.library, found.bytes};
    } catch (const Error&) {   // (a module that does not read as a PE has nothing identified)
        out.clear();
    }
    return out;
}

std::map<decompile::decompiler::Va, std::string> KitEnvironment::recovered_names(const stdfs::path& module) {
    std::map<decompile::decompiler::Va, std::string> out;
    try {
        naming::Workbench bench(symbols::Environment{&impl_->corpus, &impl_->config});
        for (const symbols::names::FunctionName& f : bench.namer().of_module(module).functions) {
            if (f.source == "(none)" || f.source == "export" || f.source.starts_with("runtime library") || f.name.starts_with("sub_")) continue;
            std::string name = f.name;
            if (name.starts_with("?")) {
                const std::optional<std::string> qualified = symbols::demangle::short_name(name);
                if (!qualified) continue;   // (a decorated name that does not read is no name)
                name = *qualified;
            }
            out.emplace(static_cast<decompile::decompiler::Va>(f.address), std::move(name));
        }
    } catch (const Error&) {   // (a module the namer cannot read keeps its default names)
        out.clear();
    }
    return out;
}

std::vector<std::pair<std::string, std::vector<std::pair<decompile::decompiler::Va, std::uint32_t>>>> KitEnvironment::linked_objects(const stdfs::path& module) {
    std::vector<std::pair<std::string, std::vector<std::pair<decompile::decompiler::Va, std::uint32_t>>>> out;
    try {
        naming::Workbench bench(symbols::Environment{&impl_->corpus, &impl_->config});
        for (const naming::names::LinkedObject& object : bench.namer().linked_objects(module)) {
            auto& spans = out.emplace_back(object.name, std::vector<std::pair<decompile::decompiler::Va, std::uint32_t>>{}).second;
            for (const auto& [at, size] : object.spans) spans.emplace_back(static_cast<decompile::decompiler::Va>(at), size);
        }
    } catch (const Error&) {   // (a module the namer cannot read)
        out.clear();
    }
    return out;
}

std::vector<std::pair<std::string, std::vector<std::pair<decompile::decompiler::Va, std::uint32_t>>>> KitEnvironment::assembly_files(const stdfs::path& module) {
    std::vector<std::pair<std::string, std::vector<std::pair<decompile::decompiler::Va, std::uint32_t>>>> out;
    try {
        naming::Workbench bench(symbols::Environment{&impl_->corpus, &impl_->config});
        for (const naming::names::LinkedObject& file : bench.namer().assembly_files(module).files) {
            auto& spans = out.emplace_back(file.name, std::vector<std::pair<decompile::decompiler::Va, std::uint32_t>>{}).second;
            for (const auto& [at, size] : file.spans) spans.emplace_back(static_cast<decompile::decompiler::Va>(at), size);
        }
    } catch (const Error&) {   // (a module the namer cannot read)
        out.clear();
    }
    return out;
}

// A 32-bit program's C as a person reads it (source/plain_names): what its symbol files, its strings and the naming rules say of it, written in.
void KitEnvironment::finish(const stdfs::path& module, const Finished& source) {
    (void)knowledge();   // (it holds the SDK)
    const formats::pe::Image pe = formats::pe::Image::open(module);
    analyze::Image image = analyze::image::load_pe(pe, decompile::environment::function_starts(pe));
    source::plain_names::Evidence evidence;
    evidence.sdk = &impl_->describing->sdk();
    evidence.image = &pe;
    evidence.string_at = [&image](std::uint32_t address) -> std::optional<source::plain_names::Text> {
        const auto found = analyze::strings::string_at(image, static_cast<analyze::Va>(address));
        if (!found) return std::nullopt;
        return source::plain_names::Text{found->text, found->encoding == analyze::strings::Encoding::Wide};
    };
    evidence.is_code = [&image, looked = false](std::uint32_t address) mutable {
        if (!looked) image.discover();   // (the functions only a table or a pointer leads to)
        looked = true;
        return image.is_function(address) || image.covering(address) != nullptr;
    };
    try {
        naming::Workbench bench(symbols::Environment{&impl_->corpus, &impl_->config});
        for (const auto& [address, name] : bench.namer().debug_names(module)) evidence.symbols.emplace(static_cast<std::uint32_t>(address), name.name);
    } catch (const Error&) {   // (no symbol file that reads)
    }
    if (std::ranges::any_of(source.order, [](const std::string& name) { return source::plain_names::is_placeholder(name); })) {
        try {
            analysis::report::Environment asked;
            asked.state = impl_->config.state();
            asked.knowledge = &knowledge();
            for (const symbols::FunctionEvidence& e : analysis::function_evidence::of_module(module, asked))
                if (const std::optional<store::Proposal> p = naming::proposals::by_rules(e))
                    evidence.suggested.emplace(static_cast<std::uint32_t>(e.address), source::plain_names::Suggested{p->name, p->evidence});
        } catch (const Error&) {   // (a module the analyses cannot read: the names come from its C alone)
        }
    }
    source::plain_names::Program program{std::move(source.texts), std::move(source.order), std::move(source.header), std::move(source.places)};
    source::plain_names::Made made = source::plain_names::write(program, evidence);
    source.data = std::move(made.data_file);
    for (source::plain_names::Variable& v : made.defined)
        source.variables.push_back({static_cast<decompile::decompiler::Va>(v.address), v.size, std::move(v.name), std::move(v.definition)});
    source.texts = std::move(program.texts);
    source.order = std::move(program.order);
    source.header = std::move(program.header);
    source.places = std::move(program.places);
}

std::map<std::string, std::pair<std::string, std::string>> KitEnvironment::identify(const stdfs::path& module) {
    std::map<std::string, std::pair<std::string, std::string>> out;
    const std::optional<base::Lane> lane = impl_->corpus.lane(module);
    if (lane && *lane == base::Lane::Ne) {   // a 16-bit module: the functions the describer finds, by their leading bytes (keys "seg:off", the 16-bit lane's)
        try {
            const formats::ne::Module ne = formats::ne::Module::open_file(module);
            const Bytes file(ne.data().begin(), ne.data().end());
            symbols::runtime_library::Ne16Module m;
            m.module_name = ne.module_name();
            for (const formats::ne::Segment& s : ne.segments()) {
                symbols::runtime_library::Ne16Segment seg;
                seg.index = s.index;
                seg.code = !s.is_data();
                if (s.file_offset != 0 && s.file_offset <= file.size()) seg.bytes = ByteView(file).subspan(s.file_offset, std::min<std::uint64_t>(s.length, file.size() - s.file_offset));
                m.segments.push_back(seg);
            }
            for (const auto& [at, distance] : decompile::describe::find_functions(ne)) {
                (void)distance;
                m.function_starts.push_back({static_cast<std::uint16_t>(at.seg), static_cast<std::uint16_t>(at.off)});
            }
            std::ranges::sort(m.function_starts);
            for (const formats::ne::Entry& e : ne.entries()) {
                if (e.kind == formats::ne::Entry::Kind::Unused) continue;
                m.entries.push_back({static_cast<std::uint16_t>(e.ordinal), e.segment, e.offset});
            }
            std::lock_guard hold(impl_->lock);
            for (const auto& [at, found] : symbols::runtime_library::identify_ne(symbols::signature_table(impl_->kb, "win16"), m)) out[std::format("{}:{:04x}", at.segment, at.offset)] = {found.name, found.library};
        } catch (const Error&) {   // (a module that does not read as an NE has nothing identified)
            out.clear();
        }
        return out;
    }
    if (!lane || *lane != base::Lane::Pe) return out;
    try {
        if (formats::pe::Image::open(module).header().machine == formats::pe::kMachineX64) {   // (x64: the functions .pdata states)
            for (const auto& [va, f] : pe_library(module)) out[std::format("{:x}", va)] = {f.name, f.library};
            return out;
        }
        const std::uintmax_t size = stdfs::file_size(module);
        const stdfs::file_time_type changed = fs::last_write_time(module);
        {
            std::lock_guard hold(impl_->lock);
            if (const auto& last = impl_->identified; last && last->module == module && last->size == size && last->changed == changed) return last->functions;
        }
        const formats::pe_functions::PeCarve carve = formats::pe_functions::PeCarve::open(module);
        symbols::runtime_library::Pe32Module m;
        m.stem = aa::stem(fs::to_text(module.filename()));
        m.image_base = static_cast<std::uint64_t>(carve.image_base());
        for (const formats::pe_functions::CodeSection& s : carve.sections()) m.code.push_back({static_cast<std::uint64_t>(s.va), s.data});
        for (const auto& [va, function] : carve.functions()) m.function_starts.push_back(static_cast<std::uint64_t>(va));
        for (const formats::pe::ExportSymbol& e : carve.image().export_table().symbols) m.exports.push_back({static_cast<std::uint32_t>(e.ordinal), e.name, e.rva});
        m.flat_thunk = build::flat_thunk::classify(module).subtype == build::flat_thunk::Subtype::FlatThunk;
        for (const formats::pe::Import& imported : carve.image().imports()) m.import_slots[imported.slot_va] = imported.name;
        std::lock_guard hold(impl_->lock);
        platforms::DecoderSet decoders;
        const auto signatures = symbols::signature_table_for_one(impl_->kb, "win32");
        for (const auto& [va, found] : symbols::runtime_library::identify_pe(*signatures, m, decoders)) out[std::format("{:x}", va)] = {found.name, found.library};
        impl_->identified = Impl::Identified32{module, size, changed, out};
    } catch (const Error&) {   // (a module that does not read as a PE has nothing identified)
        out.clear();
    }
    return out;
}

}  // namespace cb::engine::kit_detail
