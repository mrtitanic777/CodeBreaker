#pragma once

#include <stdexcept>

// Xenos microcode -> HLSL (SM 5.1) translation (analysis/xenos/03a-03c, 04, 05a). Semantics follow the spec exactly:
// legacy multiply, compare-select min/max, explicit denormal flushing, per-invocation predication; anything the
// translator does not implement stops with a Fatal naming the shader and instruction.
//
// Bindings (one root signature for all stages):
//   b0 system constants (XeSystemConstants below), b1 512 float constants, b2 bool + loop constants,
//   b3 fetch constants (raw register dwords 0x4800-0x48BF),
//   t0 guest physical memory (ByteAddressBuffer, 512 MiB),
//   t<n> in space1 = 1D/2D texture binding n (see TranslatedShader::textures), s<n> = sampler binding n.
//   Pixel shaders for drawing (TranslationOptions::outputMerger) also use b4 (OutputMergerConstants) and u0 (the
//   EDRAM, a rasterizer-ordered byte-address buffer); they have no render-target outputs.

#include "gpu/output_merger.h"
#include "gpu/shader_cache.h"

#include <cstdint>
#include <string>
#include <vector>

namespace gpu
{
    // Denormal float bits read as zero with the sign kept (03c §1), as hlsl_library.cpp xe_flush. Translated shaders
    // expect the float constants (b1) uploaded through this: they read constants without a flush.
    inline void FlushDenormals(uint32_t* words, size_t count)
    {
        for (size_t i = 0; i < count; i++)
            if ((words[i] & 0x7F800000u) == 0)
                words[i] &= 0x80000000u;
    }

    // The same while copying: `out` may be write-combined upload memory, which must not be read back (slow).
    inline void CopyFlushingDenormals(uint32_t* out, const uint32_t* in, size_t count)
    {
        for (size_t i = 0; i < count; i++)
        {
            const uint32_t w = in[i];
            out[i] = (w & 0x7F800000u) == 0 ? w & 0x80000000u : w;
        }
    }

    extern const char* const kXenosHlslLibrary;

    // Layout of cbuffer XeSystemConstants (b0) in hlsl_library.cpp.
    struct XeSystemConstants
    {
        uint32_t flags;               // XE_SYS_VTX_* (PA_CL_VTE_CNTL formats)
        uint32_t vertexIndexOffset;   // VGT_INDX_OFFSET
        uint32_t minVertexIndex;      // VGT_MIN_VTX_INDX
        uint32_t maxVertexIndex;      // VGT_MAX_VTX_INDX
        uint32_t indexAddress;        // physical byte address of the index buffer
        uint32_t indexFormat;         // 0 auto (the host vertex id is the index), 1 16-bit, 2 32-bit
        uint32_t indexEndian;         // VGT_DMA_SIZE.swap_mode
        uint32_t pad0;
        uint32_t vsConstantBase, vsConstantCount, psConstantBase, psConstantCount;
        float ndcScale[4];
        float ndcOffset[4];
        float clipPlanes[6][4];
        uint32_t clipPlaneMask;
        uint32_t interpolatorCount;
        uint32_t paramGenFlags;       // bit 0: polygon (faceness valid), bit 1: point, bit 2: line
        uint32_t zero;                // always 0: initial register values the compiler cannot constant-fold
        // Point lists: xy = sprite diameter in guest pixels (PA_SU_POINT_SIZE), zw = host NDC radius per pixel of
        // diameter (the point-list geometry shader).
        float pointSize[4];
    };
    static_assert(sizeof(XeSystemConstants) == 13 * 16);

