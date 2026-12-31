#include "gpu/shader_cache.h"
#include "gpu/gpu.h"

#include "gpu/shader_translator.h"
#include "log.h"
#include "platform/platform.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <atomic>
#include <chrono>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <unordered_map>

namespace gpu
{
    namespace
    {
        std::unordered_map<uint64_t, std::unique_ptr<Shader>> g_shaders;

        // 64-bit FNV-1a over the stage and the words.
        uint64_t Hash(ucode::Stage stage, const std::vector<uint32_t>& words)
        {
            uint64_t hash = 0xCBF29CE484222325ull;
            auto mix = [&](uint32_t value) {
                for (int i = 0; i < 4; i++)
                {
                    hash ^= (value >> (8 * i)) & 0xFF;
                    hash *= 0x100000001B3ull;
                }
            };
            mix(uint32_t(stage));
            for (uint32_t word : words)
                mix(word);
            return hash;
        }

        const std::string& DumpDirectory()
        {
            static const std::string directory = [] {
                const char* value = std::getenv("CB_GPU_DUMP_SHADERS");
                if (!value || !value[0] || std::string(value) == "0")
                    return std::string();
                return std::string(value) == "1" ? std::string("analysis/shaders") : std::string(value);
            }();
            return directory;
        }

        void Dump(const Shader& shader, const std::string& directory)
        {
            std::error_code error;
            std::filesystem::create_directories(directory, error);
            const std::string base = std::format("{}/{}_{:016X}", directory, ucode::StageName(shader.stage), shader.hash);
            std::ofstream bin(base + ".bin", std::ios::binary);
            for (uint32_t word : shader.words)
            {
                const uint32_t be = __builtin_bswap32(word); // as in guest memory
                bin.write(reinterpret_cast<const char*>(&be), 4);
            }
            std::ofstream(base + ".txt") << shader.disassembly;
        }
    }

    const Shader* LoadShader(ucode::Stage stage, std::vector<uint32_t> words)
    {
        const uint64_t hash = Hash(stage, words);
        auto it = g_shaders.find(hash);
        if (it != g_shaders.end())
        {
            if (it->second->words != words)
                Fatal("GPU: shader hash collision at {:016X}", hash);
            return it->second.get();
        }

        auto shader = std::make_unique<Shader>();
        shader->stage = stage;
        shader->hash = hash;
        shader->words = std::move(words);
        shader->disassembly = ucode::Disassemble(stage, shader->words, shader->analysis);
        if (!DumpDirectory().empty())
            Dump(*shader, DumpDirectory());
        if (!shader->analysis.errors.empty())
        {
            const std::string directory = DumpDirectory().empty() ? std::string("analysis/shaders") : DumpDirectory();
            Dump(*shader, directory);
            Fatal("GPU: {} shader {:016X} has undefined microcode: {} (dumped to {})",
                  ucode::StageName(stage), hash, shader->analysis.errors.front(), directory);
        }
        return g_shaders.emplace(hash, std::move(shader)).first->second.get();
    }

    size_t ShaderCount()
    {
        return g_shaders.size();
    }

    namespace
    {
        // Translation + compile of one shader variant (a worker or the caller).
        const char* CompileTarget(const Shader& shader, const TranslationOptions& options);
        std::optional<TranslatedShader> Translate(const Shader& shader, const TranslationOptions& options);
        HostShader Compile(const Shader& shader, const TranslationOptions& options, TranslatedShader translated);

        // Compiled shaders by (hash, options). An entry exists from the first request on; `ready` once built.
        // Shaders compile on worker threads and a draw whose shader is not ready is skipped (CB_ASYNC_SHADERS=0: the
        // command processor compiles at once, as the pixel-exact tests want). A large translated shader takes 0.1-1.5 s
        // to compile and a new scene brings 50-60 of them, so compiling on the command processor's thread froze the
        // picture for tens of seconds in a cold cache. The disk caches (shaders, pipelines, manifest) make a second run
        // start with everything compiled, so a skipped draw is a first-run event only.
        struct Entry
        {
            std::atomic<bool> ready = false;
            std::atomic<bool> claimed = false; // a worker or a waiting draw is building it
            HostShader host;
        };
        std::mutex g_compiledMutex;
        std::condition_variable g_built;
        std::map<std::pair<uint64_t, TranslationOptions>, std::unique_ptr<Entry>> g_compiled;
        struct Job
        {
            const Shader* shader;
            TranslationOptions options;
            Entry* entry;
            std::optional<TranslatedShader> translated; // looked up on the disk already, and not there
        };
        // A shader is looked up on the disk first (milliseconds), and only then compiled (up to seconds). Lookups go
        // first, and two threads do nothing else: shaders compiled in an earlier run never wait behind compiles.
        std::deque<Job> g_lookups, g_jobs;
        std::condition_variable g_jobAdded;
        size_t g_building = 0;      // jobs a worker has taken and not finished

