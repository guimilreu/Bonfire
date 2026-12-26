// Small helpers shared by the D3D12 tests: a device with one queue, readback, and HLSL compiled by dxcompiler.dll.
#pragma once
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <dxcapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

struct Failure { std::string text; };

#define REQUIRE(cond) \
    do { if (!(cond)) throw Failure{std::string("line ") + std::to_string(__LINE__) + ": " + #cond}; } while (0)

inline void ok(HRESULT hr, const char *what, int line)
{
    if (SUCCEEDED(hr)) return;
    char text[256];
    snprintf(text, sizeof(text), "line %d: %s returned 0x%08lx", line, what, (unsigned long)hr);
    throw Failure{text};
}
#define OK(call) ok((call), #call, __LINE__)

template <typename T>
inline void equal(T got, T expected, const char *what, int line)
{
    if (got == expected) return;
    throw Failure{"line " + std::to_string(line) + ": " + what + " is " + std::to_string(got) + ", expected " + std::to_string(expected)};
}
#define EQUAL(got, expected) equal<double>((double)(got), (double)(expected), #got, __LINE__)

inline IDxcBlob *compile(const char *source, const wchar_t *profile, std::vector<const wchar_t *> extra = {}, const wchar_t *entry = L"main")
{
    static DxcCreateInstanceProc create = []() -> DxcCreateInstanceProc {
        HMODULE module = LoadLibraryA("dxcompiler.dll");
        return module ? (DxcCreateInstanceProc)(void *)GetProcAddress(module, "DxcCreateInstance") : nullptr;
    }();
    if (!create) throw Failure{"dxcompiler.dll not found next to tests.exe"};
    static IDxcCompiler3 *compiler = [] { IDxcCompiler3 *c = nullptr; OK(create(CLSID_DxcCompiler, IID_PPV_ARGS(&c))); return c; }();
    std::vector<const wchar_t *> args = {L"-T", profile, L"-E", entry, L"-HV", L"2021"};
    args.insert(args.end(), extra.begin(), extra.end());
    DxcBuffer buffer = {source, strlen(source), DXC_CP_UTF8};
    IDxcResult *result = nullptr;
    OK(compiler->Compile(&buffer, args.data(), args.size(), nullptr, IID_PPV_ARGS(&result)));
    HRESULT status = E_FAIL;
    result->GetStatus(&status);
    if (FAILED(status)) {
        IDxcBlobUtf8 *errors = nullptr;
        result->GetOutput(DXC_OUT_ERRORS, IID_PPV_ARGS(&errors), nullptr);
        throw Failure{std::string("HLSL: ") + (errors ? errors->GetStringPointer() : "?")};
    }
    IDxcBlob *object = nullptr;
    OK(result->GetResult(&object));
    return object;
}
inline D3D12_SHADER_BYTECODE code(IDxcBlob *blob) { return {blob->GetBufferPointer(), blob->GetBufferSize()}; }

struct Gpu {
    ID3D12Device *device = nullptr;
    ID3D12CommandQueue *queue = nullptr;
    ID3D12CommandAllocator *allocator = nullptr;
    ID3D12GraphicsCommandList *list = nullptr;
    ID3D12Fence *fence = nullptr;
    UINT64 fence_value = 0;

    Gpu()
    {
        OK(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)));
        D3D12_COMMAND_QUEUE_DESC desc = {};
        OK(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)));
        OK(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)));
        OK(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, nullptr, IID_PPV_ARGS(&list)));
        OK(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    }

    // Executes what was recorded, waits for it and opens the list again.
    void flush()
    {
        OK(list->Close());
        ID3D12CommandList *lists[] = {list};
        queue->ExecuteCommandLists(1, lists);
        OK(queue->Signal(fence, ++fence_value));
        OK(fence->SetEventOnCompletion(fence_value, nullptr));
        OK(allocator->Reset());
        OK(list->Reset(allocator, nullptr));
    }

    ID3D12Resource *buffer(UINT64 size, D3D12_HEAP_TYPE type = D3D12_HEAP_TYPE_DEFAULT)
    {
        D3D12_HEAP_PROPERTIES heap = {};
        heap.Type = type;
        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width = size;
        desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (type == D3D12_HEAP_TYPE_DEFAULT) desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        D3D12_RESOURCE_STATES state = type == D3D12_HEAP_TYPE_UPLOAD     ? D3D12_RESOURCE_STATE_GENERIC_READ
                                      : type == D3D12_HEAP_TYPE_READBACK ? D3D12_RESOURCE_STATE_COPY_DEST
                                                                         : D3D12_RESOURCE_STATE_COMMON;
        ID3D12Resource *resource = nullptr;
        OK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, IID_PPV_ARGS(&resource)));
        return resource;
    }

    template <typename T> ID3D12Resource *upload(const std::vector<T> &data)
    {
        ID3D12Resource *resource = buffer(data.size() * sizeof(T), D3D12_HEAP_TYPE_UPLOAD);
        void *mapped = nullptr;
        OK(resource->Map(0, nullptr, &mapped));
        memcpy(mapped, data.data(), data.size() * sizeof(T));
        return resource;
    }

    template <typename T = UINT> std::vector<T> read(ID3D12Resource *source, UINT count, UINT64 offset = 0)
    {
        ID3D12Resource *back = buffer(count * sizeof(T), D3D12_HEAP_TYPE_READBACK);
        list->CopyBufferRegion(back, 0, source, offset, count * sizeof(T));
        flush();
        void *mapped = nullptr;
        OK(back->Map(0, nullptr, &mapped));
        std::vector<T> data((T *)mapped, (T *)mapped + count);
        back->Release();
        return data;
    }

    ID3D12Resource *texture(DXGI_FORMAT format, UINT width, UINT height, D3D12_RESOURCE_FLAGS flags, UINT samples = 1, UINT layers = 1, UINT mips = 1)
    {
        D3D12_HEAP_PROPERTIES heap = {};
        heap.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc = {};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        desc.Width = width;
        desc.Height = height;
        desc.DepthOrArraySize = layers;
        desc.MipLevels = mips;
        desc.Format = format;
        desc.SampleDesc.Count = samples;
        desc.Flags = flags;
        ID3D12Resource *resource = nullptr;
        OK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&resource)));
        return resource;
    }

    // Pixels of a four byte per texel subresource, tightly packed.
    std::vector<UINT> pixels(ID3D12Resource *source, UINT subresource = 0)
    {
        D3D12_RESOURCE_DESC desc = source->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
        UINT64 size = 0;
        device->GetCopyableFootprints(&desc, subresource, 1, 0, &footprint, nullptr, nullptr, &size);
        ID3D12Resource *back = buffer(size, D3D12_HEAP_TYPE_READBACK);
        D3D12_TEXTURE_COPY_LOCATION from = {source, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, to = {back, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
        from.SubresourceIndex = subresource;
        to.PlacedFootprint = footprint;
        list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
        flush();
        char *mapped = nullptr;
        OK(back->Map(0, nullptr, (void **)&mapped));
        std::vector<UINT> data;
        for (UINT y = 0; y < footprint.Footprint.Height; y++) {
            const UINT *row = (const UINT *)(mapped + (size_t)y * footprint.Footprint.RowPitch);
            data.insert(data.end(), row, row + footprint.Footprint.Width);
        }
        back->Release();
        return data;
    }

    ID3D12DescriptorHeap *heap(D3D12_DESCRIPTOR_HEAP_TYPE type, UINT count, bool visible = false)
    {
        D3D12_DESCRIPTOR_HEAP_DESC desc = {type, count, visible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        ID3D12DescriptorHeap *result = nullptr;
        OK(device->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&result)));
        return result;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE cpu(ID3D12DescriptorHeap *heap, UINT index = 0)
    {
        return {heap->GetCPUDescriptorHandleForHeapStart().ptr + index * device->GetDescriptorHandleIncrementSize(heap->GetDesc().Type)};
    }

    ID3D12RootSignature *root(const D3D12_ROOT_SIGNATURE_DESC &desc)
    {
        ID3DBlob *blob = nullptr;
        ID3D12RootSignature *result = nullptr;
        OK(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr));
        OK(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&result)));
        return result;
    }
    // b0: 8 constants, t0: root SRV, u0: root UAV. Enough for nearly every shader test.
    ID3D12RootSignature *plain_root(D3D12_ROOT_SIGNATURE_FLAGS flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT)
    {
        D3D12_ROOT_PARAMETER params[3] = {};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants.Num32BitValues = 8;
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        return root({3, params, 0, nullptr, flags});
    }

    ID3D12PipelineState *compute(ID3D12RootSignature *root, IDxcBlob *shader)
    {
        D3D12_COMPUTE_PIPELINE_STATE_DESC desc = {};
        desc.pRootSignature = root;
        desc.CS = code(shader);
        ID3D12PipelineState *result = nullptr;
        OK(device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&result)));
        return result;
    }

    // Runs one compute shader over `input` (t0) and returns `count` words of its output (u0).
    std::vector<UINT> run(const char *source, const wchar_t *profile, const std::vector<UINT> &input, UINT count, std::vector<const wchar_t *> extra = {}, UINT groups = 1)
    {
        ID3D12RootSignature *signature = plain_root();
        ID3D12PipelineState *pipeline = compute(signature, compile(source, profile, extra));
        ID3D12Resource *in = upload(input.empty() ? std::vector<UINT>{0} : input), *out = buffer(std::max<UINT64>(count * 4, 256));
        list->SetPipelineState(pipeline);
        list->SetComputeRootSignature(signature);
        list->SetComputeRootShaderResourceView(1, in->GetGPUVirtualAddress());
        list->SetComputeRootUnorderedAccessView(2, out->GetGPUVirtualAddress());
        list->Dispatch(groups, 1, 1);
        return read(out, count);
    }

    D3D12_GRAPHICS_PIPELINE_STATE_DESC graphics_desc(ID3D12RootSignature *root, IDxcBlob *vs, IDxcBlob *ps, DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
        desc.pRootSignature = root;
        desc.VS = code(vs);
        if (ps) desc.PS = code(ps);
        desc.BlendState.RenderTarget[0].RenderTargetWriteMask = 15;
        desc.SampleMask = ~0u;
        desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        desc.RasterizerState.DepthClipEnable = TRUE;
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets = 1;
        desc.RTVFormats[0] = format;
        desc.SampleDesc.Count = 1;
        return desc;
    }
    ID3D12PipelineState *graphics(const D3D12_GRAPHICS_PIPELINE_STATE_DESC &desc)
    {
        ID3D12PipelineState *result = nullptr;
        OK(device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&result)));
        return result;
    }
    void viewport(UINT width, UINT height)
    {
        D3D12_VIEWPORT view = {0, 0, (float)width, (float)height, 0, 1};
        D3D12_RECT rect = {0, 0, (LONG)width, (LONG)height};
        list->RSSetViewports(1, &view);
        list->RSSetScissorRects(1, &rect);
    }
};

// A 64x64 colour target with its view, cleared to black.
struct Target {
    ID3D12Resource *texture;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv;
    Target(Gpu &gpu, UINT size = 64, DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        texture = gpu.texture(format, size, size, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        rtv = gpu.cpu(gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1));
        gpu.device->CreateRenderTargetView(texture, nullptr, rtv);
        const float black[4] = {};
        gpu.list->ClearRenderTargetView(rtv, black, 0, nullptr);
        gpu.list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        gpu.viewport(size, size);
        gpu.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }
};