    struct TranslationOptions
    {
        uint32_t registerCount = 64;      // SQ_PROGRAM_CNTL VsMaxReg/PsMaxReg + 1
        // Pixel shaders.
        bool paramGen = false;            // SQ_PROGRAM_CNTL.ParamGen
        uint32_t paramGenRegister = 0;    // SQ_CONTEXT_MISC.ParamGenPos
        uint32_t flatInterpolators = 0;   // SQ_INTERPOLATOR_CNTL.ParamShade
        uint32_t centroidInterpolators = 0;
        // Point-list draws: the input has the geometry shader's sprite coordinates (TEXCOORD16) right after the
        // position, and PsParamGen's ZW are those coordinates.
        bool pointSprite = false;
        // Test entry point (compute shader over a buffer of register states) instead of a VS/PS.
        bool computeHarness = false;
        // Pixel shaders: write through the EDRAM output merger for this key (else plain SV_Target outputs, used only
        // to check that a shader compiles).
        bool useOutputMerger = false;
        OutputMergerKey outputMerger;
        // Plain-output pixel shaders drawn to host render targets (renderer.cpp "Host render targets"): RB_COLORCONTROL
        // bits 0-3 (AlphaFunc | AlphaTestEnable << 3), tested on colour 0's alpha before the outputs (discard).
        uint32_t alphaTest = 0;
        // Vertex shaders of tessellated draws (VGT_OUTPUT_PATH_CNTL path 1): the shader runs as a host domain shader
        // on the tessellator's points. 1: a quad list's patches -- r0.xy the point's (u, v), r0.z the index of corner 0
        // and r1.xyz those of corners 1-3 (corner 0 at (0,0), 1 at (1,0), 2 at (1,1), 3 at (0,1)), as a tessellated
        // vertex shader reads them (TRON's interpolates its corners with those weights).
        uint32_t domain = 0;
        // Fetch constants (bit tf) that a tfetch3D reads while the constant describes a 2D texture (the instruction is
        // "3D or stacked"; a 2D texture sampled by it uses X and Y): the fetch is translated as a 2D fetch.
        uint32_t volumeAs2D = 0;
        // Shaders with memory export (eA, eM0-eM4). A vertex shader becomes a compute shader that runs the program once per
        // vertex and stores the exports; a pixel shader or a tessellated vertex shader stores them (u2) while it draws.
        // Without it the exports are computed and left out (the draw itself, which rasterizes).
        bool memoryExport = false;

        auto operator<=>(const TranslationOptions&) const = default;
    };

    struct TextureBinding
    {
        uint32_t fetchConstant;           // tf#
        uint32_t dimension;               // 0 1D, 1 2D, 3 cube
    };

    struct SamplerBinding
    {
        uint32_t fetchConstant;
        // Instruction overrides (3 = use the fetch constant; aniso 7 = use the fetch constant).
        uint32_t magFilter, minFilter, mipFilter, anisoFilter;
        bool operator==(const SamplerBinding&) const = default;
    };

    struct TranslatedShader
    {
        std::string hlsl;
        std::vector<TextureBinding> textures;
        std::vector<SamplerBinding> samplers;
    };

    // Bytes of one element of a memory export format (GPUCOLORFORMAT), 0 for one that cannot be exported.
    uint32_t MemoryExportElementBytes(uint32_t format);

    // Compute-harness I/O layout: per test case, r0-r7 (8 x float4), then (ps, p0, a0, killed), then the first color
    // (PS) / interpolator (VS) export. Inputs are read from the same layout.
    constexpr uint32_t kHarnessRegisters = 8;
    constexpr uint32_t kHarnessCaseBytes = (kHarnessRegisters + 2) * 16;

    // A shader using something the translator does not implement: TranslateShader throws this (after
    // gpu::Unsupported logs it; with CB_GPU_STRICT=1 it stops instead).
    struct TranslationUnsupported : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };
    TranslatedShader TranslateShader(const Shader& shader, const TranslationOptions& options);

    // D3DCompile with IEEE strictness; returns false and the compiler output on failure.
    // The bytecode of an earlier CompileHlsl of the same input, from shader_cache/; false when it is not there.
    bool ReadCompiledHlsl(const std::string& source, const char* target, std::vector<uint8_t>& bytecode);
    bool CompileHlsl(const std::string& source, const char* target, const char* name, std::vector<uint8_t>& bytecode,
                     std::string& errors);
}
