// Core.dll's Bd functions: a compile, a link, runs at the same time, and a run that crashes.
#include "CbBuild.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

int failures = 0;

void Expect(bool condition, const char* what, int line) {
    if (!condition) {
        std::fprintf(stderr, "BuildTest.cpp(%d): failed: %s\n", line, what);
        ++failures;
    }
}

#define EXPECT(condition) Expect((condition), #condition, __LINE__)

struct Folder {
    explicit Folder(const char* name)
        : path(std::filesystem::temp_directory_path() /
               (std::string("cb_core_bd_") + name + std::to_string(std::random_device{}()))) {
        std::filesystem::create_directories(path);
    }
    ~Folder() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    void Write(const char* name, const std::string& text) const { std::ofstream(path / name, std::ios::binary) << text; }
    std::string Read(const char* name) const {
        std::ifstream file(path / name, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), {}};
    }
    std::filesystem::path path;
};

struct Said {
    std::string output, errors;
    int32_t exitCode = -1;
    CbStatus status = CB_STATUS_SUCCESS;
};

void CB_CALL Keep(void* context, uint32_t stream, const char* text, size_t size) {
    Said& said = *static_cast<Said*>(context);
    (stream == CB_TOOL_OUTPUT ? said.output : said.errors).assign(text, size);
}

template <typename Call>
Said Run(const Folder& folder, const std::vector<const char*>& arguments, Call call) {
    Said said;
    const std::string in = folder.path.string();
    CbToolRun run{};
    run.size = sizeof run;
    run.argumentCount = static_cast<uint32_t>(arguments.size());
    run.arguments = arguments.data();
    run.folder = in.c_str();
    run.text = Keep;
    run.context = &said;
    said.status = call(run);
    said.exitCode = run.exitCode;
    return said;
}

Said Compile(const Folder& folder, const std::vector<const char*>& arguments) {
    return Run(folder, arguments, [](CbToolRun& run) { return BdCompileSource(CB_COMPILER_OWN_32, &run); });
}

void TestParameters() {
    CbToolRun run{};
    EXPECT(BdCompileSource(CB_COMPILER_OWN_32, nullptr) == CB_STATUS_INVALID_PARAMETER);
    EXPECT(BdCompileSource(CB_COMPILER_OWN_32, &run) == CB_STATUS_INVALID_PARAMETER);
    EXPECT(BdLinkProgram(&run) == CB_STATUS_INVALID_PARAMETER);
    EXPECT(BdRunOwnTool(CB_LINKER_OWN_32, &run) == CB_STATUS_INVALID_PARAMETER);
    CbBuildInfo info{};
    EXPECT(BdQueryTools(&info) == CB_STATUS_INVALID_PARAMETER);
}

void TestCompileAndLink() {
    const Folder folder("build");
    folder.Write("t.c", "int add(int a, int b) { return a + b; }\n");
    const Said compiled = Compile(folder, {"/c", "/nologo", "/Zl", "/Fot.obj", "t.c"});
    EXPECT(compiled.status == CB_STATUS_SUCCESS && compiled.exitCode == 0 && !folder.Read("t.obj").empty());
    const auto link = [](CbToolRun& run) { return BdLinkProgram(&run); };
    const Said linked = Run(folder, {"option", "quiet", "format", "raw", "bin", "option", "start=_add", "file", "t.obj", "name", "t.bin"}, link);
    EXPECT(linked.status == CB_STATUS_SUCCESS && linked.exitCode == 0 && !folder.Read("t.bin").empty());
    // the same, its object in memory: the same program from it
    const std::string bytes = folder.Read("t.obj");
    const CbToolFile object{"mem.obj", bytes.data(), bytes.size()};
    const Said given = Run(folder, {"option", "quiet", "format", "raw", "bin", "option", "start=_add", "file", "mem.obj", "name", "mem.bin"}, [&](CbToolRun& run) {
        run.files = &object;
        run.fileCount = 1;
        return BdLinkProgram(&run);
    });
    EXPECT(given.status == CB_STATUS_SUCCESS && given.exitCode == 0 && !std::filesystem::exists(folder.path / "mem.obj"));
    EXPECT(!folder.Read("mem.bin").empty() && folder.Read("mem.bin") == folder.Read("t.bin"));
    const Said missing = Run(folder, {"option", "quiet", "format", "raw", "bin", "file", "none.obj", "name", "n.bin"}, link);
    EXPECT(missing.status == CB_STATUS_SUCCESS && missing.exitCode == 1 && missing.errors.find("none.obj") != std::string::npos);
}

