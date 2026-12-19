#pragma once

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

enum class DisplayMode : UINT { Combined, Color, UV };

class Renderer
{
public:
    Renderer(HWND window, UINT width, UINT height, bool useWarp);
    void resize(UINT width, UINT height);
    void render(float yaw, float pitch, DisplayMode mode, const char* capturePath = nullptr);

private:
    template<typename T> using ComPtr = Microsoft::WRL::ComPtr<T>;
    static constexpr UINT bufferCount = 2;
    static constexpr DXGI_FORMAT colorFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
    static constexpr DXGI_FORMAT depthFormat = DXGI_FORMAT_D32_FLOAT;

    void createTargets();
    void createPipeline();
    void createGeometry();
    void createTexture();
    void submitAndWait(bool present);
    D3D12_CPU_DESCRIPTOR_HANDLE renderTarget(UINT index) const;

    UINT width_;
    UINT height_;
    ComPtr<ID3D12Device> device_;
    ComPtr<ID3D12CommandQueue> queue_;
    ComPtr<ID3D12CommandAllocator> allocator_;
    ComPtr<ID3D12GraphicsCommandList> list_;
    ComPtr<ID3D12Fence> fence_;
    UINT64 fenceValue_ = 0;

    ComPtr<IDXGISwapChain3> swapChain_;
    ComPtr<ID3D12DescriptorHeap> rtvHeap_;
    ComPtr<ID3D12DescriptorHeap> dsvHeap_;
    ComPtr<ID3D12Resource> targets_[bufferCount];
    ComPtr<ID3D12Resource> depth_;

    ComPtr<ID3D12RootSignature> rootSignature_;
    ComPtr<ID3D12PipelineState> pipeline_;
    ComPtr<ID3D12Resource> vertices_;
    ComPtr<ID3D12Resource> indices_;
    D3D12_VERTEX_BUFFER_VIEW vertexView_{};
    D3D12_INDEX_BUFFER_VIEW indexView_{};
    ComPtr<ID3D12DescriptorHeap> srvHeap_;
    ComPtr<ID3D12Resource> texture_;
};
