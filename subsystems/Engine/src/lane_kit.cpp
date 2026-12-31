// engine/lane_kit.cpp -- the lanes' surroundings, made from the settings (see lane_kit.hpp). This file holds what every lane shares and the
// 32-bit lane; lane_kit_symbols.cpp the symbol tables and readers the decompiler asks for, lane_kit_win16.cpp the 16-bit lane and its gate,
// lane_kit_driver.cpp the driver lane, lane_kit_build.cpp the module builder, lane_kit_java.cpp the Java lane.
#include "engine/lane_kit.hpp"

#include <mutex>
#include <utility>

#include "analyze/call_graph.hpp"
#include "analyze/conventions.hpp"
#include "analyze/image.hpp"
#include "analyze/structures.hpp"
#include "core/error.hpp"
#include "core/env.hpp"
#include "core/fs.hpp"
#include "core/log.hpp"
#include "core/text.hpp"
#include "decompile/decompiler.hpp"
#include "engine/lane_kit_internal.hpp"
#include "engine/lane_kit_shared.hpp"
#include "engine/lane_registry.hpp"
#include "engine/machine_lanes.hpp"
#include "formats/detect.hpp"
#include "formats/omf.hpp"
#include "formats/pe.hpp"
#include "formats/pe_functions.hpp"
#include "symbols/runtime_library.hpp"
#include "symbols/windows_declarations.hpp"
#include "toolchain/scratch.hpp"
#include "verify/lane_common.hpp"
#include "verify/lanes/driver.hpp"
#include "verify/lanes/java.hpp"
#include "verify/lanes/powerpc.hpp"
#include "formats/powerpc_image.hpp"
#include "verify/lanes/win16.hpp"
#include "verify/lanes/win32.hpp"
#include "verify/lanes/win64.hpp"
#include "symbols/knowledge_tables.hpp"