// WinCompiler as a whole: cl's switches, its files on the disk alone, its messages where cl has them
void TestOwnCompiler() {
    const Folder folder("own");
    folder.Write("t.c", "#include <t.h>\nint add(int a, int b) { return a + b + MORE; }\n");
    folder.Write("bad.c", "int f(void) { return x; }\n");
    std::filesystem::create_directories(folder.path / "headers");
    folder.Write("headers/t.h", "#define MORE 1\n");
    const std::string headers = (folder.path / "headers").string();
    const CbToolVariable include{"INCLUDE", headers.c_str()};
    for (const uint32_t compiler : {CB_COMPILER_OWN_16, CB_COMPILER_OWN_32}) {
        const auto compile = [&](CbToolRun& run) {
            run.variables = &include;
            run.variableCount = 1;
            return BdCompileSource(compiler, &run);
        };
        const Said compiled = Run(folder, {"/c", "/nologo", "/Ox", "/Fot.obj", "t.c"}, compile);
        EXPECT(compiled.status == CB_STATUS_SUCCESS && compiled.exitCode == 0 && !folder.Read("t.obj").empty());
        std::filesystem::remove(folder.path / "t.obj");
        const Said refused = Run(folder, {"/c", "/nologo", "bad.c"}, compile);
        EXPECT(refused.status == CB_STATUS_SUCCESS && refused.exitCode != 0 && refused.output.find("bad.c(1)") != std::string::npos);
        // a header from memory: it counts before the one on the disk
        const std::string name = headers + "\\T.H", text = "#define MORE nothing\n";
        const CbToolFile file{name.c_str(), text.data(), text.size()};
        const Said given = Run(folder, {"/c", "/nologo", "t.c"}, [&](CbToolRun& run) {
            run.files = &file;
            run.fileCount = 1;
            return compile(run);
        });
        EXPECT(given.status == CB_STATUS_SUCCESS && given.exitCode != 0 && given.output.find("'nothing'") != std::string::npos);
        CbToolRun run{};
        run.size = sizeof run;
        run.folder = "";
        run.text = Keep;
        run.wrote = [](void*, const CbToolFile*) {};
        EXPECT(BdCompileSource(compiler, &run) == CB_STATUS_INVALID_PARAMETER);
    }
}

// A source and its header from memory: the same program as from the disk, and only the object is written
void TestOwnCompilerFromMemory() {
    const std::string source = "#include \"t.h\"\nint add(int a, int b) { return a + b + MORE; }\n", header = "#define MORE 1\n";
    const CbToolFile given[] = {{"t.c", source.data(), source.size()}, {"T.H", header.data(), header.size()}};
    const std::vector<const char*> arguments = {"/c", "/nologo", "/Zl", "/Fot.obj", "t.c"};
    const Folder memory("memory"), disk("disk");
    const Said said = Run(memory, arguments, [&](CbToolRun& run) {
        run.files = given;
        run.fileCount = 2;
        return BdCompileSource(CB_COMPILER_OWN_32, &run);
    });
    EXPECT(said.status == CB_STATUS_SUCCESS && said.exitCode == 0 && !std::filesystem::exists(memory.path / "t.c"));
    disk.Write("t.c", source);
    disk.Write("t.h", header);
    EXPECT(Run(disk, arguments, [](CbToolRun& run) { return BdCompileSource(CB_COMPILER_OWN_32, &run); }).exitCode == 0);
    const auto linked = [](const Folder& folder) {
        const Said link = Run(folder, {"option", "quiet", "format", "raw", "bin", "option", "start=_add", "file", "t.obj", "name", "t.bin"}, [](CbToolRun& run) { return BdLinkProgram(&run); });
        return link.exitCode == 0 ? folder.Read("t.bin") : std::string();
    };
    EXPECT(!linked(memory).empty() && linked(memory) == linked(disk));
}

// A compile that crashes ends alone: the caller is told, and the next one makes what the one before it made. (The crash: a file whose bytes are nowhere.)
void TestOwnCompilerCrash() {
    const Folder folder("crash");
    folder.Write("t.c", "int add(int a, int b) { return a + b; }\n");
    folder.Write("bad.c", "#include \"nowhere.h\"\n");
    const void* volatile nowhere = reinterpret_cast<const void*>(static_cast<std::uintptr_t>(16));
    const CbToolFile file{"nowhere.h", nowhere, 64};
    for (const uint32_t compiler : {CB_COMPILER_OWN_16, CB_COMPILER_OWN_32}) {
        const auto good = [&] {
            std::filesystem::remove(folder.path / "t.obj");
            const Said said = Run(folder, {"/c", "/nologo", "/Fot.obj", "t.c"}, [&](CbToolRun& run) { return BdCompileSource(compiler, &run); });
            return said.status == CB_STATUS_SUCCESS && said.exitCode == 0 ? folder.Read("t.obj").size() : 0;
        };
        const std::size_t before = good();
        for (int i = 0; i < 2; ++i) {
            const Said crashed = Run(folder, {"/c", "/nologo", "bad.c"}, [&](CbToolRun& run) {
                run.files = &file;
                run.fileCount = 1;
                return BdCompileSource(compiler, &run);
            });
            EXPECT(crashed.status == CB_STATUS_UNHANDLED_EXCEPTION && !crashed.errors.empty());
            EXPECT(before != 0 && good() == before);
        }
    }
}