        size_t JobsLeft() { return g_lookups.size() + g_jobs.size() + g_building; }

        void Worker(bool lookupsOnly)
        {
            for (;;)
            {
                Job job;
                {
                    std::unique_lock lock(g_compiledMutex);
                    g_jobAdded.wait(lock, [&] { return !g_lookups.empty() || (!lookupsOnly && !g_jobs.empty()); });
                    std::deque<Job>& queue = g_lookups.empty() ? g_jobs : g_lookups;
                    job = std::move(queue.front());
                    queue.pop_front();
                    if (job.entry->claimed.exchange(true))
                        continue; // a draw needed it first and builds it itself
                    g_building++;
                }
                HostShader host;
                bool built = true;
                if (job.translated)
                    host = Compile(*job.shader, job.options, std::move(*job.translated));
                else if (std::optional<TranslatedShader> translated = Translate(*job.shader, job.options))
                {
                    built = ReadCompiledHlsl(translated->hlsl, CompileTarget(*job.shader, job.options), host.bytecode);
                    if (built)
                    {
                        host.textures = std::move(translated->textures);
                        host.samplers = std::move(translated->samplers);
                    }
                    else
                        job.translated = std::move(translated);
                }
                {
                    std::lock_guard lock(g_compiledMutex);
                    g_building--;
                    if (built)
                    {
                        job.entry->host = std::move(host);
                        job.entry->ready = true;
                    }
                    else
                    {
                        job.entry->claimed = false;
                        g_jobs.push_back(std::move(job));
                    }
                }
                g_built.notify_all();
                if (!built)
                    g_jobAdded.notify_all(); // (one alone could wake a thread that only looks up)
            }
        }

        void StartWorkers()
        {
            static std::once_flag once;
            std::call_once(once, [] {
                // Below the title's threads in priority, so that they can use what those leave of the processor.
                const unsigned n = std::clamp(std::thread::hardware_concurrency() * 5 / 8, 1u, 10u);
                constexpr unsigned kLookups = 2;
                for (unsigned i = 0; i < n + kLookups; i++)
                    std::thread([i, n] {
                        platform::SetPriority(platform::CurrentThread(), platform::ThreadPriority::kBelowNormal);
                        Worker(i >= n);
                    }).detach();
                Log("GPU: {} shader compile worker(s), {} that only look up", n, kLookups);
            });
        }

        // shader_cache/manifest.bin: "MCSM", sizeof(TranslationOptions), then per entry: stage (u32), word count (u32),
        // the words, the options (raw).
        constexpr uint32_t kManifestMagic = 0x4D53434D; // "MCSM"
        bool ManifestEnabled()
        {
            static const bool on = [] { const char* v = std::getenv("CB_SHADER_CACHE"); return !(v && std::string(v) == "0"); }();
            return on;
        }
        const std::filesystem::path kManifestPath = std::filesystem::path("shader_cache") / "manifest.bin";
        std::ofstream g_manifest;
        std::vector<Entry*> g_prefetched; // the entries PrefetchShaders queued

        void AppendManifest(const Shader& shader, const TranslationOptions& options)
        {
            if (!ManifestEnabled())
                return;
            if (!g_manifest.is_open())
            {
                std::error_code error;
                std::filesystem::create_directories(kManifestPath.parent_path(), error);
                const bool fresh = !std::filesystem::exists(kManifestPath, error);
                g_manifest.open(kManifestPath, std::ios::binary | std::ios::app);
                if (fresh)
                {
                    const uint32_t header[2] = { kManifestMagic, uint32_t(sizeof(TranslationOptions)) };
                    g_manifest.write(reinterpret_cast<const char*>(header), sizeof(header));
                }
            }
            const uint32_t head[2] = { uint32_t(shader.stage), uint32_t(shader.words.size()) };
            g_manifest.write(reinterpret_cast<const char*>(head), sizeof(head));
            g_manifest.write(reinterpret_cast<const char*>(shader.words.data()), std::streamsize(shader.words.size() * 4));
            g_manifest.write(reinterpret_cast<const char*>(&options), sizeof(options));
            g_manifest.flush();
        }