namespace cb::engine {

namespace stdfs = std::filesystem;
using namespace kit_detail;

namespace {
// A PE file for the Xbox 360: the PowerPC machine type.
bool is_powerpc_image(const stdfs::path& p) {
    try {
        return formats::pe::Image::open(p).header().machine == formats::powerpc_image::kMachine;
    } catch (const Error&) {
        return false;
    }
}
// A 64-bit Windows module: the x64 machine type.
bool is_x64_image(const stdfs::path& p) {
    try {
        return formats::pe::Image::open(p).header().machine == formats::pe::kMachineX64;
    } catch (const Error&) {
        return false;
    }
}
}  // namespace

// ---- the parts ---------------------------------------------------------------------------------------------------------------

LaneKit::LaneKit(config::Config config, std::shared_ptr<base::Corpus> corpus) : impl_(std::make_unique<Impl>(std::move(config), std::move(corpus))) {}
LaneKit::~LaneKit() = default;

const config::Config& LaneKit::config() const { return impl_->config; }
base::Corpus& LaneKit::corpus() { return *impl_->corpus; }
base::cache::Cache& LaneKit::cache() { return impl_->cache(); }
knowledge::Knowledge& LaneKit::knowledge() { return impl_->knowledge(); }
decompile::decompiler::Decompiler& LaneKit::decompiler() { return impl_->decompiler(); }
build::functions::FunctionBuilder& LaneKit::builder() { return impl_->builder(); }
emulate::pcode::LifterSet* LaneKit::lifters() { return impl_->lifters(); }

stdfs::path LaneKit::scratch() const { return toolchain::scratch_dir(); }

LaneKit::Impl::Impl(config::Config c, std::shared_ptr<base::Corpus> k) : config(std::move(c)), corpus(std::move(k)) {
    if (!corpus) corpus = corpus_of(config);
}

base::cache::Cache& LaneKit::Impl::cache() {
    std::lock_guard hold(lock);
    if (!cache_) {
        base::cache::Config c;
        c.state_dir = config.state("cache");
        c.shared_dir = config.path("build_cache").value_or(config.state("build_cache"));
        c.disabled = base::cache::Config::disabled_by_environment();
        cache_ = std::make_unique<base::cache::Cache>(std::move(c));
    }
    return *cache_;
}

void LaneKit::Impl::need_windows_lists() {
    std::call_once(lists_are_whole_, [&] { symbols::windows_declarations::check_folder(symbols::prototypes::HeaderFolders::shipped(config.checkout_root())); });
}

knowledge::Knowledge& LaneKit::Impl::knowledge() {
    std::lock_guard hold(lock);
    if (!knowledge_) {
        store_ = std::make_unique<knowledge::Store>(knowledge::Store::default_path(knowledge::DataFolders::under(config.checkout_root())),
                                                    knowledge::DataFolders::under(config.checkout_root()));
        symbols::prototypes::HeaderFolders folders = symbols::prototypes::HeaderFolders::standard(corpus->reference(), config.checkout_root());
        knowledge_ = std::make_unique<knowledge::Knowledge>(*store_, std::move(folders));
    }
    return *knowledge_;
}

toolchain::watcom::OpenWatcom LaneKit::Impl::openwatcom() const { return toolchain::watcom::OpenWatcom::from_settings(config.text("openwatcom")); }

emulate::pcode::LifterSet* LaneKit::Impl::lifters() {
    std::lock_guard hold(lock);
    if (!lifters_) {
        lifters_ = std::make_unique<emulate::pcode::LifterSet>(emulate::pcode::PcodeConfig::from_environment(
            decompile::decompiler::engine_bin(config), decompile::decompiler::languages(config)));
    }
    std::error_code ec;
    if (stdfs::exists(lifters_->config().exe, ec)) return lifters_.get();
    // (Said once: a program folder copied without it judged functions for days with no inputs found path by path, and nothing told.)
    if (!std::exchange(missing_lifter_said_, true))
        log::warn(std::format("{} is not there: functions are judged without inputs found path by path, a weaker check", fs::to_text(lifters_->config().exe)));
    return nullptr;
}

build::functions::FunctionBuilder& LaneKit::Impl::builder() {
    base::cache::Cache& shared = cache();
    std::lock_guard hold(lock);
    if (!builder_) {
        build_cache_ = std::make_shared<KitBuildCache>(shared);
        build::functions::BuilderOptions options;
        options.cache = build_cache_.get();
        options.workers = config.worker_policy();
        builder_ = std::make_shared<build::functions::FunctionBuilder>(options);
    }
    return *builder_;
}

decompile::decompiler::Decompiler& LaneKit::Impl::decompiler() {
    base::cache::Cache& shared = cache();
    KitEnvironment& env = environment();
    std::lock_guard hold(lock);
    if (!decompiler_) {
        decompile::decompiler::Context c;
        c.settings = decompile::decompiler::Settings::from_config(config);
        c.policy = decompile::decompiler::Policy::from_environment();
        c.cache = &shared;
        c.environment = &env;
        c.limits = config.budget_limits();
        decompiler_ = std::make_shared<decompile::decompiler::Decompiler>(std::move(c));
    }
    return *decompiler_;
}

ArgumentSizes& LaneKit::Impl::sizes() {
    knowledge::Knowledge& kb = knowledge();
    std::lock_guard hold(lock);
    if (!sizes_) sizes_ = std::make_unique<ArgumentSizes>(*corpus, kb);
    return *sizes_;
}

KitEnvironment& LaneKit::Impl::environment() {
    knowledge::Knowledge& kb = knowledge();
    ArgumentSizes& argument_sizes = sizes();
    std::lock_guard hold(lock);
    if (!environment_) environment_ = std::make_shared<KitEnvironment>(config, *corpus, kb, argument_sizes);
    return *environment_;
}

// ---- what makes builds ---------------------------------------------------------------------------------------------------------

namespace {
const LaneMakers* g_makers = nullptr;   // (set at the start of main, before any lane is made)
}

const LaneMakers* lane_makers() { return g_makers; }
void set_lane_makers(const LaneMakers& makers) { g_makers = &makers; }

source::image_writer::Written lane_kit::console_written(std::string_view console, const stdfs::path& module, const stdfs::path& out) {
    if (g_makers == nullptr) throw UsageError(std::format("this program writes no source for {}: it only judges", console));
    return g_makers->console(console, module, out);
}

// ---- the 32-bit lane ---------------------------------------------------------------------------------------------------------

std::shared_ptr<const verify::lanes::Kind> LaneKit::win32_lane() {
    {
        std::lock_guard hold(impl_->lock);
        if (impl_->win32_) return impl_->win32_;
    }
    Impl& i = *impl_;
    ArgumentSizes& sizes = i.sizes();
    emulate::pcode::LifterSet* lifters = i.lifters();
    base::cache::Cache& cache = i.cache();
    knowledge::Knowledge& kb = i.knowledge();
    const toolchain::watcom::OpenWatcom ow = i.openwatcom();

    verify::lanes::Win32Lane::Services services{.lifters = lifters};
    // OpenWatcom's 32-bit tools: the compiler and the linker, the base address and the C runtime the link lines carry
    build::functions::Tools32& tools = services.tools;
    tools.wcc = {ow.tool("wcc386"), ow.environment(toolchain::watcom::Target::Win32)};
    tools.wlink = ow.tool("wlink");
    tools.wasm = ow.tool("wasm");
    tools.link_head = ow.library_folder_lines(toolchain::watcom::Target::Win32);
    tools.link_head.insert(tools.link_head.begin(), std::string(text::trim(toolchain::watcom::kBaseOption)));
    for (const std::string_view line : text::lines(text::trim(toolchain::watcom::kRuntimeLibrary))) tools.runtime_lines.emplace_back(line);
    tools.publics = [](ByteView object) {
        std::set<std::string> names;
        for (const std::string& s : formats::omf::publics(object)) names.insert(s);   // (sorted: the first match is always the same one)
        return std::vector<std::string>(names.begin(), names.end());
    };
    tools.exports = [](const stdfs::path& dll) {
        const formats::pe::Image pe = formats::pe::Image::open(dll);
        build::functions::Tools32::PeExports e;
        e.image_base = pe.optional_header().image_base;
        for (const formats::pe::Export& x : pe.exports())
            if (x.name) e.rvas[*x.name] = x.rva;
        return e;
    };
    // the emulator finds modules in the corpus, and the headers say how an import is declared
    base::Corpus& corpus = *i.corpus;
    services.tracer.resolve = [&corpus](std::string_view name) { return corpus.resolve(name); };
    services.tracer.prototype = [&kb](std::string_view name) -> std::optional<symbols::prototypes::Prototype> {
        const symbols::prototypes::Prototype* p = symbols::prototype(kb, "win32", name);
        return p != nullptr ? std::optional<symbols::prototypes::Prototype>(*p) : std::nullopt;
    };
    services.import_argc = [&sizes](std::string_view dll, std::string_view name) {
        const auto n = sizes.argc(dll, name);
        if (env::flag("CB_LANE_KIT_TRACE")) std::fprintf(stderr, "argc %.*s|%.*s = %lld\n", int(dll.size()), dll.data(), int(name.size()), name.data(), n ? (long long)*n : -1LL);
        return n;
    };
    services.flat_thunk_stubs = [&sizes](const stdfs::path& module) { return sizes.flat_thunk_stubs(module); };
    services.fingerprints = verify::lane_common::store_of(cache);
    services.content_sha = [&corpus](const stdfs::path& p) { return corpus.sha(p); };
    if (const LaneMakers* makers = lane_makers()) makers->win32(*this, services);
    auto lane = std::make_shared<verify::lanes::Win32Lane>(std::move(services));
    std::lock_guard hold(impl_->lock);
    return impl_->win32_ = std::move(lane);
}

// ---- the path ------------------------------------------------------------------------------------------------------------------

void LaneKit::add_lanes(verify::reconstruct::Kinds& kinds) {
    if (auto lane = win32_lane()) kinds.add(std::move(lane), verify::lanes::Win32Lane::traits());
    if (auto lane = win16_lane()) kinds.add(std::move(lane), {.per_function = true});   // (a verdict holds while the function and what it reaches are unchanged)
    if (auto lane = driver_lane()) kinds.add(std::move(lane));                          // (one signature for every entry point: the driver's source)
    if (auto lane = powerpc_lane()) kinds.add(std::move(lane), verify::lanes::PowerPcLane::traits());
    if (auto lane = win64_lane()) kinds.add(std::move(lane), verify::lanes::Win64Lane::traits());
    if (auto lane = dos_lane()) kinds.add(std::move(lane));                             // (the whole program is judged as one)
    register_all_lanes();
    for (const std::shared_ptr<const LaneRegistration>& registered : registered_lanes())   // (the machines the kit builds itself: no spec of their own in the table)
        if (built_in_machine(registered->name))
            if (auto lane = machine_lane(registered->name)) kinds.add(std::move(lane));
    for (const std::string& machine : machine_lanes().names())   // (platforms registered in machine_lanes.hpp)
        if (auto lane = machine_lane(machine)) kinds.add(std::move(lane));
    if (auto lane = java_lane()) kinds.add(std::move(lane), verify::lanes::JavaLane::traits());
}


verify::reconstruct::Services LaneKit::reconstruct_services(const verify::reconstruct::Kinds& kinds, cb::store::FunctionStore& store) {
    Impl& i = *impl_;
    base::Corpus& corpus = *i.corpus;
    verify::reconstruct::Services s{.kinds = kinds, .store = store};
    s.kind_of_file = [&corpus, &i](const stdfs::path& p) -> std::optional<std::string> {
        const std::optional<base::Lane> lane = corpus.lane(p);
        if (!lane) {
            // a folder of Java source, a .java file or a jar (the lane says a jar is to be decompiled first)
            if (verify::lanes::JavaLane::is_module(p) || text::iends_with(fs::to_text(p), ".jar")) return "java";
            std::string machine = machine_of_file(p);   // (a cartridge, a snapshot, a tape)
            if (machine.empty()) return std::nullopt;
            return machine;
        }
        switch (*lane) {
        case base::Lane::Pe:
            // a .NET assembly (32- or 64-bit) is IL, not native code: no native lane rebuilds it (the .NET lane decompiles it to C#)
            if (formats::pe::is_dotnet_file(p)) return std::nullopt;
            if (is_powerpc_image(p)) return "powerpc";
            i.need_windows_lists();
            return is_x64_image(p) ? "win64" : "pe";
        case base::Lane::Ne: i.need_windows_lists(); return "ne";
        case base::Lane::Le: i.need_windows_lists(); return "le";
        case base::Lane::Dos: return "dos";
        }
        return std::nullopt;
    };
    s.content_sha = [&corpus](const stdfs::path& p) { return corpus.sha(p); };
    s.scratch = scratch();
    s.decompiler_rev = std::to_string(decompile::decompiler::kRevision);
    if (const LaneMakers* makers = lane_makers()) s.identify = [this, makers](const stdfs::path& module) { return makers->identify(*this, module); };
    s.judge_batch = [this](const verify::reconstruct::Services::JudgeBatch& batch) { return judge_apart(batch); };
    // functions judged at once: the setting `judge_threads`, else the budget of the machine
    const std::int64_t threads = i.config.integer("judge_threads").value_or(i.config.worker_policy().workers ? i.config.worker_policy().workers : 4);
    s.judge_threads = static_cast<int>(std::clamp<std::int64_t>(threads, 1, 64));
    return s;
}

}  // namespace cb::engine