// ... and its linker and librarian: a library, a program that uses it, and the exit code of LINK when an object is not there
void TestOwnLinkerAndLibrarian() {
    const Folder folder("own-link");
    folder.Write("a.c", "int twice(int a) { return a * 2; }\n");
    folder.Write("b.c", "int twice(int);\nint start(void) { return twice(21); }\n");
    EXPECT(Compile(folder, {"/c", "/Zl", "a.c", "b.c"}).exitCode == 0);
    const auto tool = [&](uint32_t which, const std::vector<const char*>& arguments) { return Run(folder, arguments, [which](CbToolRun& run) { return BdRunOwnTool(which, &run); }); };
    EXPECT(tool(CB_LIBRARIAN_OWN_32, {"/out:a.lib", "a.obj"}).exitCode == 0 && !folder.Read("a.lib").empty());
    EXPECT(tool(CB_LINKER_OWN_32, {"/entry:start", "/subsystem:console", "/out:b.exe", "b.obj", "a.lib"}).exitCode == 0 && !folder.Read("b.exe").empty());
    folder.Write("d.def", "LIBRARY D\nEXPORTS\n twice @2\n");
    EXPECT(tool(CB_IMPORT_LIBRARIAN_OWN_16, {"d.lib", "d.def"}).exitCode == 0 && folder.Read("d.lib").find("twice") != std::string::npos);
    const Said missing = tool(CB_LINKER_OWN_32, {"none.obj"});
    EXPECT(missing.status == CB_STATUS_SUCCESS && missing.exitCode == 9 && missing.output.find("LNK1104") != std::string::npos);
    EXPECT(tool(1, {"none.obj"}).status == CB_STATUS_INVALID_PARAMETER);
}

// ... and its resource compiler: a script to a .res file, and what is wrong with one
void TestOwnResourceCompiler() {
    const Folder folder("own-rc");
    folder.Write("a.rc", "1 RCDATA { \"bytes\" }\n");
    folder.Write("bad.rc", "\n1 RCDATA FOO\n");
    for (const uint32_t which : {CB_RESOURCE_COMPILER_OWN_16, CB_RESOURCE_COMPILER_OWN_32}) {
        const auto tool = [&](const std::vector<const char*>& arguments) { return Run(folder, arguments, [which](CbToolRun& run) { return BdRunOwnTool(which, &run); }); };
        EXPECT(tool({"-r", "-fo", "t.res", "a.rc"}).exitCode == 0 && folder.Read("t.res").find("bytes") != std::string::npos);
        std::filesystem::remove(folder.path / "t.res");
        const Said refused = tool({"-r", "bad.rc"});
        EXPECT(refused.status == CB_STATUS_SUCCESS && refused.exitCode != 0 && refused.output.find("(2) : error") != std::string::npos);
    }
}

// The assembler for files: an object, and the number of errors as the exit code
void TestAssemblerForFiles() {
    const Folder folder("wasm");
    folder.Write("a.asm", "_TEXT segment\n mov ax, 1234h\n_TEXT ends\n end\n");
    folder.Write("b.asm", "_TEXT segment\n nonsense here\n_TEXT ends\n end\n");
    const auto assemble = [&](const std::vector<const char*>& arguments) { return Run(folder, arguments, [](CbToolRun& run) { return BdRunOwnTool(CB_ASSEMBLER_X86, &run); }); };
    EXPECT(assemble({"-q", "-fo=a.obj", "a.asm"}).exitCode == 0 && folder.Read("a.obj").find("\xB8\x34\x12") != std::string::npos);
    const Said wrong = assemble({"-q", "b.asm"});
    EXPECT(wrong.status == CB_STATUS_SUCCESS && wrong.exitCode == 1 && wrong.errors.find("b.asm(2): Error!") != std::string::npos);
}

struct Assembled {
    Said said;
    std::vector<std::string> asked;
    std::string made;
    bool crash = false;
};