        // The entry for (shader, options): created when new, and queued for the workers in async mode or for a
        // prefetch. Call with g_compiledMutex held.
        Entry& Request(const Shader& shader, const TranslationOptions& options, bool& created, bool prefetch = false)
        {
            auto& slot = g_compiled[std::make_pair(shader.hash, options)];
            created = !slot;
            if (created)
            {
                slot = std::make_unique<Entry>();
                if (!prefetch)
                    AppendManifest(shader, options);
                if (AsyncShaders() || prefetch)
                {
                    StartWorkers();
                    g_lookups.push_back({ &shader, options, slot.get(), std::nullopt });
                    g_jobAdded.notify_one();
                }
            }
            return *slot;
        }
    }

    bool AsyncShaders()
    {
        static const bool on = [] {
            const char* v = std::getenv("CB_ASYNC_SHADERS");
            return !(v && std::string(v) == "0");
        }();
        return on;
    }

    const HostShader* TryCompiledShader(const Shader& shader, const TranslationOptions& options)
    {
        if (!AsyncShaders())
            return &CompiledShader(shader, options);
        std::lock_guard lock(g_compiledMutex);
        bool created = false;
        Entry& e = Request(shader, options, created);
        return e.ready ? &e.host : nullptr;
    }

    void RequestCompiledShader(const Shader& shader, const TranslationOptions& options)
    {
        if (!AsyncShaders())
        {
            CompiledShader(shader, options);
            return;
        }
        std::lock_guard lock(g_compiledMutex);
        bool created = false;
        Request(shader, options, created);
    }

    const HostShader& CompiledShader(const Shader& shader, const TranslationOptions& options)
    {
        std::unique_lock lock(g_compiledMutex);
        bool created = false;
        Entry& e = Request(shader, options, created);
        for (;;)
        {
            if (e.ready)
                return e.host;
            if (!e.claimed.exchange(true))
                break;
            // A worker has it: it builds it, or gives it back when it was not on the disk.
            g_built.wait(lock, [&] { return e.ready.load() || !e.claimed.load(); });
        }
        // Not started (new, or still queued): built here at once.
        lock.unlock();
        HostShader host;
        if (std::optional<TranslatedShader> translated = Translate(shader, options))
            host = Compile(shader, options, std::move(*translated));
        lock.lock();
        e.host = std::move(host);
        e.ready = true;
        g_built.notify_all();
        return e.host;
    }

    namespace
    {
    const char* CompileTarget(const Shader& shader, const TranslationOptions& options)
    {
        return shader.stage != ucode::Stage::kVertex ? "ps_5_1" : options.domain ? "ds_5_1" : options.memoryExport ? "cs_5_1" : "vs_5_1";
    }

    // Nothing for a shader the translator cannot do: the renderer leaves out draws with it (logged by the translator).
    std::optional<TranslatedShader> Translate(const Shader& shader, const TranslationOptions& options)
    {
        try
        {
            return TranslateShader(shader, options);
        }
        catch (const TranslationUnsupported&)
        {
            return std::nullopt;
        }
    }

    HostShader Compile(const Shader& shader, const TranslationOptions& options, TranslatedShader translated)
    {
        std::vector<uint8_t> bytecode;
        std::string errors;
        const char* target = CompileTarget(shader, options);
        const std::string name = std::format("{}_{:016X}{}", ucode::StageName(shader.stage), shader.hash, options.memoryExport ? "_export" : "");
        const bool ok = CompileHlsl(translated.hlsl, target, name.c_str(), bytecode, errors);
        if (!ok || !DumpDirectory().empty())
        {
            const std::string directory = DumpDirectory().empty() ? std::string("analysis/shaders") : DumpDirectory();
            std::error_code error;
            std::filesystem::create_directories(directory, error);
            std::ofstream(std::format("{}/{}.hlsl", directory, name)) << translated.hlsl;
        }
        if (!ok)
        {
            UnsupportedCase(name, std::format("{} failed to compile (HLSL dumped next to the shader dumps); draws with it "
                                              "are left out: {}", name, errors));
            return {};
        }
        return HostShader{ std::move(bytecode), std::move(translated.textures), std::move(translated.samplers) };
    }
    }

