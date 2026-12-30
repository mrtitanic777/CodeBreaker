#pragma once

#include <cstdint>

#include <d3d12.h>
#include <wrl/client.h>

namespace gpu
{
    // Pictures between a title's own (console_settings.ini frame_generation): what moved from one frame to the next is
    // found by comparing blocks of the two, and the picture halfway is put together from both, moved half the way each.
    // Compute shaders on the presenter's queue; the generator keeps its own copies of the last two frames.
    class FrameGenerator
    {
    public:
        explicit FrameGenerator(ID3D12Device* device) : device_(device) {}

        // Whether frames of this size need Resize first. It frees the textures: none may be in use.
        bool Fits(uint32_t width, uint32_t height) const { return width == width_ && height == height_; }
        void Resize(uint32_t width, uint32_t height);
        // Records the taking of the title's next frame (R10G10B10A2, in the COMMON state before and after) and, when
        // `between` and there was one before it, the making of the picture between the two: true then. It sets a compute root
        // signature, the descriptor heap and a compute pipeline: the caller sets its own again before it draws.
        bool Take(ID3D12GraphicsCommandList* list, ID3D12Resource* frame, bool between);
        // The next frame has none before it (after a pause).
        void Forget() { frames_ = 0; }
        // The picture between, R10G10B10A2_UNORM, in the COMMON state.
        ID3D12Resource* Between() const { return between_.resource.Get(); }

    private:
        static constexpr uint32_t kLevels = 4, kBlock = 8;
        struct Texture
        {
            Microsoft::WRL::ComPtr<ID3D12Resource> resource;
            DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
            D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
        };
        struct Views
        {
            D3D12_GPU_DESCRIPTOR_HANDLE table{}; // 5 textures to read, then the one to write
        };
        void CreatePipelines();
        Texture Create(uint32_t width, uint32_t height, DXGI_FORMAT format, const wchar_t* name);
        Views Bind(const Texture* before, const Texture* after, const Texture* vectors, const Texture* colourBefore,
                   const Texture* colourAfter, const Texture& out);
        void To(ID3D12GraphicsCommandList* list, Texture& texture, D3D12_RESOURCE_STATES state);
        void Run(ID3D12GraphicsCommandList* list, ID3D12PipelineState* pipeline, const Views& views, uint32_t level, uint32_t groupsX,
                 uint32_t groupsY);

        ID3D12Device* device_;
        uint32_t width_ = 0, height_ = 0;
        uint64_t frames_ = 0; // taken since the last Forget
        uint32_t newest_ = 0;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> rootSignature_;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> shrink_, match_, median_, blend_;
        Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap_;
        uint32_t views_ = 0;
        Texture colour_[2], brightness_[2][kLevels], vectors_[kLevels], smooth_, between_;
        Views shrinkViews_[2][kLevels], matchViews_[2][kLevels], medianViews_, blendViews_[2]; // [the newest frame's copy]
    };

    // CB_SHADER_TEST: a made-up scene whose picture halfway is known. The number of failures.
    int TestFrameGenerator();
}
