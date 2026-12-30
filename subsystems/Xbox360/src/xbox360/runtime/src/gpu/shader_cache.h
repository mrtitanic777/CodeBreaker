#pragma once

#include "gpu/ucode.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace gpu
{
    // A shader as loaded by IM_LOAD / IM_LOAD_IMMEDIATE, identified by the hash of its microcode (the title compiles
    // some shaders at run time and D3D patches vertex fetches per declaration, so content is the only stable key).
    struct Shader
    {
        ucode::Stage stage;
        uint64_t hash;
        std::vector<uint32_t> words;  // host order
        ucode::Analysis analysis;
        std::string disassembly;
    };

    // The shader with these microcode words, analysed on first sight. Undefined encodings are fatal (after the
    // shader is dumped). CB_GPU_DUMP_SHADERS=1 writes every new shader to analysis/shaders/<stage>_<hash>.{bin,txt}
    // (or to the directory named by the variable). Called from the command-processor thread only.
    const Shader* LoadShader(ucode::Stage stage, std::vector<uint32_t> words);

    size_t ShaderCount();

    struct TranslationOptions;
    struct TextureBinding;
    struct SamplerBinding;

    // A translated and compiled shader: host bytecode and the texture/sampler bindings it declares.
    struct HostShader
    {
        std::vector<uint8_t> bytecode;
        std::vector<TextureBinding> textures;
        std::vector<SamplerBinding> samplers;
    };

    // `shader` translated with `options` (shader_translator.h), compiled on first use and cached. A shader that does not
    // translate or compile has no bytecode (logged; the HLSL is dumped next to the shader dumps), and draws skip it. The reference stays valid for the process lifetime.
    const HostShader& CompiledShader(const Shader& shader, const TranslationOptions& options);
    // Non-blocking: the compiled shader if it is ready, else nullptr (it is queued for the compile workers; the draw
    // that needs it is skipped meanwhile). CB_ASYNC_SHADERS=0: compiles at once, never nullptr (pixel-exact tests).
    const HostShader* TryCompiledShader(const Shader& shader, const TranslationOptions& options);
    // Queues the compile without waiting (the command processor's first look at a draw's shaders).
    void RequestCompiledShader(const Shader& shader, const TranslationOptions& options);
    // Whether draws are left out until their shaders are compiled (CB_ASYNC_SHADERS).
    bool AsyncShaders();
    size_t CompiledShaderCount();
    // Waits until most (nine in ten) of the shaders the compile workers have now are built, at most `ms` milliseconds.
    void WaitForMostShaders(uint32_t ms);
    // Every (shader, options) compiled is listed in shader_cache/manifest.bin (this PC's own cache; CB_SHADER_CACHE=0:
    // none). At start-up, before the boot animation, PrefetchShaders queues them all for the compile workers, so a
    // draw seldom waits for a compile (an update that changes the translated HLSL recompiles them here, in the
    // background, instead of stuttering at each first draw).
    void PrefetchShaders();
    // Waits until every shader PrefetchShaders queued is compiled (start-up: nothing plays before, so no first draw
    // waits for a compile and the boot animation's picture keeps up with its sound).
    void WaitForPrefetchedShaders();

    // Compiles ahead of time, into shader_cache/, the pixel shaders found in the title itself, so that their first draws
    // only read them. In `image` (the title's program in memory): on a thread of its own, whenever the compile workers have
    // nothing that a draw waits for. (A vertex shader is rewritten by the title's D3D for each vertex declaration it is used
    // with: what a file holds is not what is drawn.)
    void CompileShadersAhead(const uint8_t* image, size_t size);
    // CB_BUILD_SHADERS=1, or a file or folder: those of the image and of every file there (1: the title's own folder), now,
    // with every processor at low priority; goes on where an earlier run stopped. Files are searched as they are: a tool that
    // unpacks a title's archives can write the shaders it finds, one after another, to a file. Returns the number that failed.
    int BuildShaders(const uint8_t* image, size_t size, const std::filesystem::path& files);
}