    void PrefetchShaders()
    {
        if (!ManifestEnabled())
            return;
        std::ifstream in(kManifestPath, std::ios::binary);
        uint32_t header[2] = {};
        if (!in.read(reinterpret_cast<char*>(header), sizeof(header)))
            return;
        if (header[0] != kManifestMagic || header[1] != sizeof(TranslationOptions))
        {
            in.close();
            std::error_code error;
            std::filesystem::remove(kManifestPath, error); // another layout: started again
            Log("GPU: shader manifest from another build discarded");
            return;
        }
        size_t queued = 0;
        for (;;)
        {
            uint32_t head[2];
            if (!in.read(reinterpret_cast<char*>(head), sizeof(head)) || head[0] > 1 || head[1] == 0 || head[1] > 65536)
                break;
            std::vector<uint32_t> words(head[1]);
            TranslationOptions options;
            if (!in.read(reinterpret_cast<char*>(words.data()), std::streamsize(words.size() * 4)) ||
                !in.read(reinterpret_cast<char*>(&options), sizeof(options)))
                break;
            const Shader* shader = LoadShader(ucode::Stage(head[0]), std::move(words));
            std::lock_guard lock(g_compiledMutex);
            bool created = false;
            Entry& e = Request(*shader, options, created, true);
            if (created)
                g_prefetched.push_back(&e);
            queued += created;
        }
        Log("GPU: {} shader(s) from the manifest queued for the compile workers", queued);
    }

