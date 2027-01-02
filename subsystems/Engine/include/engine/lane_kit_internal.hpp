// engine/lane_kit_internal.hpp -- what the files of lane_kit share and nobody else needs.
#pragma once

#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "analyze/image.hpp"
#include "base/cache.hpp"
#include "base/config.hpp"
#include "base/corpus.hpp"
#include "build/functions.hpp"
#include "toolchain/old_names.hpp"
#include "toolchain/wincompiler.hpp"
#include "decompile/decompiler.hpp"
#include "engine/argument_sizes.hpp"
#include "engine/lane_kit.hpp"
#include "formats/ne.hpp"
#include "formats/pe.hpp"
#include "jobs/workers.hpp"
#include "emulate/windows16.hpp"
#include "knowledge/package.hpp"
#include "toolchain/asm/assembly.hpp"
#include "symbols/api_arguments.hpp"
#include "symbols/driver_services.hpp"
#include "l2/native_l2.hpp"
#include "java/production.hpp"
#include "source/image_writer.hpp"
#include "toolchain/vxd/driver.hpp"
#include "verify/lanes/dos.hpp"
#include "verify/lanes/driver.hpp"
#include "verify/lanes/java.hpp"
#include "verify/lanes/powerpc.hpp"
#include "verify/lanes/win16.hpp"
#include "verify/lanes/win32.hpp"
#include "verify/lanes/win64.hpp"
#include "translate/backends/rust_native.hpp"

namespace cb::engine::kit_detail {

// The corpus over the configuration's products, the lane of a file from formats/detect.
std::shared_ptr<base::Corpus> corpus_of(const config::Config& config);

// The settings a process this one starts is to work with, for its hand-over: the checkout, and the tools found on this computer.
void write_settings(jobs::TokenWriter& out, const config::Config& config);
config::Config read_settings(jobs::TokenReader& in);

// The shared cache as the function builder's build cache.
class KitBuildCache final : public build::functions::BuildCache {
public:
    explicit KitBuildCache(base::cache::Cache& cache) : cache_(cache) {}
    std::optional<Bytes> get(std::string_view kind, std::string_view key) override { return cache_.get(kind, key); }
    void put(std::string_view kind, std::string_view key, ByteView value) override { cache_.put(kind, key, value); }

private:
    base::cache::Cache& cache_;
};


// The 16-bit runner's surroundings (lane_kit_win16.cpp).
emulate::windows16::Environment win16_environment_of(knowledge::Knowledge& kb, ArgumentSizes& sizes, emulate::native_trace::Governor& governor,
                                                     const std::filesystem::path& original);

// Tells the tables which exports of a 16-bit module the SDK declares with a result of four bytes though their C returns two, and which imports it declares so
// (lane_kit_build.cpp). The gate has the sizes the C was written with, so a size told wrong is wrong on both sides and passed: LZEXPAND's LZSEEK lost its DX so.
void add_declared_wide16(verify::gate16::IsolatedTables& tables, const formats::ne::Module& module, decompile::describe::Knowledge& known);

// What the decompiler asks of the rest of CodeBreaker, answered from the symbol tables, the analyses and the readers.
class KitEnvironment final : public decompile::decompiler::Environment {
public:
    KitEnvironment(const config::Config& config, base::Corpus& corpus, knowledge::Knowledge& knowledge, ArgumentSizes& sizes);
    ~KitEnvironment() override;

    decompile::describe::Knowledge& knowledge() override;
    const translate::native_l2::Library& library() override;
    std::map<std::string, std::string> import_dlls(const std::filesystem::path& module) override;
    std::optional<std::uint32_t> argument_bytes(std::string_view dll, std::string_view name) override;
    std::optional<std::vector<decompile::struct_text::Structure>> recover_structures(const std::filesystem::path& module) override;
    // What the functions in a 32-bit module's virtual tables are called (analyze::classes::module_method_names), by address.
    std::map<core16::Va, std::string> method_names(const std::filesystem::path& module);
    decompile::describe::PowerPcFacts powerpc_facts(const std::filesystem::path& module) override;
    std::vector<decompile::decompiler::Va> powerpc_functions(const std::filesystem::path& module) override;
    void described(const std::filesystem::path& module, const decompile::describe::PeDescription& description) override;
    std::optional<std::string> answers_from(const std::filesystem::path& module) override;
    std::string digest(const knowledge::Read& read) override;
    std::map<decompile::decompiler::Va, decompile::decompiler::LibraryFunction> dos_library(const formats::dos::Program& program,
                                                                                            std::span<const decompile::decompiler::Va> starts) override;
    std::map<decompile::decompiler::Va, std::string> program_names(const std::filesystem::path& module) override;
    std::set<decompile::decompiler::Va> runtime_functions(const std::filesystem::path& module) override;
    std::vector<std::pair<std::string, std::vector<std::pair<decompile::decompiler::Va, std::uint32_t>>>> linked_objects(const std::filesystem::path& module) override;
    std::vector<std::pair<std::string, std::vector<std::pair<decompile::decompiler::Va, std::uint32_t>>>> assembly_files(const std::filesystem::path& module) override;
    std::map<decompile::decompiler::Va, decompile::decompiler::LibraryFunction> pe_library(const std::filesystem::path& module) override;
    void finish(const std::filesystem::path& module, const Finished& source) override;
    translate::rust_crate::Write rust_writer() override { return &translate::backends::rust_native::write; }

