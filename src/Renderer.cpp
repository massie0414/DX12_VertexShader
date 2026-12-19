#include "Renderer.h"
#include "Cube.h"

// FxCompile がビルド時に生成するバイトコード。
#include "VertexShader.h"
#include "PixelShader.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>

using Microsoft::WRL::ComPtr;
using namespace DirectX;

namespace
{
    void check(HRESULT hr, const char* operation)
    {
        if (FAILED(hr))
        {
            char message[256];
            std::snprintf(message, sizeof(message), "%s failed (HRESULT 0x%08lX)", operation,
                          static_cast<unsigned long>(hr));
            throw std::runtime_error(message);
        }
    }

    ComPtr<ID3D12DescriptorHeap> makeHeap(ID3D12Device* device, D3D12_DESCRIPTOR_HEAP_TYPE type,
                                          UINT count, bool shaderVisible = false)
    {
        D3D12_DESCRIPTOR_HEAP_DESC desc{};
        desc.Type = type;
        desc.NumDescriptors = count;
        desc.Flags = shaderVisible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE
                                   : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        ComPtr<ID3D12DescriptorHeap> heap;
        check(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&heap)), "CreateDescriptorHeap");
        return heap;
    }

    ComPtr<ID3D12Resource> makeResource(ID3D12Device* device, D3D12_HEAP_TYPE type,
                                       const D3D12_RESOURCE_DESC& desc, D3D12_RESOURCE_STATES state,
                                       const D3D12_CLEAR_VALUE* clear = nullptr)
    {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = type;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        ComPtr<ID3D12Resource> result;
        check(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, clear,
                                              IID_PPV_ARGS(&result)), "CreateCommittedResource");
        return result;
    }

    D3D12_RESOURCE_DESC bufferDesc(UINT64 bytes)
    {
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = bytes;
        desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        return desc;
    }

    D3D12_RESOURCE_DESC textureDesc(UINT width, UINT height, DXGI_FORMAT format)
    {
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.Format = format;
        desc.SampleDesc.Count = 1;
        return desc;
    }

    ComPtr<ID3D12Resource> upload(ID3D12Device* device, const void* data, size_t bytes)
    {
        auto resource = makeResource(device, D3D12_HEAP_TYPE_UPLOAD, bufferDesc(bytes),
                                     D3D12_RESOURCE_STATE_GENERIC_READ);
        const D3D12_RANGE noRead{0, 0};
        void* mapped = nullptr;
        check(resource->Map(0, &noRead, &mapped), "Map upload buffer");
        std::memcpy(mapped, data, bytes);
        resource->Unmap(0, nullptr);
        return resource;
    }

    void transition(ID3D12GraphicsCommandList* list, ID3D12Resource* resource,
                    D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
    {
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
        list->ResourceBarrier(1, &barrier);
    }

    void saveBitmap(const char* path, ID3D12Resource* readback, const D3D12_SUBRESOURCE_FOOTPRINT& image)
    {
        // BGRA のバックバッファを上から順に書き出し、行末のパディングを除く。
        BITMAPINFOHEADER info{};
        info.biSize = sizeof(info);
        info.biWidth = static_cast<LONG>(image.Width);
        info.biHeight = -static_cast<LONG>(image.Height);
        info.biPlanes = 1;
        info.biBitCount = 32;
        BITMAPFILEHEADER header{};
        header.bfType = 0x4D42;
        header.bfOffBits = sizeof(header) + sizeof(info);
        header.bfSize = header.bfOffBits + image.Width * image.Height * 4;

        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(&header), sizeof(header));
        file.write(reinterpret_cast<const char*>(&info), sizeof(info));
        void* mapped = nullptr;
        check(readback->Map(0, nullptr, &mapped), "Map readback buffer");
        for (UINT y = 0; y < image.Height; ++y)
            file.write(static_cast<const char*>(mapped) + y * image.RowPitch, image.Width * 4);
        const D3D12_RANGE noWrite{0, 0};
        readback->Unmap(0, &noWrite);
        file.close();
        if (!file)
            throw std::runtime_error("Cannot write capture file");
    }
}

Renderer::Renderer(HWND window, UINT width, UINT height, bool useWarp)
    : width_(width), height_(height)
{
#ifdef _DEBUG
    ComPtr<ID3D12Debug> debug;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug))))
        debug->EnableDebugLayer();
