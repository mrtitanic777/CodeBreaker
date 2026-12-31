#include "kernel/stfs_mount.h"
#include "gpu/presenter.h"

#include "gpu/d3d12_device.h"
#include "gpu/frame_generator.h"
#include "gpu/host_panel.h"

#include "input.h"
#include "live/client.h"
#include "log.h"
#include "mods.h"
#include "platform/platform.h"
#include "settings.h"
#include "transition/transition.h"

#include <cstdlib>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace gpu
{
    namespace
    {
        constexpr UINT kBackBufferCount = 2;
        constexpr DXGI_FORMAT kFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
        constexpr uint32_t kOutputs = 3; // one being written, one waiting to be shown, one shown

        // Fullscreen triangle sampling the guest output; the viewport does the letterboxing.
        constexpr char kShaderSource[] = R"(
struct Interpolants { float4 position : SV_Position; float2 uv : TEXCOORD0; };
Interpolants VertexMain(uint id : SV_VertexID)
{
    Interpolants o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.position = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}
Texture2D frameTexture : register(t0);
SamplerState frameSampler : register(s0);
cbuffer Picture : register(b0) { float brightness; float alpha; float2 offset; float2 scale; };
float4 PixelMain(Interpolants i) : SV_Target
{
    return float4(frameTexture.Sample(frameSampler, offset + i.uv * scale).rgb * brightness, alpha);
}

// An enlarged picture (console_settings.ini, upscaler): Lanczos over the 4x4 texels around the pixel, drawn out along the
// edge that runs through them, so that slanted edges come out smooth and not as steps. What it gives stays between the
// four nearest texels: no light or dark seams beside an edge.
float4 EnlargeMain(Interpolants i) : SV_Target
{
    int2 size;
    frameTexture.GetDimensions(size.x, size.y);
    const float2 at = i.uv * size - 0.5;
    const int2 base = int2(floor(at));
    const float2 f = at - base;
    float3 c[4][4];
    float l[4][4];
    int x, y;
    [unroll] for (y = 0; y < 4; y++)
        [unroll] for (x = 0; x < 4; x++)
        {
            c[y][x] = frameTexture.Load(int3(clamp(base + int2(x - 1, y - 1), int2(0, 0), size - 1), 0)).rgb;
            l[y][x] = dot(c[y][x], float3(0.299, 0.587, 0.114));
        }
    // The brightness slopes at the four nearest texels: xx, yy and xy of their products, by nearness.
    float3 slopes = 0;
    [unroll] for (y = 1; y < 3; y++)
        [unroll] for (x = 1; x < 3; x++)
        {
            const float2 g = float2(l[y][x + 1] - l[y][x - 1], l[y + 1][x] - l[y - 1][x]);
            slopes += float3(g * g, g.x * g.y) * (x == 1 ? 1 - f.x : f.x) * (y == 1 ? 1 - f.y : f.y);
        }
    // The direction across the edge, and how much of an edge it is: 0 (flat, or slopes every way) to 1.
    const float sum = slopes.x + slopes.y, difference = length(float2(slopes.x - slopes.y, 2 * slopes.z));
    const float edge = sum > 1e-4 ? (difference / sum) * (difference / sum) * saturate(sum * 100) : 0;
    const float angle = difference > 1e-6 ? 0.5 * atan2(2 * slopes.z, slopes.x - slopes.y) : 0;
    const float2 across = float2(cos(angle), sin(angle));
    float3 colour = 0;
    float weights = 0;
    [unroll] for (y = 0; y < 4; y++)
        [unroll] for (x = 0; x < 4; x++)
        {
            const float2 d = float2(x - 1, y - 1) - f;
            const float2 turned = float2(dot(d, across), dot(d, float2(-across.y, across.x)) * lerp(1, 0.5, edge));
            const float r = max(length(turned), 1e-3) * 3.14159265;
            // Lanczos of radius 2, and down to nothing before the texel leaves the 4x4: no jump from pixel to pixel.
            const float2 rim = saturate((2 - abs(d)) * 2);
            const float w = r < 6.2831853 ? 2 * sin(r) * sin(r / 2) / (r * r) * rim.x * rim.y : 0;
            colour += c[y][x] * w;
            weights += w;
        }
    const float3 low = min(min(c[1][1], c[1][2]), min(c[2][1], c[2][2])), high = max(max(c[1][1], c[1][2]), max(c[2][1], c[2][2]));
    return float4(clamp(colour / weights, low, high) * brightness, alpha);
}
)";

        // ---- Guest-output textures, shared by the renderer (writer) and the window (reader) ------------------
        // A texture is Free (may be written), Writing (acquired by the renderer), Pending (complete, not shown yet)
        // or Shown (the window draws it, also for repaints). Released textures remember the window fence value of
        // their last read, which the writer's queue waits for.
        enum class OutputState { kFree, kWriting, kPending, kShown };
        struct Output
        {
            ComPtr<ID3D12Resource> texture;
            uint32_t width = 0, height = 0;
            OutputState state = OutputState::kFree;
            uint64_t releaseValue = 0;     // window fence value after its last read
            ID3D12Fence* doneFence = nullptr;
            uint64_t doneValue = 0;        // written when doneFence reaches this
            uint64_t generation = 0;       // counts its textures: a new one may lie at a freed one's address
        };

        namespace window = platform::window;

        // A flag threads wait for, set until Reset.
        class Signal
        {
        public:
            void Set()
            {
                {
                    std::lock_guard lock(mutex_);
                    set_ = true;
                }
                changed_.notify_all();
            }
            void Reset()
            {
                std::lock_guard lock(mutex_);
                set_ = false;
            }
            bool IsSet()
            {
                std::lock_guard lock(mutex_);
                return set_;
            }
            bool WaitFor(std::chrono::milliseconds timeout)
            {
                std::unique_lock lock(mutex_);
                return changed_.wait_for(lock, timeout, [this] { return set_; });
            }

        private:
            std::mutex mutex_;
            std::condition_variable changed_;
            bool set_ = false;
        };

        std::atomic<bool> g_active = false;
        // FadeToBlack: the picture's brightness goes from 1 to 0 in g_fadeMs from g_fadeStart (steady clock, ns);
        // -1: no fade. It stays black until ClearFade. g_fadeDone is set once black is on the screen.
        std::atomic<int64_t> g_fadeStart = -1;
        std::atomic<int64_t> g_fadeMs = 0;
        Signal g_fadeDone;
        Signal g_firstPresent; // set after the window's first Present (WaitForWindow)
        std::mutex g_outputMutex;
        Output g_outputs[kOutputs]; // a new one wakes the window's thread (window::Wake)

        // Signalled by the window's queue after each draw.
        ID3D12Fence* ReadFence()
        {
            static ID3D12Fence* fence = [] {
                ID3D12Fence* f = nullptr;
                CheckHr(SharedDevice()->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&f)), "presenter CreateFence");
                return f;
            }();
            return fence;
        }

        void WaitForFence(ID3D12Fence* fence, uint64_t value)
        {
            if (fence->GetCompletedValue() < value)
                CheckHr(fence->SetEventOnCompletion(value, nullptr), "SetEventOnCompletion"); // blocks until reached
        }

        class Presenter
        {
        public:
            void Run(uint32_t width, uint32_t height)
            {
                CreateWindowAndDevice(width, height);
                for (;;)
                {
                    window::Pump();
                    if (resizePending_)
                        Resize();
                    bool fullscreen = false;
                    if (host_panel::TakeFullscreenRequest(fullscreen) && fullscreen != window::Fullscreen())
                    {
                        ToggleFullscreen();
                        swallowKeyUp_ = false;
                    }
                    // While fading, a frame per vblank (Present waits for it); else only new frames and repaints.
                    const bool fading = g_fadeStart >= 0 && !g_fadeDone.IsSet();
                    const bool fresh = TakePending();
                    const bool changed = PanelChanged();
                    if (fresh && !fading && RoomBetween())
                    {
                        // The picture between the last frame and this one now, and this one half a frame later.
                        if (Draw(true))
                            due_ = arrived_ + interval_ / 2;
                    }
                    else if (fresh || redrawPending_ || fading || changed || (due_ && Clock::now() >= *due_))
                    {
                        Draw();
                        due_.reset();
                    }
                    redrawPending_ = false;
                    const auto left = due_ ? std::chrono::ceil<std::chrono::milliseconds>(*due_ - Clock::now()).count() : -1;
                    window::Wait(fading ? 0 : due_ ? int(std::max<int64_t>(left, 0)) : -1);
                }
            }

        private:
            using Clock = std::chrono::steady_clock;

            // For a new frame: whether a picture before it fits. It does when the monitor shows about twice as many as the
            // title makes, and only while frames keep coming.
            bool RoomBetween()
            {
                const Clock::time_point now = Clock::now();
                const Clock::duration since = now - arrived_;
                arrived_ = now;
                generating_ = host_panel::FrameGeneration();
                if (!generating_ || since > std::chrono::milliseconds(150))
                {
                    interval_ = {};
                    if (generator_)
                        generator_->Forget();
                    return false;
                }
                interval_ = interval_.count() == 0 ? since : (interval_ * 7 + since) / 8;
                const auto refresh = std::chrono::duration<double>(1 / std::max(1.0, window::DisplayRefreshRate()));
                return interval_ >= refresh * 1.8;
            }

            bool OnEvent(const window::Event& e)
            {
                using window::EventType;
                namespace key = window::key;
                // F11 (or Alt+Enter) switches between the window and borderless full screen (not a key of the
                // game's keyboard controller).
                if (e.type == EventType::kKey && e.down && !e.repeat && !window::Hosted() &&
                    ((e.key == key::kF11 && !e.system) || (e.key == key::kReturn && e.system && e.alt)))
                {
                    ToggleFullscreen();
                    return true;
                }
                if (e.type == EventType::kKey && e.down && !e.repeat && !e.system && (e.key == key::kF2 || e.key == key::kF3))
                {
                    if (e.key == key::kF2)
                        host_panel::Toggle();
                    else
                        host_panel::ToggleFrameRateBar();
                    return true;
                }
                // The commands of the title's mods. (The prompt has the keyboard while it is open, as the panel below.)
                if (e.type == EventType::kKey && e.leftOfOne && !e.system && !e.alt && (host_panel::PromptOpen() || mods::HaveCommands()))
                {
                    if (e.down && !e.repeat)
                    {
                        host_panel::TogglePrompt();
                        swallowCharacter_ = true;
                    }
                    return true;
                }
                if (e.type == EventType::kCharacter && std::exchange(swallowCharacter_, false) && e.character != u'\r')
                    return true; // the opening key's own
                if (host_panel::PromptOpen() && (e.type == EventType::kCharacter || (e.type == EventType::kKey && e.down && !e.system)))
                {
                    if (e.type == EventType::kCharacter)
                        host_panel::PromptCharacter(e.character);
                    else if (e.key == key::kUp)
                        host_panel::PromptPrevious();
                    return true;
                }
                // The open panel has the keyboard; keys that come up still go on, or the title would see them held.
                if (e.type == EventType::kKey && e.down && !e.system && host_panel::Open())
                {
                    constexpr std::pair<int, uint16_t> kPanelKeys[] = { { key::kUp, 0x0001 }, { key::kDown, 0x0002 },
                        { key::kLeft, 0x0004 }, { key::kRight, 0x0008 }, { key::kReturn, 0x1000 }, { key::kSpace, 0x1000 },
                        { key::kEscape, 0x2000 }, { key::kBack, 0x2000 } };
                    for (const auto& [k, button] : kPanelKeys)
                        if (k == e.key && !e.repeat)
                            host_panel::Press(button);
                    return true;
                }
                if (e.type == EventType::kKey && !e.down && (e.key == key::kF11 || e.key == key::kReturn) &&
                    swallowKeyUp_)
                {
                    swallowKeyUp_ = false;
                    return true;
                }
                if (input::HandleWindowEvent(e))
                    return true;
                switch (e.type)
                {
                case EventType::kResized:
                    resizePending_ = true;
                    return true;
                case EventType::kPaint:
                    redrawPending_ = true;
                    return true;
                case EventType::kClose:
                    Log("Window closed");
                    live::SignOutAllForExit(); // the player quits: party seats are given up at once
                    kernel::stfs_mount::WaitForAllWrites(); // content packages still being written back
                    logging::Flush();
                    logging::EndProcess(logging::kEndConsoleOff);
                    return true;
                default:
                    return false;
                }
            }

            // Borderless full screen on the window's monitor; the windowed size and place come back after.
            void ToggleFullscreen()
            {
                swallowKeyUp_ = true;
                window::SetFullscreen(!window::Fullscreen());
                host_panel::SetFullscreenShown(window::Fullscreen());
                Log("Presenter: {}", window::Fullscreen() ? "full screen" : "windowed");
            }

            struct FrameContext
            {
                ComPtr<ID3D12CommandAllocator> allocator;
                uint64_t fenceValue = 0;
                ComPtr<ID3D12Resource> panelUpload; // mapped at panelBytes
                uint8_t* panelBytes = nullptr;
            };

            void CreateWindowAndDevice(uint32_t width, uint32_t height)
            {
                // Started by a dashboard that shows the title in its own window (NATIVE_DASH_HOST_WINDOW = that
                // window's handle, Native Dashboard's games.h): a child filling it, as the console has one screen.
                window::Options options;
                options.width = width;
                options.height = height;
                const char* hostText = std::getenv("NATIVE_DASH_HOST_WINDOW");
                if (hostText && *hostText)
                    options.parent = std::strtoull(hostText, nullptr, 10);
                options.title = options.parent ? "Xbox 360 title" : platform::ProgramPath().stem().string(); // the game's name
                std::string error;
                if (!window::Open(options, [this](const window::Event& e) { return OnEvent(e); }, error))
                    Fatal("Presenter: cannot create the window ({})", error);
                if (!error.empty())
                    Log("Input: {}; mouse look unavailable", error);
                if (options.parent && !window::Hosted())
                    Log("Presenter: NATIVE_DASH_HOST_WINDOW {} is not a window: a window of its own", hostText);
                if (window::Hosted())
                {
                    uint32_t hostWidth = 0, hostHeight = 0;
                    window::ClientSize(hostWidth, hostHeight);
                    Log("Presenter: inside the dashboard's window ({}x{})", hostWidth, hostHeight);
                }
                input::WindowOpened();
                const HWND hwnd = static_cast<HWND>(window::NativeHandle()); // Direct3D 12 is the Windows backend

                ComPtr<IDXGIFactory4> factory;
                CheckHr(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)), "CreateDXGIFactory2");
                device_ = SharedDevice(); // shared with the renderer (d3d12_device.h)
                fence_ = ReadFence();
                D3D12_COMMAND_QUEUE_DESC queueDesc{ D3D12_COMMAND_LIST_TYPE_DIRECT };
                CheckHr(device_->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue_)), "presenter CreateCommandQueue");

                DXGI_SWAP_CHAIN_DESC1 sc{};
                sc.Width = width;
                sc.Height = height;
                sc.Format = kFormat;
                sc.SampleDesc.Count = 1;
                sc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
                sc.BufferCount = kBackBufferCount;
                sc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
                // Without vsync a frame is shown at once, which only a chain made for it can do.
                BOOL tearing = FALSE;
                ComPtr<IDXGIFactory5> factory5;
                if (SUCCEEDED(factory.As(&factory5)) &&
                    SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing))) &&
                    tearing)
                    swapChainFlags_ = DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
                sc.Flags = swapChainFlags_;
                ComPtr<IDXGISwapChain1> swapChain;
                CheckHr(factory->CreateSwapChainForHwnd(queue_.Get(), hwnd, &sc, nullptr, nullptr, &swapChain),
                    "CreateSwapChainForHwnd");
                CheckHr(swapChain.As(&swapChain_), "IDXGISwapChain3");
                factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

                D3D12_DESCRIPTOR_HEAP_DESC rtvDesc{ D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kBackBufferCount };
                CheckHr(device_->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&rtvHeap_)), "presenter RTV heap");
                rtvSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
                D3D12_DESCRIPTOR_HEAP_DESC srvDesc{ D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kOutputs + 2, // (and the panel's and the generator's)
                    D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE };
                CheckHr(device_->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&srvHeap_)), "presenter SRV heap");
                srvSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                CreateBackBufferViews();

                for (FrameContext& f : frames_)
                    CheckHr(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&f.allocator)),
                        "presenter allocator");
                CheckHr(device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, frames_[0].allocator.Get(), nullptr,
                    IID_PPV_ARGS(&list_)), "presenter command list");
                list_->Close();
                CreatePipeline();
                CreatePanel();
                host_panel::Start(Settings().vsync, Settings().upscaler, Settings().frameGeneration, Settings().frameRateBar, Settings().fullscreen, window::Hosted());

                window::Show();
                redrawPending_ = true; // a black frame until the title's first one
                Log("Presenter: window {}x{}", width, height);
                if (Settings().fullscreen)
                {
                    ToggleFullscreen();
                    swallowKeyUp_ = false;
                }
            }

            void CreateBackBufferViews()
            {
                D3D12_CPU_DESCRIPTOR_HANDLE handle = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
                for (UINT i = 0; i < kBackBufferCount; i++)
                {
                    CheckHr(swapChain_->GetBuffer(i, IID_PPV_ARGS(&backBuffers_[i])), "GetBuffer");
                    device_->CreateRenderTargetView(backBuffers_[i].Get(), nullptr, handle);
                    handle.ptr += rtvSize_;
                }
            }

            ComPtr<ID3DBlob> Compile(const char* entry, const char* target)
            {
                ComPtr<ID3DBlob> code, errors;
                if (FAILED(D3DCompile(kShaderSource, sizeof(kShaderSource) - 1, "presenter", nullptr, nullptr, entry,
                        target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors)))
                    Fatal("Presenter: shader {} failed to compile: {}", entry,
                        errors ? static_cast<const char*>(errors->GetBufferPointer()) : "?");
                return code;
            }

            void CreatePipeline()
            {
                D3D12_DESCRIPTOR_RANGE range{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0 };
                D3D12_ROOT_PARAMETER parameters[2]{};
                parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
                parameters[0].DescriptorTable = { 1, &range };
                parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; // cbuffer Picture
                parameters[1].Constants = { 0, 0, 6 };
                parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                D3D12_STATIC_SAMPLER_DESC sampler{};
                sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
                sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
                sampler.MaxLOD = D3D12_FLOAT32_MAX;
                sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
                D3D12_ROOT_SIGNATURE_DESC rs{ 2, parameters, 1, &sampler };
                ComPtr<ID3DBlob> blob, errors;
                CheckHr(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors),
                    "presenter root signature");
                CheckHr(device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                    IID_PPV_ARGS(&rootSignature_)), "presenter CreateRootSignature");

                ComPtr<ID3DBlob> vs = Compile("VertexMain", "vs_5_0"), ps = Compile("PixelMain", "ps_5_0");
                D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
                pso.pRootSignature = rootSignature_.Get();
                pso.VS = { vs->GetBufferPointer(), vs->GetBufferSize() };
                pso.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
                D3D12_RENDER_TARGET_BLEND_DESC& blend = pso.BlendState.RenderTarget[0];
                blend.BlendEnable = TRUE; // the title's picture has alpha 1
                blend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
                blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
                blend.SrcBlendAlpha = D3D12_BLEND_ONE;
                blend.DestBlendAlpha = D3D12_BLEND_ZERO;
                blend.BlendOp = blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
                pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
                pso.SampleMask = UINT_MAX;
                pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
                pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
                pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
                pso.NumRenderTargets = 1;
                pso.RTVFormats[0] = kFormat;
                pso.SampleDesc.Count = 1;
                CheckHr(device_->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&pipeline_)), "presenter pipeline");
                ps = Compile("EnlargeMain", "ps_5_0");
                pso.PS = { ps->GetBufferPointer(), ps->GetBufferSize() };
                CheckHr(device_->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&enlargePipeline_)), "presenter upscaler pipeline");
            }

            // The panel's picture (host_panel.h) and an upload buffer for each frame.
            void CreatePanel()
            {
                D3D12_HEAP_PROPERTIES heap{ D3D12_HEAP_TYPE_DEFAULT };
                const D3D12_RESOURCE_DESC desc{ D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, host_panel::kWidth,
                    host_panel::kHeight, 1, 1, kPanelFormat, { 1, 0 }, D3D12_TEXTURE_LAYOUT_UNKNOWN,
                    D3D12_RESOURCE_FLAG_NONE };
                CheckHr(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON,
                    nullptr, IID_PPV_ARGS(&panel_)), "presenter panel texture");
                UINT64 size = 0;
                device_->GetCopyableFootprints(&desc, 0, 1, 0, &panelFootprint_, nullptr, nullptr, &size);
                heap.Type = D3D12_HEAP_TYPE_UPLOAD;
                const D3D12_RESOURCE_DESC buffer{ D3D12_RESOURCE_DIMENSION_BUFFER, 0, size, 1, 1, 1, DXGI_FORMAT_UNKNOWN,
                    { 1, 0 }, D3D12_TEXTURE_LAYOUT_ROW_MAJOR, D3D12_RESOURCE_FLAG_NONE };
                for (FrameContext& f : frames_)
                {
                    CheckHr(device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &buffer,
                        D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&f.panelUpload)), "presenter panel upload");
                    void* mapped = nullptr;
                    CheckHr(f.panelUpload->Map(0, nullptr, &mapped), "presenter panel Map");
                    f.panelBytes = static_cast<uint8_t*>(mapped);
                }
                D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
                srv.Format = kPanelFormat;
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srv.Texture2D.MipLevels = 1;
                D3D12_CPU_DESCRIPTOR_HANDLE handle = srvHeap_->GetCPUDescriptorHandleForHeapStart();
                handle.ptr += SIZE_T(kOutputs) * srvSize_;
                device_->CreateShaderResourceView(panel_.Get(), &srv, handle);
            }

            // True when the panel or the bar went away, came or looks different: the picture has to be drawn again.
            bool PanelChanged()
            {
                const bool open = host_panel::Open(), bar = host_panel::FrameRateBar();
                const bool prompt = host_panel::PromptOpen();
                const bool changed = open != panelOpen_ || bar != barShown_ || prompt != promptOpen_;
                panelOpen_ = open;
                promptOpen_ = prompt;
                barShown_ = bar;
                if ((open || bar || prompt) && host_panel::Render(panelPixels_))
                    panelUploadPending_ = true;
                return changed || panelUploadPending_;
            }

            // A part of the picture's texture (`offset`, `scale` of it) into a rectangle of the window. The pipeline, the
            // heap and the render target are set.
            void DrawPicture(uint32_t view, float x, float y, float w, float h, float brightness, float alpha = 1,
                             float top = 0, float part = 1)
            {
                const D3D12_VIEWPORT viewport{ x, y, w, h, 0, 1 };
                const D3D12_RECT scissor{ LONG(x), LONG(y), LONG(std::ceil(x + w)), LONG(std::ceil(y + h)) };
                const float constants[6] = { brightness, alpha, 0, top, 1, part };
                D3D12_GPU_DESCRIPTOR_HANDLE table = srvHeap_->GetGPUDescriptorHandleForHeapStart();
                table.ptr += UINT64(view) * srvSize_;
                list_->SetGraphicsRootDescriptorTable(0, table);
                list_->SetGraphicsRoot32BitConstants(1, 6, constants, 0);
                list_->RSSetViewports(1, &viewport);
                list_->RSSetScissorRects(1, &scissor);
                list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                list_->DrawInstanced(3, 1, 0, 0);
            }

            void DrawPanel(FrameContext& frame, float windowW, float windowH, float brightness)
            {
                if (panelUploadPending_)
                {
                    panelUploadPending_ = false;
                    for (uint32_t y = 0; y < host_panel::kHeight; y++)
                        std::memcpy(frame.panelBytes + panelFootprint_.Offset + size_t(y) * panelFootprint_.Footprint.RowPitch,
                                    panelPixels_.data() + size_t(y) * host_panel::kWidth, host_panel::kWidth * 4);
                    Transition(panel_.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
                    D3D12_TEXTURE_COPY_LOCATION to{ panel_.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX };
                    D3D12_TEXTURE_COPY_LOCATION from{ frame.panelUpload.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT };
                    from.PlacedFootprint = panelFootprint_;
                    list_->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
                    Transition(panel_.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
                }
                if (!panelOpen_ && !barShown_ && !promptOpen_)
                    return;
                Transition(panel_.Get(), D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                // As large as in a 720-line picture, whatever the window's size; whole pixels, so the text stays sharp at 1:1.
                const float size = std::max(1.0f, windowH / 720.0f);
                const float w = std::floor(host_panel::kWidth * size), barH = std::floor(host_panel::kBarHeight * size),
                            panelH = std::floor(host_panel::kPanelHeight * size);
                constexpr float kBarPart = float(host_panel::kBarHeight) / float(host_panel::kHeight),
                                kPanelPart = float(host_panel::kPanelHeight) / float(host_panel::kHeight),
                                kPromptPart = float(host_panel::kPromptHeight) / float(host_panel::kHeight);
                if (barShown_)
                    DrawPicture(kOutputs, 12, 12, w, barH, brightness, 0.8f * brightness, 0, kBarPart);
                if (panelOpen_)
                    DrawPicture(kOutputs, std::floor((windowW - w) / 2), std::floor((windowH - panelH) / 2), w, panelH,
                                brightness, 0.95f * brightness, kBarPart, kPanelPart);
                if (promptOpen_)
                {
                    const float promptH = std::floor(host_panel::kPromptHeight * size);
                    DrawPicture(kOutputs, 12, windowH - promptH - 12, w, promptH, brightness, 0.9f * brightness, kBarPart + kPanelPart,
                                kPromptPart);
                }
                Transition(panel_.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
            }

            void Resize()
            {
                resizePending_ = false;
                uint32_t clientWidth = 0, clientHeight = 0;
                window::ClientSize(clientWidth, clientHeight);
                if (clientWidth == 0 || clientHeight == 0)
                    return;
                WaitForFence(fence_, fenceValue_); // the back buffers must be idle (rare: window resizes only)
                for (auto& b : backBuffers_)
                    b.Reset();
                CheckHr(swapChain_->ResizeBuffers(kBackBufferCount, clientWidth, clientHeight, kFormat, swapChainFlags_),
                    "ResizeBuffers");
                CreateBackBufferViews();
                redrawPending_ = true;
            }

            // Takes the newest pending guest output; the one shown before is released with its last read's fence value.
            bool TakePending()
            {
                {
                    std::lock_guard lock(g_outputMutex);
                    int pending = -1;
                    for (uint32_t i = 0; i < kOutputs; i++)
                        if (g_outputs[i].state == OutputState::kPending)
                            pending = int(i);
                    if (pending < 0)
                        return false;
                    if (shown_ >= 0)
                    {
                        g_outputs[shown_].state = OutputState::kFree;
                        g_outputs[shown_].releaseValue = lastRead_[shown_];
                    }
                    Output& o = g_outputs[pending];
                    o.state = OutputState::kShown;
                    shown_ = pending;
                    shownCount_++;
                    shownTexture_ = o.texture;
                    shownGeneration_ = o.generation;
                    shownWidth_ = o.width;
                    shownHeight_ = o.height;
                    doneFence_ = o.doneFence;
                    doneValue_ = o.doneValue;
                }
                // A texture replaced after its release (size change) gets a new view; its old one is no longer read
                // (AcquireGuestOutput waited for the release value before replacing it).
                if (srvGeneration_[shown_] != shownGeneration_)
                {
                    MakeView(shownTexture_.Get(), uint32_t(shown_));
                    srvGeneration_[shown_] = shownGeneration_;
                }
                return true;
            }

            void Transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
            {
                D3D12_RESOURCE_BARRIER barrier{ D3D12_RESOURCE_BARRIER_TYPE_TRANSITION };
                barrier.Transition = { resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after };
                list_->ResourceBarrier(1, &barrier);
            }

            // `between`: the picture before the newest frame instead of it; false when there is none to show yet (the frame is).
            bool Draw(bool between = false)
            {
                uint32_t clientWidth = 0, clientHeight = 0;
                window::ClientSize(clientWidth, clientHeight);
                const float windowW = float(clientWidth), windowH = float(clientHeight);
                if (windowW <= 0 || windowH <= 0)
                {
                    if (g_fadeStart >= 0)
                        g_fadeDone.Set(); // minimized: nothing to fade
                    return false;
                }
                FrameContext& frame = frames_[frameIndex_];
                frameIndex_ = (frameIndex_ + 1) % kBackBufferCount;
                WaitForFence(fence_, frame.fenceValue); // its allocator's previous commands (normally long finished)
                const UINT index = swapChain_->GetCurrentBackBufferIndex();
                CheckHr(frame.allocator->Reset(), "presenter allocator Reset");
                CheckHr(list_->Reset(frame.allocator.Get(), pipeline_.Get()), "presenter list Reset");
                // The generator has every frame, also those shown without a picture before them.
                if (generating_ && shown_ >= 0 && taken_ != shownCount_)
                {
                    taken_ = shownCount_;
                    between = TakeForGenerator(between);
                    list_->SetPipelineState(pipeline_.Get()); // (the generator's compute shader was set)
                }
                else
                    between = false;
                Transition(backBuffers_[index].Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
                D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
                rtv.ptr += SIZE_T(index) * rtvSize_;
                const float black[4] = { 0, 0, 0, 1 };
                list_->ClearRenderTargetView(rtv, black, 0, nullptr);
                // No frame from the title yet: black.
                ID3D12Resource* texture = between ? generator_->Between() : shown_ >= 0 ? shownTexture_.Get() : nullptr;
                const float brightness = Brightness();
                list_->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
                list_->SetGraphicsRootSignature(rootSignature_.Get());
                ID3D12DescriptorHeap* heaps[] = { srvHeap_.Get() };
                list_->SetDescriptorHeaps(1, heaps);
                if (texture)
                {
                    Transition(texture, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
                    // Letterbox: the largest rectangle with the display's aspect ratio. The console's scaler stretches
                    // the front buffer to the display mode whatever its size (Pacific Rim draws 1024x720 for a 1280x720
                    // display), so the frame's own ratio is not the picture's.
                    const ConsoleSettings& display = Settings();
                    const float aspect = display.videoWidth && display.videoHeight
                        ? float(display.videoWidth) / float(display.videoHeight) : float(shownWidth_) / float(shownHeight_);
                    const float w = std::min(windowW, windowH * aspect), h = w / aspect;
                    const bool enlarge = host_panel::Upscaler() && w >= float(shownWidth_) && h >= float(shownHeight_) &&
                                         (w > float(shownWidth_) || h > float(shownHeight_));
                    if (enlarge)
                        list_->SetPipelineState(enlargePipeline_.Get());
                    DrawPicture(between ? kBetweenView : uint32_t(shown_), (windowW - w) / 2, (windowH - h) / 2, w, h, brightness);
                    if (enlarge)
                        list_->SetPipelineState(pipeline_.Get());
                    Transition(texture, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
                }
                DrawPanel(frame, windowW, windowH, brightness);
                Transition(backBuffers_[index].Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
                CheckHr(list_->Close(), "presenter list Close");
                if (texture)
                    CheckHr(queue_->Wait(doneFence_, doneValue_), "presenter queue Wait"); // the renderer finished it
                ID3D12CommandList* lists[] = { list_.Get() };
                queue_->ExecuteCommandLists(1, lists);
                CheckHr(queue_->Signal(fence_, ++fenceValue_), "presenter Signal");
                frame.fenceValue = fenceValue_;
                if (shown_ >= 0)
                    lastRead_[shown_] = fenceValue_;
                // (a fade is timed by the monitor's refresh either way)
                const bool wait = swapChainFlags_ == 0 || g_fadeStart >= 0 || host_panel::Vsync();
                const HRESULT hr = wait ? swapChain_->Present(1, 0) : swapChain_->Present(0, DXGI_PRESENT_ALLOW_TEARING);
                if (FAILED(hr))
                    Fatal("Presenter: Present failed (HRESULT {:08X}, device removed reason {:08X})", uint32_t(hr),
                        uint32_t(device_->GetDeviceRemovedReason()));
                g_firstPresent.Set();
                // A process that started this one covers the screen until its boot animation is ready
                // (system/transition).
                if (texture)
                    transition::FramePresented();
                // The fade is done once a black frame is on the screen (the second Present after it returns).
                blackPresents_ = brightness == 0.0f ? blackPresents_ + 1 : 0;
                if (blackPresents_ == 2)
                    g_fadeDone.Set();
                return between;
            }

            // The newest frame to the generator, in the open list; true when the picture before it is wanted and made.
            bool TakeForGenerator(bool between)
            {
                if (!generator_)
                    generator_.emplace(device_);
                if (!generator_->Fits(shownWidth_, shownHeight_))
                {
                    WaitForFence(fence_, fenceValue_); // its textures must be idle
                    generator_->Resize(shownWidth_, shownHeight_);
                    MakeView(generator_->Between(), kBetweenView);
                    Log("Presenter: pictures between frames ({}x{})", shownWidth_, shownHeight_);
                }
                return generator_->Take(list_.Get(), shownTexture_.Get(), between);
            }

            void MakeView(ID3D12Resource* texture, uint32_t slot)
            {
                D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
                srv.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
                srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                srv.Texture2D.MipLevels = 1;
                D3D12_CPU_DESCRIPTOR_HANDLE handle = srvHeap_->GetCPUDescriptorHandleForHeapStart();
                handle.ptr += SIZE_T(slot) * srvSize_;
                device_->CreateShaderResourceView(texture, &srv, handle);
            }

            static float Brightness()
            {
                const int64_t start = g_fadeStart;
                if (start < 0)
                    return 1.0f;
                const int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                    std::chrono::steady_clock::now().time_since_epoch()).count();
                const float t = std::clamp(float(now - start) / (float(std::max<int64_t>(g_fadeMs, 1)) * 1e6f), 0.0f, 1.0f);
                return 1.0f - t * t * (3.0f - 2.0f * t); // smooth start and end
            }

            // Pictures between frames
            static constexpr uint32_t kBetweenView = kOutputs + 1;
            std::optional<FrameGenerator> generator_;
            bool generating_ = false;
            uint64_t shownCount_ = 0, taken_ = 0; // frames taken from the title; the last one the generator has
            Clock::time_point arrived_{};
            Clock::duration interval_{};          // between the title's frames, smoothed
            std::optional<Clock::time_point> due_; // the frame whose picture before it is on the screen now

            int blackPresents_ = 0;
            ID3D12Device* device_ = nullptr;
            ComPtr<ID3D12CommandQueue> queue_;
            ComPtr<IDXGISwapChain3> swapChain_;
            ComPtr<ID3D12DescriptorHeap> rtvHeap_, srvHeap_;
            UINT rtvSize_ = 0, srvSize_ = 0;
            ComPtr<ID3D12Resource> backBuffers_[kBackBufferCount];
            FrameContext frames_[kBackBufferCount];
            uint32_t frameIndex_ = 0;
            ComPtr<ID3D12GraphicsCommandList> list_;
            ID3D12Fence* fence_ = nullptr;
            uint64_t fenceValue_ = 0;
            ComPtr<ID3D12RootSignature> rootSignature_;
            ComPtr<ID3D12PipelineState> pipeline_, enlargePipeline_;

            int shown_ = -1;
            ComPtr<ID3D12Resource> shownTexture_;
            uint32_t shownWidth_ = 0, shownHeight_ = 0;
            ID3D12Fence* doneFence_ = nullptr;
            uint64_t doneValue_ = 0;
            uint64_t lastRead_[kOutputs] = {};
            uint64_t srvGeneration_[kOutputs] = {}; // the generation of the texture each output's view was made for (0: none)
            uint64_t shownGeneration_ = 0;
            UINT swapChainFlags_ = 0;
            static constexpr DXGI_FORMAT kPanelFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
            ComPtr<ID3D12Resource> panel_; // COMMON between uses
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT panelFootprint_{};
            std::vector<uint32_t> panelPixels_;
            bool panelUploadPending_ = false, panelOpen_ = false, barShown_ = false, promptOpen_ = false;
            bool swallowCharacter_ = false;
            bool resizePending_ = false;
            bool redrawPending_ = false;
            bool swallowKeyUp_ = false;
        };
    }

    void StartPresenter(uint32_t width, uint32_t height)
    {
        const char* headless = std::getenv("CB_HEADLESS");
        if (headless && headless[0] == '1')
        {
            Log("Presenter: headless (CB_HEADLESS=1)");
            return;
        }
        g_active = true;
        std::thread([width, height] { Presenter().Run(width, height); }).detach();
    }

    bool PresenterActive()
    {
        return g_active;
    }

    void WaitForWindow(std::chrono::milliseconds timeout)
    {
        if (!g_active)
            return;
        const auto start = std::chrono::steady_clock::now();
        const bool ready = g_firstPresent.WaitFor(timeout);
        Log("Presenter: window ready after {} ms{}", std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count(), ready ? "" : " (timed out)");
    }

    void FadeToBlack(std::chrono::milliseconds duration)
    {
        if (!g_active)
            return;
        g_fadeDone.Reset();
        g_fadeMs = std::max<int64_t>(duration.count(), 1);
        g_fadeStart = std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        window::Wake();
        if (!g_fadeDone.WaitFor(duration + std::chrono::milliseconds(2000)))
            Log("Presenter: the fade to black did not reach the screen in time");
    }

    void ClearFade()
    {
        if (!g_active)
            return;
        g_fadeStart = -1;
        window::Wake();
    }

    GuestOutput AcquireGuestOutput(uint32_t width, uint32_t height)
    {
        std::lock_guard lock(g_outputMutex);
        int chosen = -1;
        for (uint32_t i = 0; i < kOutputs; i++)
            if (g_outputs[i].state == OutputState::kFree &&
                (chosen < 0 || g_outputs[i].releaseValue < g_outputs[chosen].releaseValue))
                chosen = int(i);
        if (chosen < 0)
            Fatal("Presenter: no free guest-output texture (a previous one was acquired and never submitted)");
        Output& o = g_outputs[chosen];
        if (!o.texture || o.width != width || o.height != height)
        {
            WaitForFence(ReadFence(), o.releaseValue); // the window no longer reads the old texture
            D3D12_HEAP_PROPERTIES heap{ D3D12_HEAP_TYPE_DEFAULT };
            D3D12_RESOURCE_DESC desc{ D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, width, height, 1, 1,
                DXGI_FORMAT_R10G10B10A2_TYPELESS, { 1, 0 }, D3D12_TEXTURE_LAYOUT_UNKNOWN,
                D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS };
            o.texture.Reset();
            CheckHr(SharedDevice()->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON,
                nullptr, IID_PPV_ARGS(&o.texture)), "guest output texture");
            o.width = width;
            o.height = height;
            ++o.generation;
        }
        o.state = OutputState::kWriting;
        return { uint32_t(chosen), o.texture.Get(), ReadFence(), o.releaseValue };
    }

    void SubmitGuestOutput(uint32_t index, ID3D12Fence* fence, uint64_t value)
    {
        {
            std::lock_guard lock(g_outputMutex);
            Output& o = g_outputs[index];
            if (o.state != OutputState::kWriting)
                Fatal("Presenter: guest output {} submitted without being acquired", index);
            for (Output& other : g_outputs)
                if (other.state == OutputState::kPending)
                    other.state = OutputState::kFree; // never shown; its last read is unchanged
            o.state = g_active ? OutputState::kPending : OutputState::kFree;
            o.doneFence = fence;
            o.doneValue = value;
        }
        if (g_active)
        {
            host_panel::CountFrame();
            window::Wake();
        }
    }
}