    // The link lines an object file of `module` needs for the imports its code calls (`used`: the imports its C calls).
    std::function<std::vector<std::string>(ByteView object)> import_lines(const std::filesystem::path& module,
                                                                          const std::vector<std::string>& used);
    // {function key: {name, library}} of a module's functions that belong to a runtime library.
    std::map<std::string, std::pair<std::string, std::string>> identify(const std::filesystem::path& module);
    // The names the namer recovers for a module's functions that the module does not name itself (an accepted proposal, a named body, debug
    // symbols): a decorated C++ name as its qualified name (Sexy::Widget::Draw). Neither an export's nor the runtime library's: those are named
    // where they are described.
    std::map<decompile::decompiler::Va, std::string> recovered_names(const std::filesystem::path& module);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};


}  // namespace cb::engine::kit_detail

namespace cb::engine {

// What makes the builds the lanes judge: the decompiler, the writers, the compilers. Functions, so that a program that never calls
// `install_lane_makers` (Judge.exe) does not contain them.
struct LaneMakers {
    void (*win32)(LaneKit& kit, verify::lanes::Win32Lane::Services& services);
    void (*win16)(LaneKit& kit, verify::lanes::Win16LaneSpec& spec);
    void (*win64)(LaneKit& kit, const build::functions::X64Tools& tools, verify::lanes::Win64Lane::Services& services);
    void (*powerpc)(LaneKit& kit, const build::functions::PowerPcTools& tools, verify::lanes::PowerPcLane::Services& services);
    void (*driver)(const build::driver::Tools& tools, verify::lanes::DriverLaneSpec& spec);
    verify::lanes::Writer (*dos)(LaneKit& kit);
    verify::lanes::JavaLane::Convert (*java)(const config::Config& config, const java::JavaData& data);
    source::image_writer::Written (*console)(std::string_view console, const std::filesystem::path& module, const std::filesystem::path& out);
    // The module's functions that belong to a runtime library (reconstruct's `identify`).
    std::map<std::string, std::pair<std::string, std::string>> (*identify)(LaneKit& kit, const std::filesystem::path& module);
    void (*workers)(jobs::WorkerKinds& kinds);                       // the worker that builds a module
};
// The makers of this program; null: it only judges.
const LaneMakers* lane_makers();
void set_lane_makers(const LaneMakers& makers);

struct LaneKit::Impl {
    Impl(config::Config c, std::shared_ptr<base::Corpus> k);

    config::Config config;
    std::shared_ptr<base::Corpus> corpus;
    std::mutex lock;

    base::cache::Cache& cache();
    knowledge::Knowledge& knowledge();
    // Throws unless the lists of what Windows declares are there and whole. Asked before the work on a module of Windows, and only then.
    void need_windows_lists();
    decompile::decompiler::Decompiler& decompiler();
    build::functions::FunctionBuilder& builder();
    emulate::pcode::LifterSet* lifters();
    kit_detail::KitEnvironment& environment();
    ArgumentSizes& sizes();

    std::unique_ptr<base::cache::Cache> cache_;
    std::unique_ptr<knowledge::Store> store_;
    std::unique_ptr<knowledge::Knowledge> knowledge_;
    std::unique_ptr<ArgumentSizes> sizes_;
    std::once_flag lists_are_whole_;
    // What makes builds. (shared_ptr: it carries how each is destroyed, so a program that never makes them does not hold their code)
    std::shared_ptr<kit_detail::KitBuildCache> build_cache_;
    std::shared_ptr<build::functions::FunctionBuilder> builder_;
    std::shared_ptr<kit_detail::KitEnvironment> environment_;
    std::shared_ptr<decompile::decompiler::Decompiler> decompiler_;
    std::shared_ptr<build::assembly::Prober> prober_;
    std::optional<jobs::WorkerLauncher> launcher;
    std::unique_ptr<emulate::pcode::LifterSet> lifters_;
    bool missing_lifter_said_ = false;
    std::shared_ptr<const verify::lanes::Kind> win32_, win16_, driver_, java_, powerpc_, dos_, win64_;
    std::map<std::string, std::shared_ptr<const verify::lanes::Kind>> machines_;   // "nes", "sms", "gb", "genesis", "ps1", "gba", "zx", "msx", "coleco", "cpc"
    std::shared_ptr<const symbols::driver_services::Table> driver_tables_;   // what the driver lane's spec points at
};

}  // namespace cb::engine