#endif

    ComPtr<IDXGIFactory4> factory;
    check(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)), "CreateDXGIFactory2");
    constexpr auto level = D3D_FEATURE_LEVEL_11_0;
    if (useWarp || FAILED(D3D12CreateDevice(nullptr, level, IID_PPV_ARGS(&device_))))
    {
        ComPtr<IDXGIAdapter> warp;
        check(factory->EnumWarpAdapter(IID_PPV_ARGS(&warp)), "EnumWarpAdapter");
        check(D3D12CreateDevice(warp.Get(), level, IID_PPV_ARGS(&device_)), "D3D12CreateDevice (WARP)");
    }

#ifdef _DEBUG
    ComPtr<ID3D12InfoQueue1> messages;
    if (SUCCEEDED(device_.As(&messages)))
    {
        DWORD cookie;
        messages->RegisterMessageCallback(
            [](D3D12_MESSAGE_CATEGORY, D3D12_MESSAGE_SEVERITY severity, D3D12_MESSAGE_ID id,
               LPCSTR description, void*) {
                if (severity <= D3D12_MESSAGE_SEVERITY_WARNING)
                    std::fprintf(stderr, "D3D12 #%d: %s\n", id, description);
            }, D3D12_MESSAGE_CALLBACK_FLAG_NONE, nullptr, &cookie);
    }
#endif

    D3D12_COMMAND_QUEUE_DESC queueDesc{};
    queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    check(device_->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&queue_)), "CreateCommandQueue");
    check(device_->CreateCommandAllocator(queueDesc.Type, IID_PPV_ARGS(&allocator_)), "CreateCommandAllocator");
    check(device_->CreateCommandList(0, queueDesc.Type, allocator_.Get(), nullptr, IID_PPV_ARGS(&list_)),
          "CreateCommandList");
    check(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)), "CreateFence");

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = width_;
    desc.Height = height_;
    desc.Format = colorFormat;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = bufferCount;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> chain;
    check(factory->CreateSwapChainForHwnd(queue_.Get(), window, &desc, nullptr, nullptr, &chain),
          "CreateSwapChainForHwnd");
    check(chain.As(&swapChain_), "Query IDXGISwapChain3");
    check(factory->MakeWindowAssociation(window, DXGI_MWA_NO_ALT_ENTER), "MakeWindowAssociation");

    rtvHeap_ = makeHeap(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, bufferCount);
    dsvHeap_ = makeHeap(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1);
    srvHeap_ = makeHeap(device_.Get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, true);
    createTargets();
    createPipeline();
    createGeometry();
    createTexture();
}

D3D12_CPU_DESCRIPTOR_HANDLE Renderer::renderTarget(UINT index) const
{
    auto handle = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += SIZE_T(index) * device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    return handle;
}

void Renderer::createTargets()
{
    for (UINT i = 0; i < bufferCount; ++i)
    {
        check(swapChain_->GetBuffer(i, IID_PPV_ARGS(&targets_[i])), "GetBuffer");
        device_->CreateRenderTargetView(targets_[i].Get(), nullptr, renderTarget(i));
    }

    auto desc = textureDesc(width_, height_, depthFormat);
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_CLEAR_VALUE clear{};
    clear.Format = depthFormat;
    clear.DepthStencil.Depth = 1.0f;
    depth_ = makeResource(device_.Get(), D3D12_HEAP_TYPE_DEFAULT, desc,
                          D3D12_RESOURCE_STATE_DEPTH_WRITE, &clear);
    device_->CreateDepthStencilView(depth_.Get(), nullptr, dsvHeap_->GetCPUDescriptorHandleForHeapStart());
}

void Renderer::resize(UINT width, UINT height)
{
    if (width == width_ && height == height_)
        return;

    // 各フレーム末尾で GPU の処理が完了しているので、ここで解放できる。
    for (auto& target : targets_)
        target.Reset();
    depth_.Reset();
    check(swapChain_->ResizeBuffers(bufferCount, width, height, colorFormat, 0), "ResizeBuffers");
    width_ = width;
    height_ = height;
    createTargets();
}

