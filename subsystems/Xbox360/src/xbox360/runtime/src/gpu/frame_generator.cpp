#include "gpu/frame_generator.h"

#include "gpu/d3d12_device.h"
#include "log.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace gpu
{
    namespace
    {
        const char kShaderSource[] = R"(
cbuffer Step : register(b0)
{
    int2 size;   // of the pictures at this level
    int level;   // 0: full size, each further one half as large
    int levels;
};
Texture2D<float> before : register(t0); // brightness
Texture2D<float> after : register(t1);
Texture2D<float2> vectors : register(t2); // each 8x8 block's way from the frame before to the one after, in full-size pixels
Texture2D<float4> colourBefore : register(t3);
Texture2D<float4> colourAfter : register(t4);
SamplerState linearClamp : register(s0);

RWTexture2D<float> shrunk : register(u0);
[numthreads(8, 8, 1)]
void ShrinkMain(int2 at : SV_DispatchThreadID)
{
    if (any(at >= size))
        return;
    if (level == 0)
        shrunk[at] = dot(colourAfter.Load(int3(at, 0)).rgb, float3(0.299, 0.587, 0.114));
    else
        shrunk[at] = after.SampleLevel(linearClamp, (at + 0.5) / size, 0); // the middle of four
}

RWTexture2D<float2> found : register(u0);

// How little the 12x12 texels around `centre` (of the picture halfway) look alike in the two frames, each half of `way` off.
float Difference(float2 centre, float2 way)
{
    float sum = 0;
    [loop] for (int y = 0; y < 8; y++)
        [loop] for (int x = 0; x < 8; x++)
        {
            const float2 p = centre + float2(x, y) * 1.5 - 5.25;
            sum += abs(before.SampleLevel(linearClamp, (p - way * 0.5) / size, 0) - after.SampleLevel(linearClamp, (p + way * 0.5) / size, 0));
        }
    return sum / 64;
}

[numthreads(8, 8, 1)]
void MatchMain(int2 block : SV_DispatchThreadID)
{
    if (any(block * 8 >= size))
        return;
    const float2 centre = block * 8 + 4;
    const float unit = 1 << level;
    float2 best = 0;
    float least = Difference(centre, 0) - 0.002; // still, unless something is clearly better
    float2 way;
    float d;
    int x, y;
    if (level == levels - 1)
    {
        [loop] for (y = -12; y <= 12; y++)
            [loop] for (x = -12; x <= 12; x++)
            {
                way = float2(x, y);
                d = Difference(centre, way) + 0.0004 * length(way);
                if (d < least)
                {
                    least = d;
                    best = way;
                }
            }
    }
    else
    {
        // What the larger blocks here and beside found.
        int2 count;
        vectors.GetDimensions(count.x, count.y);
        [loop] for (y = -1; y <= 1; y++)
            [loop] for (x = -1; x <= 1; x++)
            {
                way = vectors.Load(int3(clamp(block / 2 + int2(x, y), int2(0, 0), count - 1), 0)) / unit;
                d = Difference(centre, way) + (x != 0 || y != 0 ? 0.0005 : 0);
                if (d < least)
                {
                    least = d;
                    best = way;
                }
            }
    }
    float reach = 1;
    [loop] for (int turn = 0; turn < (level == 0 ? 3 : 2); turn++)
    {
        const float2 around = best;
        [loop] for (y = -1; y <= 1; y++)
            [loop] for (x = -1; x <= 1; x++)
            {
                way = around + float2(x, y) * reach;
                d = Difference(centre, way);
                if (d < least)
                {
                    least = d;
                    best = way;
                }
            }
        reach *= 0.5;
    }
    found[block] = best * unit;
}

// Of a block's vector and its neighbours', the one the others are nearest to.
[numthreads(8, 8, 1)]
void MedianMain(int2 block : SV_DispatchThreadID)
{
    int2 count;
    vectors.GetDimensions(count.x, count.y);
    if (any(block >= count))
        return;
    float2 v[9];
    int i, j;
    [unroll] for (i = 0; i < 9; i++)
        v[i] = vectors.Load(int3(clamp(block + int2(i % 3 - 1, i / 3 - 1), int2(0, 0), count - 1), 0));
    float least = 1e9;
    float2 best = v[4];
    [unroll] for (i = 0; i < 9; i++)
    {
        float sum = i == 4 ? -0.01 : 0;
        [unroll] for (j = 0; j < 9; j++)
            sum += abs(v[i].x - v[j].x) + abs(v[i].y - v[j].y);
        if (sum < least)
        {
            least = sum;
            best = v[i];
        }
    }
    found[block] = best;
}

RWTexture2D<unorm float4> between : register(u0);

float Near(float2 p, float2 way)
{
    float sum = 0;
    [unroll] for (int y = -1; y <= 1; y++)
        [unroll] for (int x = -1; x <= 1; x++)
        {
            const float2 q = p + float2(x, y);
            sum += abs(before.SampleLevel(linearClamp, (q - way * 0.5) / size, 0) - after.SampleLevel(linearClamp, (q + way * 0.5) / size, 0));
        }
    return sum / 9;
}

[numthreads(8, 8, 1)]
void BlendMain(int2 at : SV_DispatchThreadID)
{
    if (any(at >= size))
        return;
    int2 count;
    vectors.GetDimensions(count.x, count.y);
    const float2 p = at + 0.5;
    // The four nearest blocks' vectors, and none at all (text and icons over a moving scene): each counts by its nearness and by
    // how well the two frames agree along it here.
    const float2 grid = p / 8 - 0.5;
    const int2 corner = int2(floor(grid));
    const float2 f = grid - corner;
    float3 colour = 0;
    float weights = 0, least = 1e9;
    [loop] for (int i = 0; i < 5; i++)
    {
        const int2 o = int2(i & 1, i >> 1);
        const float2 way = i < 4 ? vectors.Load(int3(clamp(corner + o, int2(0, 0), count - 1), 0)) : float2(0, 0);
        const float nearness = i < 4 ? (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) + 0.02 : 0.25;
        const float difference = Near(p, way);
        const float2 from = (p - way * 0.5) / size, to = (p + way * 0.5) / size;
        // Past the picture's edge in one frame: the other has it.
        const float3 a = colourBefore.SampleLevel(linearClamp, from, 0).rgb, b = colourAfter.SampleLevel(linearClamp, to, 0).rgb;
        const bool noFrom = any(from < 0) || any(from > 1), noTo = any(to < 0) || any(to > 1);
        const float weight = nearness * exp(-60 * difference) + 1e-6;
        colour += weight * (noFrom && !noTo ? b : noTo && !noFrom ? a : (a + b) * 0.5);
        weights += weight;
        least = min(least, difference);
    }
    // Nothing fits (another scene): the frame after it, not a mixture.
    const float3 after0 = colourAfter.Load(int3(at, 0)).rgb;
    between[at] = float4(lerp(colour / weights, after0, saturate((least - 0.15) * 10)), 1);
}
)";

        void Barrier(ID3D12GraphicsCommandList* list, ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
        {
            D3D12_RESOURCE_BARRIER barrier{ D3D12_RESOURCE_BARRIER_TYPE_TRANSITION };
            barrier.Transition = { resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after };
            list->ResourceBarrier(1, &barrier);
        }

        constexpr uint32_t kReads = 5, kPerTable = kReads + 1, kTables = 32;
    }

    void FrameGenerator::CreatePipelines()
    {
        D3D12_DESCRIPTOR_RANGE ranges[2] = { { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kReads, 0, 0, 0 },
                                             { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, kReads } };
        D3D12_ROOT_PARAMETER parameters[2]{};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[0].DescriptorTable = { 2, ranges };
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        parameters[1].Constants = { 0, 0, 4 };
        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        const D3D12_ROOT_SIGNATURE_DESC desc{ 2, parameters, 1, &sampler };
        ComPtr<ID3DBlob> blob, errors;
        CheckHr(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors), "frame generator root signature");
        CheckHr(device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rootSignature_)),
                "frame generator CreateRootSignature");
        const auto make = [&](const char* entry, ComPtr<ID3D12PipelineState>& pipeline) {
            ComPtr<ID3DBlob> code;
            if (FAILED(D3DCompile(kShaderSource, sizeof(kShaderSource) - 1, "frame_generator", nullptr, nullptr, entry, "cs_5_0",
                                  D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors)))
                Fatal("Frame generator: shader {} failed to compile: {}", entry,
                      errors ? static_cast<const char*>(errors->GetBufferPointer()) : "?");
            D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};
            pso.pRootSignature = rootSignature_.Get();
            pso.CS = { code->GetBufferPointer(), code->GetBufferSize() };
            CheckHr(device_->CreateComputePipelineState(&pso, IID_PPV_ARGS(&pipeline)), "frame generator pipeline");
        };
        make("ShrinkMain", shrink_);
        make("MatchMain", match_);
        make("MedianMain", median_);
        make("BlendMain", blend_);
        const D3D12_DESCRIPTOR_HEAP_DESC heap{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kTables * kPerTable,
                                               D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE };
        CheckHr(device_->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&heap_)), "frame generator descriptor heap");
    }

    FrameGenerator::Texture FrameGenerator::Create(uint32_t width, uint32_t height, DXGI_FORMAT format, const wchar_t* name)
    {
        Texture t;
        t.format = format;
        const D3D12_HEAP_PROPERTIES heap{ D3D12_HEAP_TYPE_DEFAULT };
        const D3D12_RESOURCE_DESC desc{ D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, width, height, 1, 1, format, { 1, 0 },
                                        D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS };
        CheckHr(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr,
                                                 IID_PPV_ARGS(&t.resource)), "frame generator texture");
        t.resource->SetName(name);
        return t;
    }

    FrameGenerator::Views FrameGenerator::Bind(const Texture* before, const Texture* after, const Texture* vectors,
                                               const Texture* colourBefore, const Texture* colourAfter, const Texture& out)
    {
        const UINT step = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        D3D12_CPU_DESCRIPTOR_HANDLE cpu = heap_->GetCPUDescriptorHandleForHeapStart();
        cpu.ptr += SIZE_T(views_) * kPerTable * step;
        Views views;
        views.table = heap_->GetGPUDescriptorHandleForHeapStart();
        views.table.ptr += UINT64(views_) * kPerTable * step;
        views_++;
        constexpr DXGI_FORMAT kFormats[kReads] = { DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R16G16_FLOAT,
                                                   DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_R10G10B10A2_UNORM };
        const Texture* const reads[kReads] = { before, after, vectors, colourBefore, colourAfter };
        for (uint32_t i = 0; i < kReads; i++, cpu.ptr += step)
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
            srv.Format = kFormats[i];
            srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srv.Texture2D.MipLevels = 1;
            device_->CreateShaderResourceView(reads[i] ? reads[i]->resource.Get() : nullptr, &srv, cpu);
        }
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.Format = out.format;
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        device_->CreateUnorderedAccessView(out.resource.Get(), nullptr, &uav, cpu);
        return views;
    }

    void FrameGenerator::Resize(uint32_t width, uint32_t height)
    {
        if (!rootSignature_)
            CreatePipelines();
        width_ = width;
        height_ = height;
        frames_ = 0;
        newest_ = 0;
        views_ = 0;
        for (Texture& t : colour_)
            t = Create(width, height, DXGI_FORMAT_R10G10B10A2_UNORM, L"frame generator frame");
        between_ = Create(width, height, DXGI_FORMAT_R10G10B10A2_UNORM, L"frame generator picture between");
        for (uint32_t l = 0; l < kLevels; l++)
        {
            const uint32_t w = std::max(1u, width >> l), h = std::max(1u, height >> l);
            for (auto& frame : brightness_)
                frame[l] = Create(w, h, DXGI_FORMAT_R16_FLOAT, L"frame generator brightness");
            vectors_[l] = Create((w + kBlock - 1) / kBlock, (h + kBlock - 1) / kBlock, DXGI_FORMAT_R16G16_FLOAT, L"frame generator vectors");
        }
        smooth_ = Create((width + kBlock - 1) / kBlock, (height + kBlock - 1) / kBlock, DXGI_FORMAT_R16G16_FLOAT, L"frame generator vectors");
        for (uint32_t n = 0; n < 2; n++)
        {
            const uint32_t o = 1 - n;
            for (uint32_t l = 0; l < kLevels; l++)
            {
                shrinkViews_[n][l] = Bind(nullptr, l ? &brightness_[n][l - 1] : nullptr, nullptr, nullptr, &colour_[n], brightness_[n][l]);
                matchViews_[n][l] = Bind(&brightness_[o][l], &brightness_[n][l], l + 1 < kLevels ? &vectors_[l + 1] : nullptr, nullptr,
                                         nullptr, vectors_[l]);
            }
            blendViews_[n] = Bind(&brightness_[o][0], &brightness_[n][0], &smooth_, &colour_[o], &colour_[n], between_);
        }
        medianViews_ = Bind(nullptr, nullptr, &vectors_[0], nullptr, nullptr, smooth_);
    }

    void FrameGenerator::To(ID3D12GraphicsCommandList* list, Texture& texture, D3D12_RESOURCE_STATES state)
    {
        if (texture.state != state)
            Barrier(list, texture.resource.Get(), texture.state, state);
        texture.state = state;
    }

    void FrameGenerator::Run(ID3D12GraphicsCommandList* list, ID3D12PipelineState* pipeline, const Views& views, uint32_t level,
                             uint32_t groupsX, uint32_t groupsY)
    {
        const uint32_t constants[4] = { std::max(1u, width_ >> level), std::max(1u, height_ >> level), level, kLevels };
        list->SetPipelineState(pipeline);
        list->SetComputeRootDescriptorTable(0, views.table);
        list->SetComputeRoot32BitConstants(1, 4, constants, 0);
        list->Dispatch(groupsX, groupsY, 1);
    }

    bool FrameGenerator::Take(ID3D12GraphicsCommandList* list, ID3D12Resource* frame, bool between)
    {
        constexpr D3D12_RESOURCE_STATES kRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, kWrite = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        const uint32_t n = newest_ = 1 - newest_, o = 1 - n;
        Barrier(list, frame, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
        To(list, colour_[n], D3D12_RESOURCE_STATE_COPY_DEST);
        list->CopyResource(colour_[n].resource.Get(), frame);
        Barrier(list, frame, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
        To(list, colour_[n], kRead);

        ID3D12DescriptorHeap* heaps[] = { heap_.Get() };
        list->SetDescriptorHeaps(1, heaps);
        list->SetComputeRootSignature(rootSignature_.Get());
        const auto groups = [](uint32_t pixels, uint32_t each) { return (pixels + each - 1) / each; };
        for (uint32_t l = 0; l < kLevels; l++)
        {
            To(list, brightness_[n][l], kWrite);
            Run(list, shrink_.Get(), shrinkViews_[n][l], l, groups(std::max(1u, width_ >> l), 8), groups(std::max(1u, height_ >> l), 8));
            To(list, brightness_[n][l], kRead);
        }
        if (++frames_ < 2 || !between)
            return false;
        for (uint32_t l = kLevels; l-- > 0;)
        {
            To(list, brightness_[o][l], kRead);
            To(list, vectors_[l], kWrite);
            Run(list, match_.Get(), matchViews_[n][l], l, groups(std::max(1u, width_ >> l), 64), groups(std::max(1u, height_ >> l), 64));
            To(list, vectors_[l], kRead);
        }
        To(list, smooth_, kWrite);
        Run(list, median_.Get(), medianViews_, 0, groups(width_, 64), groups(height_, 64));
        To(list, smooth_, kRead);
        To(list, colour_[o], kRead);
        To(list, between_, kWrite);
        Run(list, blend_.Get(), blendViews_[n], 0, groups(width_, 8), groups(height_, 8));
        To(list, between_, D3D12_RESOURCE_STATE_COMMON);
        return true;
    }

    int TestFrameGenerator()
    {
        constexpr uint32_t kWidth = 640, kHeight = 360;
        // A background that passes by, a box that goes the other way in front of it, and a still sign on top; t: 0 to 1.
        const auto noise = [](float x, float y, float seed) {
            const auto at = [seed](int i, int j) {
                uint32_t h = uint32_t(i) * 374761393u + uint32_t(j) * 668265263u + uint32_t(seed * 1000) * 2246822519u;
                h = (h ^ (h >> 13)) * 1274126177u;
                return float((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
            };
            float sum = 0;
            for (const auto [step, part] : { std::pair(23.0f, 0.5f), std::pair(7.0f, 0.3f), std::pair(3.0f, 0.2f) })
            {
                const float u = x / step, v = y / step;
                const int i = int(std::floor(u)), j = int(std::floor(v));
                const float a = u - float(i), b = v - float(j);
                sum += part * ((at(i, j) * (1 - a) + at(i + 1, j) * a) * (1 - b) + (at(i, j + 1) * (1 - a) + at(i + 1, j + 1) * a) * b);
            }
            return sum;
        };
        const auto scene = [&](float t, int which) {
            std::vector<uint32_t> pixels(size_t(kWidth) * kHeight);
            for (uint32_t y = 0; y < kHeight; y++)
                for (uint32_t x = 0; x < kWidth; x++)
                {
                    const float bx = float(x) - 300 + 26 * t, by = float(y) - 140 - 8 * t;
                    float r, g, b;
                    if (x >= 20 && x < 120 && y >= 20 && y < 50)
                        r = g = b = ((x / 5 + y / 5) & 1) ? 1.0f : 0.0f;
                    else if (which == 0 && bx >= 0 && bx < 130 && by >= 0 && by < 90)
                        r = noise(bx, by, 5), g = 0.3f * r, b = 1 - r;
                    else
                        r = noise(float(x) + 14 * t + 900.0f * float(which), float(y) - 6 * t, 2), g = 0.5f + 0.5f * r, b = 0.2f + 0.5f * r;
                    const auto ten = [](float c) { return uint32_t(std::clamp(c, 0.0f, 1.0f) * 1023 + 0.5f); };
                    pixels[size_t(y) * kWidth + x] = ten(r) | ten(g) << 10 | ten(b) << 20 | 3u << 30;
                }
            return pixels;
        };

        ID3D12Device* const device = SharedDevice();
        ComPtr<ID3D12CommandQueue> queue;
        const D3D12_COMMAND_QUEUE_DESC queueDesc{ D3D12_COMMAND_LIST_TYPE_DIRECT };
        CheckHr(device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue)), "frame generator test queue");
        ComPtr<ID3D12CommandAllocator> allocator;
        CheckHr(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "frame generator test allocator");
        ComPtr<ID3D12GraphicsCommandList> list;
        CheckHr(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr, IID_PPV_ARGS(&list)),
                "frame generator test list");
        ComPtr<ID3D12Fence> fence;
        CheckHr(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "frame generator test fence");
        const D3D12_HEAP_PROPERTIES heap{ D3D12_HEAP_TYPE_DEFAULT };
        const D3D12_RESOURCE_DESC desc{ D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, kWidth, kHeight, 1, 1, DXGI_FORMAT_R10G10B10A2_TYPELESS,
                                        { 1, 0 }, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS };
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        UINT64 bytes = 0;
        device->GetCopyableFootprints(&desc, 0, 1, 0, &footprint, nullptr, nullptr, &bytes);
        footprint.Footprint.Format = DXGI_FORMAT_R10G10B10A2_UNORM;

        FrameGenerator generator(device);
        generator.Resize(kWidth, kHeight);
        uint64_t value = 0;
        // The generator's picture between the last frame and `pixels`, or nothing.
        const auto take = [&](const std::vector<uint32_t>& pixels) {
            ComPtr<ID3D12Resource> frame, upload, readback;
            CheckHr(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                    IID_PPV_ARGS(&frame)), "frame generator test frame");
            upload.Attach(CreateBuffer(bytes, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_FLAG_NONE, "frame generator test upload"));
            readback.Attach(CreateBuffer(bytes, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_FLAG_NONE, "frame generator test readback"));
            uint8_t* mapped = nullptr;
            CheckHr(upload->Map(0, nullptr, reinterpret_cast<void**>(&mapped)), "Map");
            for (uint32_t y = 0; y < kHeight; y++)
                std::memcpy(mapped + size_t(y) * footprint.Footprint.RowPitch, pixels.data() + size_t(y) * kWidth, kWidth * 4);
            upload->Unmap(0, nullptr);
            D3D12_TEXTURE_COPY_LOCATION to{ frame.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX },
                from{ upload.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT };
            from.PlacedFootprint = footprint;
            list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
            Barrier(list.Get(), frame.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
            const bool made = generator.Take(list.Get(), frame.Get(), true);
            if (made)
            {
                Barrier(list.Get(), generator.Between(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
                D3D12_TEXTURE_COPY_LOCATION source{ generator.Between(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX },
                    target{ readback.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT };
                target.PlacedFootprint = footprint;
                list->CopyTextureRegion(&target, 0, 0, 0, &source, nullptr);
                Barrier(list.Get(), generator.Between(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
            }
            CheckHr(list->Close(), "frame generator test Close");
            ID3D12CommandList* lists[] = { list.Get() };
            queue->ExecuteCommandLists(1, lists);
            CheckHr(queue->Signal(fence.Get(), ++value), "Signal");
            CheckHr(fence->SetEventOnCompletion(value, nullptr), "SetEventOnCompletion");
            CheckHr(allocator->Reset(), "frame generator test allocator Reset");
            CheckHr(list->Reset(allocator.Get(), nullptr), "frame generator test list Reset");
            std::vector<uint32_t> result;
            if (made)
            {
                result.resize(size_t(kWidth) * kHeight);
                CheckHr(readback->Map(0, nullptr, reinterpret_cast<void**>(&mapped)), "Map");
                for (uint32_t y = 0; y < kHeight; y++)
                    std::memcpy(result.data() + size_t(y) * kWidth, mapped + size_t(y) * footprint.Footprint.RowPitch, kWidth * 4);
                readback->Unmap(0, nullptr);
            }
            return result;
        };
        // Pixels a tenth or more off in a colour, in a hundred.
        const auto wrong = [](const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
            size_t n = 0;
            for (size_t i = 0; i < a.size(); i++)
            {
                int most = 0;
                for (int c = 0; c < 30; c += 10)
                    most = std::max(most, std::abs(int(a[i] >> c & 1023) - int(b[i] >> c & 1023)));
                n += most > 102;
            }
            return 100.0 * double(n) / double(a.size());
        };

        int failures = 0;
        const auto expect = [&](const char* what, double value, double most) {
            if (value > most)
            {
                Log("Frame generator test: FAILED: {}: {:.2f} % of the pixels are wrong, more than {} %", what, value, most);
                failures++;
            }
        };
        const std::vector<uint32_t> first = scene(0, 0), middle = scene(0.5f, 0), second = scene(1, 0), other = scene(0, 1);
        if (!take(first).empty())
        {
            Log("Frame generator test: FAILED: a picture between with only one frame");
            failures++;
        }
        const std::vector<uint32_t> moving = take(second), back = take(first), still = take(first), cut = take(other);
        if (moving.empty() || back.empty() || still.empty() || cut.empty())
        {
            Log("Frame generator test: FAILED: no picture between two frames");
            return failures + 1;
        }
        const double before = wrong(first, middle), made = wrong(moving, middle);
        expect("moving", made, 3);
        expect("moving back", wrong(back, middle), 3);
        expect("still", wrong(still, first), 0);
        expect("another scene", wrong(cut, other), 50);
        // The still sign, whatever passes behind it.
        size_t sign = 0;
        for (uint32_t y = 22; y < 48; y++)
            for (uint32_t x = 22; x < 118; x++)
                sign += std::abs(int(moving[size_t(y) * kWidth + x] & 1023) - int(middle[size_t(y) * kWidth + x] & 1023)) > 102;
        expect("the sign", 100.0 * double(sign) / (26 * 96), 1);
        Log("Frame generator test: {:.2f} % of the pixels are wrong between two frames ({:.0f} % when the first one stays), {:.0f} % at a "
            "change of scene, {} failures", made, before, wrong(cut, other), failures);
        return failures;
    }
}