    void WaitForPrefetchedShaders()
    {
        if (g_prefetched.empty())
            return;
        const auto start = std::chrono::steady_clock::now();
        std::unique_lock lock(g_compiledMutex);
        g_built.wait(lock, [] {
            return std::all_of(g_prefetched.begin(), g_prefetched.end(), [](const Entry* e) { return e->ready.load(); });
        });
        Log("GPU: {} prefetched shader(s) ready after {} ms", g_prefetched.size(),
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
        g_prefetched.clear();
    }

    void WaitForMostShaders(uint32_t ms)
    {
        std::unique_lock lock(g_compiledMutex);
        const size_t most = JobsLeft() / 10;
        g_built.wait_for(lock, std::chrono::milliseconds(ms), [most] { return JobsLeft() <= most; });
    }

    namespace
    {
        // A pixel shader as the console's compiler writes it to a file, big-endian: 102A11xx (xx: 0 pixel, 1 vertex), the size of
        // the description, the size of the data after it (constants, then microcode), and at 18h where in the description the
        // shader is described: the microcode's place in the data, its size, SQ_PROGRAM_CNTL and SQ_CONTEXT_MISC.
        struct AheadShader
        {
            std::vector<uint32_t> words;
            TranslationOptions options;
        };

        uint32_t Big32(const uint8_t* p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

        std::optional<AheadShader> ReadContainer(const uint8_t* p, size_t left)
        {
            if (left < 0x24)
                return std::nullopt;
            const uint32_t description = Big32(p + 4), data = Big32(p + 8), at = Big32(p + 0x18);
            if (description < 0x24 || description > 0x100000 || data == 0 || data > 0x100000 || at < 0x1C || at > description - 16 ||
                uint64_t(description) + data > left)
                return std::nullopt;
            const uint32_t start = Big32(p + at), size = Big32(p + at + 4), program = Big32(p + at + 8), misc = Big32(p + at + 12);
            if (size < 12 || size % 12 != 0 || start % 4 != 0 || uint64_t(start) + size > data)
                return std::nullopt;
            AheadShader shader;
            for (uint32_t i = 0; i < size; i += 4)
                shader.words.push_back(Big32(p + description + start + i));
            // As a plain draw to a host render target asks for it (renderer.cpp).
            shader.options.registerCount = ((program >> 8) & 0x3F) + 1;
            shader.options.paramGen = (program >> 18) & 1;
            shader.options.paramGenRegister = (misc >> 8) & 0xFF;
            return shader;
        }

        class AheadShaders
        {
        public:
            void Find(const uint8_t* data, size_t size)
            {
                const uint8_t* const end = data + size;
                for (const uint8_t* p = data; size_t(end - p) > 4; p++)
                {
                    // (by its second byte: the first is more common in most files)
                    const void* second = std::memchr(p + 1, 0x2A, size_t(end - p) - 1);
                    if (!second)
                        break;
                    p = static_cast<const uint8_t*>(second) - 1;
                    if (size_t(end - p) < 4 || Big32(p) != 0x102A1100)
                        continue;
                    if (std::optional<AheadShader> shader = ReadContainer(p, size_t(end - p)))
                        if (seen_.emplace(Hash(ucode::Stage::kPixel, shader->words), shader->options).second)
                            list_.push_back(std::move(*shader));
                }
            }

            void FindInFile(const std::filesystem::path& path)
            {
                // In pieces, each beginning with the end of the one before: a shader can lie across two.
                constexpr size_t kPiece = 32u << 20, kOverlap = 2u << 20;
                std::ifstream in(path, std::ios::binary);
                std::vector<uint8_t>& piece = piece_;
                piece.resize(kPiece + kOverlap);
                for (size_t kept = 0; in;)
                {
                    in.read(reinterpret_cast<char*>(piece.data() + kept), std::streamsize(kPiece));
                    const size_t have = kept + size_t(in.gcount());
                    Find(piece.data(), have);
                    kept = std::min(have, kOverlap);
                    std::memmove(piece.data(), piece.data() + have - kept, kept);
                }
            }

            const std::vector<AheadShader>& List() const { return list_; }

        private:
            std::set<std::pair<uint64_t, TranslationOptions>> seen_;
            std::vector<AheadShader> list_;
            std::vector<uint8_t> piece_;
        };

        enum class Ahead { kThere, kBuilt, kFailed };
        Ahead BuildAhead(const AheadShader& ahead)
        {
            Shader shader;
            shader.stage = ucode::Stage::kPixel;
            shader.hash = Hash(shader.stage, ahead.words);
            shader.words = ahead.words;
            shader.disassembly = ucode::Disassemble(shader.stage, shader.words, shader.analysis);
            if (!shader.analysis.errors.empty() || shader.analysis.memoryExport)
                return Ahead::kFailed;
            std::optional<TranslatedShader> translated = Translate(shader, ahead.options);
            if (!translated)
                return Ahead::kFailed;
            std::vector<uint8_t> bytecode;
            if (ReadCompiledHlsl(translated->hlsl, CompileTarget(shader, ahead.options), bytecode))
                return Ahead::kThere;
            return Compile(shader, ahead.options, std::move(*translated)).bytecode.empty() ? Ahead::kFailed : Ahead::kBuilt;
        }
    }

    void CompileShadersAhead(const uint8_t* image, size_t size)
    {
        if (!ManifestEnabled() || !AsyncShaders())
            return;
        std::thread([image = std::vector<uint8_t>(image, image + size)] {
            platform::SetPriority(platform::CurrentThread(), platform::ThreadPriority::kBelowNormal);
            AheadShaders shaders;
            shaders.Find(image.data(), image.size());
            size_t built = 0;
            for (const AheadShader& shader : shaders.List())
            {
                {
                    std::unique_lock lock(g_compiledMutex);
                    g_built.wait(lock, [] { return JobsLeft() == 0; });
                }
                built += BuildAhead(shader) == Ahead::kBuilt;
            }
            Log("GPU: {} pixel shader(s) in the title's program, {} compiled ahead of their first draw", shaders.List().size(), built);
        }).detach();
    }

    int BuildShaders(const uint8_t* image, size_t size, const std::filesystem::path& files)
    {
        const auto start = std::chrono::steady_clock::now();
        AheadShaders shaders;
        shaders.Find(image, size);
        std::error_code error;
        size_t searched = 0;
        if (std::filesystem::is_directory(files, error))
        {
            for (auto it = std::filesystem::recursive_directory_iterator(
                     files, std::filesystem::directory_options::skip_permission_denied, error);
                 !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error))
            {
                std::error_code ignored;
                if (it->path().filename() == "shader_cache" && it->is_directory(ignored))
                    it.disable_recursion_pending();
                else if (it->is_regular_file(ignored))
                {
                    shaders.FindInFile(it->path());
                    searched++;
                }
            }
        }
        else if (std::filesystem::is_regular_file(files, error))
        {
            shaders.FindInFile(files);
            searched++;
        }
        else
            Log("GPU: CB_BUILD_SHADERS: there is no file or folder {}", files.string());

        const std::vector<AheadShader>& list = shaders.List();
        Log("GPU: {} pixel shader(s) found in the title's program and {} file(s)", list.size(), searched);
        std::atomic<size_t> next = 0, done = 0;
        std::atomic<int> counts[3] = {};
        std::vector<std::thread> threads;
        for (unsigned i = 0; i < std::max(1u, std::thread::hardware_concurrency()); i++)
            threads.emplace_back([&] {
                platform::SetPriority(platform::CurrentThread(), platform::ThreadPriority::kBelowNormal);
                for (size_t at; (at = next++) < list.size();)
                {
                    counts[int(BuildAhead(list[at]))]++;
                    if (const size_t n = ++done; n % 1000 == 0)
                        Log("GPU: {} of {} shaders", n, list.size());
                }
            });
        for (std::thread& thread : threads)
            thread.join();
        const int failed = counts[int(Ahead::kFailed)];
        Log("GPU: {} shader(s) compiled, {} were there already, {} failed, in {} s", counts[int(Ahead::kBuilt)].load(),
            counts[int(Ahead::kThere)].load(), failed,
            std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - start).count());
        return failed;
    }

    size_t CompiledShaderCount()
    {
        std::lock_guard lock(g_compiledMutex);
        return g_compiled.size();
    }
}