void Renderer::createPipeline()
{
    // ルート引数 0 = 変換行列、1 = 表示モード、2 = テクスチャの SRV。
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    D3D12_ROOT_PARAMETER params[3]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants = {0, 0, 16};
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants = {1, 0, 1};
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[2].DescriptorTable = {1, &range};
    params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

    D3D12_ROOT_SIGNATURE_DESC signature{};
    signature.NumParameters = static_cast<UINT>(std::size(params));
    signature.pParameters = params;
    signature.NumStaticSamplers = 1;
    signature.pStaticSamplers = &sampler;
    signature.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ComPtr<ID3DBlob> blob, errors;
    HRESULT hr = D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &errors);
    if (errors)
        OutputDebugStringA(static_cast<const char*>(errors->GetBufferPointer()));
    check(hr, "D3D12SerializeRootSignature");
    check(device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                      IID_PPV_ARGS(&rootSignature_)), "CreateRootSignature");

    // Cube::Vertex の各メンバーを VertexInput のセマンティクスに対応させる。
    const D3D12_INPUT_ELEMENT_DESC layout[] =
    {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Cube::Vertex, position),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(Cube::Vertex, color),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(Cube::Vertex, uv),
         D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}
    };

    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = rootSignature_.Get();
    pso.InputLayout = {layout, static_cast<UINT>(std::size(layout))};
    pso.VS = {g_VertexShader, sizeof(g_VertexShader)};
    pso.PS = {g_PixelShader, sizeof(g_PixelShader)};
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_BACK;
    pso.RasterizerState.DepthClipEnable = TRUE;
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.DepthStencilState.DepthEnable = TRUE;
    pso.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pso.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    pso.SampleMask = UINT_MAX;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1;
    pso.RTVFormats[0] = colorFormat;
    pso.DSVFormat = depthFormat;
    pso.SampleDesc.Count = 1;
    check(device_->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&pipeline_)),
          "CreateGraphicsPipelineState");
}

void Renderer::createGeometry()
{
    vertices_ = upload(device_.Get(), Cube::vertices, sizeof(Cube::vertices));
    indices_ = upload(device_.Get(), Cube::indices, sizeof(Cube::indices));
    vertexView_ = {vertices_->GetGPUVirtualAddress(), sizeof(Cube::vertices), sizeof(Cube::Vertex)};
    indexView_ = {indices_->GetGPUVirtualAddress(), sizeof(Cube::indices), DXGI_FORMAT_R16_UINT};
}