// include `value.inc`: one byte, 0x5A
uint32_t CB_CALL GiveInclude(void* context, const char* name, CbToolFile* file) {
    Assembled& assembled = *static_cast<Assembled*>(context);
    assembled.asked.emplace_back(name);
    if (assembled.crash) {
        volatile int* volatile nowhere = nullptr;
        *nowhere = 1;
    }
    static const char text[] = "db 0x5A\n";
    if (assembled.asked.back().find("value.inc") == std::string::npos) {
        return 0;
    }
    file->bytes = text;
    file->size = sizeof text - 1;
    return 1;
}

void CB_CALL KeepMade(void* context, const CbToolFile* file) {
    static_cast<Assembled*>(context)->made = std::string(file->name) + "=" + std::string(static_cast<const char*>(file->bytes), file->size);
}

Assembled Assemble(const std::string& source, bool crash = false) {
    Assembled assembled;
    assembled.crash = crash;
    const CbToolFile file{"t.asm", source.data(), source.size()};
    CbAssembly assembly{};
    assembly.size = sizeof assembly;
    assembly.files = &file;
    assembly.fileCount = 1;
    assembly.read = GiveInclude;
    assembly.write = KeepMade;
    assembly.context = &assembled;
    const char* const arguments[] = {"-f", "bin", "-o", "t.bin", "t.asm"};
    CbToolRun run{};
    run.size = sizeof run;
    run.argumentCount = 5;
    run.arguments = arguments;
    run.folder = "";
    run.text = Keep;
    run.context = &assembled.said;
    assembled.said.status = BdAssembleSource(&run, &assembly);
    assembled.said.exitCode = run.exitCode;
    return assembled;
}

const char kGood[] = "bits 16\nmov ax, 1234h\n%include \"value.inc\"\n";

void TestAssemble() {
    const Assembled made = Assemble(kGood);
    EXPECT(made.said.status == CB_STATUS_SUCCESS && made.said.exitCode == 0 && made.made == "t.bin=\xB8\x34\x12\x5A");
    const Assembled refused = Assemble("bits 16\nmov ax, nothing\n");
    EXPECT(refused.said.status == CB_STATUS_SUCCESS && refused.said.exitCode == 1 && refused.said.errors.find("t.asm:2") != std::string::npos);
    const Assembled missing = Assemble("%include \"none.inc\"\n");
    EXPECT(missing.said.status == CB_STATUS_SUCCESS && missing.said.exitCode != 0 && missing.asked.size() == 1);
    CbToolRun run{};
    EXPECT(BdAssembleSource(&run, nullptr) == CB_STATUS_INVALID_PARAMETER);
}

void TestAssembleCrash() {
    EXPECT(Assemble(kGood, true).said.status == CB_STATUS_UNHANDLED_EXCEPTION);
    EXPECT(!Assemble(kGood).made.empty());
}

void TestAtTheSameTime() {
    std::atomic<int> right{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t) {
        threads.emplace_back([&right, t] {
            const Folder folder(("thread" + std::to_string(t)).c_str());
            const std::string number = std::to_string(1000 + t);
            folder.Write("t.c", "int f(int a) { return a * " + number + "; }\n");
            std::string first;
            for (int i = 0; i < 10; ++i) {
                const Said said = Compile(folder, {"/c", "/nologo", "/Zl", "/Fot.obj", "t.c"});
                const Said linked =
                    Run(folder, {"option", "quiet", "format", "raw", "bin", "option", "start=_f", "file", "t.obj", "name", "t.bin"},
                        [](CbToolRun& run) { return BdLinkProgram(&run); });
                const std::string made = folder.Read("t.bin");
                if (i == 0) {
                    first = made;
                }
                right += said.exitCode == 0 && linked.exitCode == 0 && !made.empty() && made == first;
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    EXPECT(right == 80);
}

}  // namespace

int RunBuildTests() {
    EXPECT(KeInitialize() == CB_STATUS_SUCCESS);
    TestParameters();
    TestAssemble();
    CbBuildInfo info{};
    info.size = sizeof info;
    EXPECT(BdQueryTools(&info) == CB_STATUS_SUCCESS);
    if (info.isAvailable != 0) {
        EXPECT(std::string(info.ownCompiler).size() == 64);
        EXPECT(std::string(info.ownLinker).size() == 64 && std::string(info.ownAssembler).size() == 64 && std::string(info.ownLinker) != info.ownCompiler);
        TestCompileAndLink();
        TestOwnCompiler();
        TestOwnCompilerFromMemory();
        TestOwnCompilerCrash();
        TestOwnLinkerAndLibrarian();
        TestOwnResourceCompiler();
        TestAssemblerForFiles();
        TestAtTheSameTime();
        TestAssembleCrash();
    }
    EXPECT(KeShutdown() == CB_STATUS_SUCCESS);
    return failures;
}