void Renderer::createTexture()
{
    // R8 で 1 行 256 バイトにすると、コピー時の行アラインメントを満たす。
    constexpr UINT side = 256;
    static_assert(side % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT == 0);
    BYTE pixels[side * side];
    for (UINT y = 0; y < side; ++y)
        for (UINT x = 0; x < side; ++x)
            pixels[y * side + x] = ((x / 32 + y / 32) % 2 == 0) ? 255 : 185;

    auto staging = upload(device_.Get(), pixels, sizeof(pixels));
    auto desc = textureDesc(side, side, DXGI_FORMAT_R8_UNORM);
    texture_ = makeResource(device_.Get(), D3D12_HEAP_TYPE_DEFAULT, desc, D3D12_RESOURCE_STATE_COPY_DEST);
    D3D12_TEXTURE_COPY_LOCATION source{};
    source.pResource = staging.Get();
    source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    source.PlacedFootprint.Footprint = {desc.Format, side, side, 1, side};
    D3D12_TEXTURE_COPY_LOCATION destination{};
    destination.pResource = texture_.Get();
    destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    list_->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
    transition(list_.Get(), texture_.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
               D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    submitAndWait(false);
    device_->CreateShaderResourceView(texture_.Get(), nullptr, srvHeap_->GetCPUDescriptorHandleForHeapStart());
}

void Renderer::submitAndWait(bool present)
{
    check(list_->Close(), "Close");
    ID3D12CommandList* lists[] = {list_.Get()};
    queue_->ExecuteCommandLists(1, lists);
    // Present もキューを使うので、リサイズや終了時の解放に備えてフェンスより先に呼ぶ。
    const HRESULT result = present ? swapChain_->Present(1, 0) : S_OK;
    check(queue_->Signal(fence_.Get(), ++fenceValue_), "Signal");
    // イベントに nullptr を指定すると、GPU が指定値に達するまで呼び出し元が待機する。
    check(fence_->SetEventOnCompletion(fenceValue_, nullptr), "SetEventOnCompletion");
    if (fence_->GetCompletedValue() == UINT64_MAX)
        check(device_->GetDeviceRemovedReason(), "Device removed");
    check(result, "Present");
}

void Renderer::render(float yaw, float pitch, DisplayMode mode, const char* capturePath)
{
    // DirectXMath の行ベクトル規約に合わせ、HLSL でも row_major を使う。
    const float aspect = static_cast<float>(width_) / height_;
    const float fovY = 2.0f * std::atan(std::tan(XM_PI / 8.0f) / std::min(1.0f, aspect));
    const XMMATRIX world = XMMatrixRotationY(yaw) * XMMatrixRotationX(pitch);
    const XMMATRIX view = XMMatrixLookAtLH(XMVectorSet(0, 0, -5.6f, 1), XMVectorZero(),
                                          XMVectorSet(0, 1, 0, 0));
    const XMMATRIX projection = XMMatrixPerspectiveFovLH(fovY, aspect, 0.1f, 100.0f);
    XMFLOAT4X4 worldViewProjection;
    XMStoreFloat4x4(&worldViewProjection, world * view * projection);

    check(allocator_->Reset(), "Reset allocator");
    check(list_->Reset(allocator_.Get(), pipeline_.Get()), "Reset command list");
    const UINT index = swapChain_->GetCurrentBackBufferIndex();
    auto* target = targets_[index].Get();
    transition(list_.Get(), target, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);

    const D3D12_VIEWPORT viewport{0, 0, float(width_), float(height_), 0, 1};
    const D3D12_RECT scissor{0, 0, LONG(width_), LONG(height_)};
    list_->RSSetViewports(1, &viewport);
    list_->RSSetScissorRects(1, &scissor);
    const auto rtv = renderTarget(index);
    const auto dsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
    const float background[] = {0.045f, 0.065f, 0.125f, 1};
    list_->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
    list_->ClearRenderTargetView(rtv, background, 0, nullptr);
    list_->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);

    list_->SetGraphicsRootSignature(rootSignature_.Get());
    list_->SetGraphicsRoot32BitConstants(0, 16, &worldViewProjection, 0);
    list_->SetGraphicsRoot32BitConstant(1, static_cast<UINT>(mode), 0);
    ID3D12DescriptorHeap* heaps[] = {srvHeap_.Get()};
    list_->SetDescriptorHeaps(1, heaps);
    list_->SetGraphicsRootDescriptorTable(2, srvHeap_->GetGPUDescriptorHandleForHeapStart());

    list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    list_->IASetVertexBuffers(0, 1, &vertexView_);
    list_->IASetIndexBuffer(&indexView_);
    list_->DrawIndexedInstanced(static_cast<UINT>(std::size(Cube::indices)), 1, 0, 0, 0);

    // --capture 時だけ、表示前のバックバッファを CPU に読み戻す。
    ComPtr<ID3D12Resource> readback;
    D3D12_TEXTURE_COPY_LOCATION dest{};
    auto state = D3D12_RESOURCE_STATE_RENDER_TARGET;
    if (capturePath)
    {
        const auto desc = target->GetDesc();
        UINT64 bytes = 0;
        device_->GetCopyableFootprints(&desc, 0, 1, 0, &dest.PlacedFootprint, nullptr, nullptr, &bytes);
        readback = makeResource(device_.Get(), D3D12_HEAP_TYPE_READBACK, bufferDesc(bytes),
                                D3D12_RESOURCE_STATE_COPY_DEST);
        dest.pResource = readback.Get();
        dest.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = target;
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        transition(list_.Get(), target, state, D3D12_RESOURCE_STATE_COPY_SOURCE);
        state = D3D12_RESOURCE_STATE_COPY_SOURCE;
        list_->CopyTextureRegion(&dest, 0, 0, 0, &src, nullptr);
    }
    transition(list_.Get(), target, state, D3D12_RESOURCE_STATE_PRESENT);
    submitAndWait(true);
    if (capturePath)
        saveBitmap(capturePath, readback.Get(), dest.PlacedFootprint.Footprint);
}
