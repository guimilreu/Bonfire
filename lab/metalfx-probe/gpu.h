// The little that the probe needs of D3D11 and D3D12, behind one interface.
#pragma once
#include <windows.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>
#include "ngx.h"

inline void ok(HRESULT hr, const char *what, int line)
{
    if (SUCCEEDED(hr)) return;
    printf("line %d: %s returned 0x%08lx\n", line, what, (unsigned long)hr);
    fflush(stdout);
    ExitProcess(2);
}
#define OK(call) ok((call), #call, __LINE__)

struct Frame {
    float camera[4], last_camera[4];
    float size[2], origin[2];
    float jitter[2], last_jitter[2];
    float lens[2], time, last_time;
    int samples, cost;
    float exposure, motion_unit;
    int reversed, jittered_motion, ui, encoded;
};

struct Format { DXGI_FORMAT resource, target, shader; };

struct Target {
    int width, height;
    Format format;
    ID3D11Texture2D *texture11 = nullptr;
    ID3D11RenderTargetView *rtv11 = nullptr;
    ID3D11DepthStencilView *dsv11 = nullptr;
    ID3D11ShaderResourceView *srv11 = nullptr;
    ID3D12Resource *texture12 = nullptr;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    unsigned slot = 0; // of the descriptors
    bool depth() const { return format.target == DXGI_FORMAT_D32_FLOAT || format.target == DXGI_FORMAT_D24_UNORM_S8_UINT; }
    void set(NgxParameters *p, const char *name) { texture12 ? p->Set(name, (ID3D12Resource *)texture12) : p->Set(name, (ID3D11Resource *)texture11); }
};

inline std::string shader_source()
{
    char path[MAX_PATH];
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    strcpy(strrchr(path, '\\') + 1, "scene.hlsl");
    FILE *file = fopen(path, "rb");
    if (!file) { printf("scene.hlsl must be next to probe.exe\n"); ExitProcess(2); }
    std::string text(1 << 16, 0);
    text.resize(fread(text.data(), 1, text.size(), file));
    fclose(file);
    return text;
}

inline ID3DBlob *compile(const char *entry, const char *profile)
{
    static std::string source = shader_source();
    ID3DBlob *code = nullptr, *errors = nullptr;
    HRESULT hr = D3DCompile(source.data(), source.size(), "scene.hlsl", nullptr, nullptr, entry, profile, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors);
    if (FAILED(hr)) { printf("%s\n", errors ? (char *)errors->GetBufferPointer() : "HLSL error"); ExitProcess(2); }
    return code;
}

inline float half_to_float(uint16_t h)
{
    int e = (h >> 10) & 31, m = h & 1023;
    float v = e == 0 ? ldexpf(m, -24) : e == 31 ? 65504.f : ldexpf(1024 + m, e - 25);
    return h & 0x8000 ? -v : v;
}

struct Image { int width = 0, height = 0; std::vector<float> rgb; };

struct Gpu {
    virtual ~Gpu() {}
    virtual const char *name() = 0;
    virtual Target *target(int width, int height, Format format, bool unordered = false) = 0;
    virtual void release(Target *target) = 0; // after finish()
    virtual void clear(Target *target, const float colour[4]) = 0;
    virtual void scene(Target *colour, Target *motion, Target *depth, const Frame &frame) = 0;
    virtual void show(Target *source, Target *to, const Frame &frame) = 0;
    // Hands the frame to the GPU and keeps at most two in flight.
    virtual void submit() = 0;
    virtual void finish() = 0;
    virtual void present(int interval) = 0;
    virtual Target *open_window(HWND window, int width, int height, int buffers) = 0;
    virtual Image read(Target *target) = 0;

    virtual bool load_ngx(HMODULE module) = 0;
    virtual unsigned ngx_init() = 0;
    virtual unsigned ngx_capabilities(NgxParameters **out) = 0;
    virtual unsigned ngx_allocate(NgxParameters **out) = 0;
    virtual unsigned ngx_destroy(NgxParameters *parameters) = 0;
    virtual unsigned ngx_create(NgxParameters *parameters, NgxHandle **out) = 0;
    virtual unsigned ngx_evaluate(NgxHandle *handle, NgxParameters *parameters) = 0;
    virtual unsigned ngx_release(NgxHandle *handle) = 0;

protected:
    static Image decode(const uint8_t *data, size_t pitch, const Target *t)
    {
        Image image{t->width, t->height, std::vector<float>(t->width * t->height * 3)};
        for (int y = 0; y < t->height; y++)
            for (int x = 0; x < t->width; x++)
                for (int c = 0; c < 3; c++) {
                    float &out = image.rgb[(y * t->width + x) * 3 + c];
                    if (t->format.target == DXGI_FORMAT_R16G16B16A16_FLOAT) out = half_to_float(((const uint16_t *)(data + y * pitch))[x * 4 + c]);
                    else if (t->format.target == DXGI_FORMAT_R10G10B10A2_UNORM) out = ((((const uint32_t *)(data + y * pitch))[x] >> (c * 10)) & 1023) / 1023.f;
                    else if (t->format.target == DXGI_FORMAT_R11G11B10_FLOAT) {
                        uint32_t v = ((const uint32_t *)(data + y * pitch))[x];
                        uint16_t h = c == 0 ? (v & 0x7ff) << 4 : c == 1 ? ((v >> 11) & 0x7ff) << 4 : (v >> 22) << 5;
                        out = half_to_float(h);
                    }
                    else out = (data + y * pitch)[x * 4 + c] / 255.f;
                }
        return image;
    }
};

struct Gpu11 : Gpu {
    ID3D11Device *device = nullptr;
    ID3D11DeviceContext *context = nullptr;
    ID3D11VertexShader *vs = nullptr;
    ID3D11PixelShader *ps_scene = nullptr, *ps_show = nullptr;
    ID3D11Buffer *constants = nullptr;
    ID3D11DepthStencilState *depth_always = nullptr;
    ID3D11SamplerState *sampler = nullptr;
    IDXGISwapChain *swapchain = nullptr;
    std::deque<ID3D11Query *> inflight;
    NgxApi<ID3D11Device, ID3D11DeviceContext> ngx = {};

    Gpu11()
    {
        OK(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context));
        ID3DBlob *code = compile("full", "vs_5_0");
        OK(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &vs));
        code = compile("scene", "ps_5_0");
        OK(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &ps_scene));
        code = compile("show", "ps_5_0");
        OK(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &ps_show));
        D3D11_BUFFER_DESC desc = {sizeof(Frame), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE};
        OK(device->CreateBuffer(&desc, nullptr, &constants));
        D3D11_DEPTH_STENCIL_DESC ds = {TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_ALWAYS};
        OK(device->CreateDepthStencilState(&ds, &depth_always));
        D3D11_SAMPLER_DESC sd = {D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, 0, 1, D3D11_COMPARISON_NEVER, {}, 0, D3D11_FLOAT32_MAX};
        OK(device->CreateSamplerState(&sd, &sampler));
    }

    const char *name() override { return "d3d11"; }

    Target *wrap(ID3D11Texture2D *texture, int width, int height, Format format, bool shader, bool drawn = true)
    {
        auto t = new Target{width, height, format};
        t->texture11 = texture;
        if (t->depth()) {
            D3D11_DEPTH_STENCIL_VIEW_DESC view = {format.target, D3D11_DSV_DIMENSION_TEXTURE2D};
            OK(device->CreateDepthStencilView(texture, &view, &t->dsv11));
        } else if (drawn) {
            D3D11_RENDER_TARGET_VIEW_DESC view = {format.target, D3D11_RTV_DIMENSION_TEXTURE2D};
            OK(device->CreateRenderTargetView(texture, &view, &t->rtv11));
        }
        if (shader) {
            D3D11_SHADER_RESOURCE_VIEW_DESC view = {format.shader, D3D11_SRV_DIMENSION_TEXTURE2D};
            view.Texture2D.MipLevels = 1;
            OK(device->CreateShaderResourceView(texture, &view, &t->srv11));
        }
        return t;
    }

    Target *target(int width, int height, Format format, bool unordered) override
    {
        Target probe{width, height, format};
        D3D11_TEXTURE2D_DESC desc = {(UINT)width, (UINT)height, 1, 1, format.resource, {1, 0}, D3D11_USAGE_DEFAULT,
                                     (UINT)(D3D11_BIND_SHADER_RESOURCE | (probe.depth() ? D3D11_BIND_DEPTH_STENCIL : unordered ? D3D11_BIND_UNORDERED_ACCESS : D3D11_BIND_RENDER_TARGET))};
        ID3D11Texture2D *texture = nullptr;
        OK(device->CreateTexture2D(&desc, nullptr, &texture));
        return wrap(texture, width, height, format, true, !unordered);
    }

    void release(Target *t) override
    {
        for (IUnknown *object : {(IUnknown *)t->texture11, (IUnknown *)t->rtv11, (IUnknown *)t->dsv11, (IUnknown *)t->srv11})
            if (object) object->Release();
        delete t;
    }

    void clear(Target *t, const float colour[4]) override { context->ClearRenderTargetView(t->rtv11, colour); }

    void draw(ID3D11PixelShader *ps, UINT count, ID3D11RenderTargetView **rtvs, ID3D11DepthStencilView *dsv, const Frame &frame)
    {
        D3D11_MAPPED_SUBRESOURCE mapped;
        OK(context->Map(constants, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped));
        memcpy(mapped.pData, &frame, sizeof(frame));
        context->Unmap(constants, 0);
        D3D11_VIEWPORT viewport = {frame.origin[0], frame.origin[1], frame.size[0], frame.size[1], 0, 1};
        context->OMSetRenderTargets(count, rtvs, dsv);
        context->OMSetDepthStencilState(depth_always, 0);
        context->RSSetViewports(1, &viewport);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vs, nullptr, 0);
        context->PSSetShader(ps, nullptr, 0);
        context->PSSetConstantBuffers(0, 1, &constants);
        context->PSSetSamplers(0, 1, &sampler);
        context->Draw(3, 0);
        context->OMSetRenderTargets(0, nullptr, nullptr);
    }

    void scene(Target *colour, Target *motion, Target *depth, const Frame &frame) override
    {
        ID3D11RenderTargetView *rtvs[2] = {colour ? colour->rtv11 : nullptr, motion ? motion->rtv11 : nullptr};
        draw(ps_scene, 2, rtvs, depth ? depth->dsv11 : nullptr, frame);
    }

    void show(Target *source, Target *to, const Frame &frame) override
    {
        context->OMSetRenderTargets(0, nullptr, nullptr);
        context->PSSetShaderResources(0, 1, &source->srv11);
        draw(ps_show, 1, &to->rtv11, nullptr, frame);
        ID3D11ShaderResourceView *none = nullptr;
        context->PSSetShaderResources(0, 1, &none);
    }

    void wait(size_t keep)
    {
        while (inflight.size() > keep) {
            BOOL done = FALSE;
            while (context->GetData(inflight.front(), &done, sizeof(done), 0) == S_FALSE) Sleep(0);
            inflight.front()->Release();
            inflight.pop_front();
        }
    }
    void submit() override
    {
        D3D11_QUERY_DESC desc = {D3D11_QUERY_EVENT};
        ID3D11Query *query = nullptr;
        OK(device->CreateQuery(&desc, &query));
        context->End(query);
        context->Flush();
        inflight.push_back(query);
        wait(2);
    }
    void finish() override { submit(); wait(0); }

    Target *open_window(HWND window, int width, int height, int buffers) override
    {
        IDXGIFactory *factory = nullptr;
        OK(CreateDXGIFactory(IID_PPV_ARGS(&factory)));
        DXGI_SWAP_CHAIN_DESC desc = {{(UINT)width, (UINT)height, {}, DXGI_FORMAT_B8G8R8A8_UNORM}, {1, 0}, DXGI_USAGE_RENDER_TARGET_OUTPUT, (UINT)buffers, window, TRUE, DXGI_SWAP_EFFECT_FLIP_DISCARD};
        OK(factory->CreateSwapChain(device, &desc, &swapchain));
        ID3D11Texture2D *back = nullptr;
        OK(swapchain->GetBuffer(0, IID_PPV_ARGS(&back)));
        return wrap(back, width, height, {DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM}, false);
    }
    void present(int interval) override { OK(swapchain->Present(interval, 0)); }

    Image read(Target *t) override
    {
        D3D11_TEXTURE2D_DESC desc;
        t->texture11->GetDesc(&desc);
        desc.Usage = D3D11_USAGE_STAGING; desc.BindFlags = 0; desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ; desc.MiscFlags = 0;
        ID3D11Texture2D *staging = nullptr;
        OK(device->CreateTexture2D(&desc, nullptr, &staging));
        context->CopyResource(staging, t->texture11);
        D3D11_MAPPED_SUBRESOURCE mapped;
        OK(context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped));
        Image image = decode((const uint8_t *)mapped.pData, mapped.RowPitch, t);
        context->Unmap(staging, 0);
        staging->Release();
        return image;
    }

    bool load_ngx(HMODULE module) override { return ngx.load(module, "D3D11"); }
    unsigned ngx_init() override { return ngx.Init_ProjectID("7a4c1d0e-0000-4000-8000-000000000001", 0, "1.0", L"C:\\", device, 0x15, nullptr); }
    unsigned ngx_capabilities(NgxParameters **out) override { return ngx.GetCapabilityParameters(out); }
    unsigned ngx_allocate(NgxParameters **out) override { return ngx.AllocateParameters(out); }
    unsigned ngx_destroy(NgxParameters *p) override { return ngx.DestroyParameters(p); }
    unsigned ngx_create(NgxParameters *p, NgxHandle **out) override { return ngx.CreateFeature(context, NGX_FEATURE_DLSS, p, out); }
    unsigned ngx_evaluate(NgxHandle *h, NgxParameters *p) override { return ngx.EvaluateFeature(context, h, p, nullptr); }
    unsigned ngx_release(NgxHandle *h) override { return ngx.ReleaseFeature(h); }
};

struct Gpu12 : Gpu {
    static constexpr UINT kFrames = 3, kConstants = 256 * 256;
    ID3D12Device *device = nullptr;
    ID3D12CommandQueue *queue = nullptr;
    ID3D12CommandAllocator *allocators[kFrames] = {};
    ID3D12GraphicsCommandList *list = nullptr;
    ID3D12Fence *fence = nullptr;
    UINT64 fence_value = 0, frame_fence[kFrames] = {};
    UINT frame = 0, constant_offset = 0, next_slot = 0;
    ID3D12RootSignature *root = nullptr;
    ID3D12DescriptorHeap *rtvs = nullptr, *dsvs = nullptr, *srvs = nullptr;
    ID3D12Resource *constants[kFrames] = {};
    uint8_t *constant_data[kFrames] = {};
    std::vector<UINT> free_slots;
    ID3DBlob *vs, *ps_scene, *ps_show;
    struct Pipeline { DXGI_FORMAT colour, motion, depth; ID3D12PipelineState *state; };
    std::vector<Pipeline> pipelines;
    IDXGISwapChain3 *swapchain = nullptr;
    std::vector<Target *> back;
    Target window_target = {};
    NgxApi<ID3D12Device, ID3D12GraphicsCommandList> ngx = {};

    Gpu12()
    {
        OK(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)));
        D3D12_COMMAND_QUEUE_DESC desc = {};
        OK(device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)));
        OK(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
        for (UINT i = 0; i < kFrames; i++) {
            OK(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocators[i])));
            constants[i] = buffer(kConstants, D3D12_HEAP_TYPE_UPLOAD);
            OK(constants[i]->Map(0, nullptr, (void **)&constant_data[i]));
        }
        OK(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocators[0], nullptr, IID_PPV_ARGS(&list)));
        D3D12_DESCRIPTOR_HEAP_DESC heap = {D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 512, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        OK(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&rtvs)));
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        OK(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&dsvs)));
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        OK(device->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&srvs)));

        D3D12_DESCRIPTOR_RANGE range = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
        D3D12_ROOT_PARAMETER parameters[2] = {};
        parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
        parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[1].DescriptorTable = {1, &range};
        D3D12_STATIC_SAMPLER_DESC sampler = {D3D12_FILTER_MIN_MAG_MIP_LINEAR, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP};
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        D3D12_ROOT_SIGNATURE_DESC rs = {2, parameters, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ID3DBlob *blob = nullptr;
        OK(D3D12SerializeRootSignature(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr));
        OK(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root)));
        vs = compile("full", "vs_5_0");
        ps_scene = compile("scene", "ps_5_0");
        ps_show = compile("show", "ps_5_0");
    }

    const char *name() override { return "d3d12"; }

    ID3D12Resource *buffer(UINT64 size, D3D12_HEAP_TYPE type)
    {
        D3D12_HEAP_PROPERTIES heap = {type};
        D3D12_RESOURCE_DESC desc = {D3D12_RESOURCE_DIMENSION_BUFFER, 0, size, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR};
        ID3D12Resource *resource = nullptr;
        OK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, type == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&resource)));
        return resource;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE cpu(ID3D12DescriptorHeap *heap, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT slot)
    {
        auto handle = heap->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += slot * device->GetDescriptorHandleIncrementSize(type);
        return handle;
    }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv(Target *t) { return cpu(rtvs, D3D12_DESCRIPTOR_HEAP_TYPE_RTV, t->slot); }
    D3D12_CPU_DESCRIPTOR_HANDLE dsv(Target *t) { return cpu(dsvs, D3D12_DESCRIPTOR_HEAP_TYPE_DSV, t->slot); }

    void views(Target *t, bool shader, bool drawn = true)
    {
        if (free_slots.empty()) t->slot = next_slot++;
        else { t->slot = free_slots.back(); free_slots.pop_back(); }
        if (t->depth()) {
            D3D12_DEPTH_STENCIL_VIEW_DESC view = {t->format.target, D3D12_DSV_DIMENSION_TEXTURE2D};
            device->CreateDepthStencilView(t->texture12, &view, dsv(t));
        } else if (drawn) {
            D3D12_RENDER_TARGET_VIEW_DESC view = {t->format.target, D3D12_RTV_DIMENSION_TEXTURE2D};
            device->CreateRenderTargetView(t->texture12, &view, rtv(t));
        }
        if (shader) {
            D3D12_SHADER_RESOURCE_VIEW_DESC view = {t->format.shader, D3D12_SRV_DIMENSION_TEXTURE2D, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING};
            view.Texture2D.MipLevels = 1;
            device->CreateShaderResourceView(t->texture12, &view, cpu(srvs, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, t->slot));
        }
    }

    Target *target(int width, int height, Format format, bool unordered) override
    {
        auto t = new Target{width, height, format};
        D3D12_HEAP_PROPERTIES heap = {D3D12_HEAP_TYPE_DEFAULT};
        D3D12_RESOURCE_DESC desc = {D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, (UINT64)width, (UINT)height, 1, 1, format.resource, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN,
                                    t->depth() ? D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL : unordered ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET};
        OK(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&t->texture12)));
        views(t, true, !unordered);
        return t;
    }

    void release(Target *t) override
    {
        t->texture12->Release();
        free_slots.push_back(t->slot);
        delete t;
    }

    void to(Target *t, D3D12_RESOURCE_STATES state)
    {
        if (!t || t->state == state) return;
        D3D12_RESOURCE_BARRIER barrier = {};
        barrier.Transition = {t->texture12, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, t->state, state};
        list->ResourceBarrier(1, &barrier);
        t->state = state;
    }

    void clear(Target *t, const float colour[4]) override
    {
        to(t, D3D12_RESOURCE_STATE_RENDER_TARGET);
        list->ClearRenderTargetView(rtv(t), colour, 0, nullptr);
    }

    ID3D12PipelineState *pipeline(ID3DBlob *ps, DXGI_FORMAT colour, DXGI_FORMAT motion, DXGI_FORMAT depth)
    {
        for (auto &p : pipelines) if (p.colour == colour && p.motion == motion && p.depth == depth) return p.state;
        D3D12_GRAPHICS_PIPELINE_STATE_DESC desc = {};
        desc.pRootSignature = root;
        desc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
        desc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
        for (auto &rt : desc.BlendState.RenderTarget) rt.RenderTargetWriteMask = 15;
        desc.SampleMask = ~0u;
        desc.RasterizerState = {D3D12_FILL_MODE_SOLID, D3D12_CULL_MODE_NONE};
        desc.DepthStencilState = {depth != DXGI_FORMAT_UNKNOWN, D3D12_DEPTH_WRITE_MASK_ALL, D3D12_COMPARISON_FUNC_ALWAYS};
        desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        desc.NumRenderTargets = motion == DXGI_FORMAT_UNKNOWN ? 1 : 2;
        desc.RTVFormats[0] = colour; desc.RTVFormats[1] = motion; desc.DSVFormat = depth;
        desc.SampleDesc.Count = 1;
        ID3D12PipelineState *state = nullptr;
        OK(device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&state)));
        pipelines.push_back({colour, motion, depth, state});
        return state;
    }

    void draw(ID3D12PipelineState *state, const Frame &data)
    {
        if (constant_offset + 256 > kConstants) { printf("too many draws in a frame\n"); ExitProcess(2); }
        memcpy(constant_data[frame] + constant_offset, &data, sizeof(data));
        list->SetGraphicsRootSignature(root);
        list->SetPipelineState(state);
        list->SetGraphicsRootConstantBufferView(0, constants[frame]->GetGPUVirtualAddress() + constant_offset);
        constant_offset += 256;
        D3D12_VIEWPORT viewport = {data.origin[0], data.origin[1], data.size[0], data.size[1], 0, 1};
        D3D12_RECT scissor = {0, 0, 16384, 16384};
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3, 1, 0, 0);
    }

    void scene(Target *colour, Target *motion, Target *depth, const Frame &data) override
    {
        to(colour, D3D12_RESOURCE_STATE_RENDER_TARGET);
        to(motion, D3D12_RESOURCE_STATE_RENDER_TARGET);
        to(depth, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        D3D12_CPU_DESCRIPTOR_HANDLE handles[2] = {rtv(colour)}, z = {};
        if (motion) handles[1] = rtv(motion);
        if (depth) z = dsv(depth);
        list->OMSetRenderTargets(motion ? 2 : 1, handles, FALSE, depth ? &z : nullptr);
        draw(pipeline(ps_scene, colour->format.target, motion ? motion->format.target : DXGI_FORMAT_UNKNOWN, depth ? depth->format.target : DXGI_FORMAT_UNKNOWN), data);
    }

    void show(Target *source, Target *t, const Frame &data) override
    {
        if (!back.empty() && t == &window_target) t = back[swapchain->GetCurrentBackBufferIndex()];
        to(source, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        to(t, D3D12_RESOURCE_STATE_RENDER_TARGET);
        auto handle = rtv(t);
        list->OMSetRenderTargets(1, &handle, FALSE, nullptr);
        list->SetDescriptorHeaps(1, &srvs);
        list->SetGraphicsRootSignature(root);
        auto gpu = srvs->GetGPUDescriptorHandleForHeapStart();
        gpu.ptr += source->slot * device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        list->SetGraphicsRootDescriptorTable(1, gpu);
        // The two shaders never share a colour format, so that the format alone finds the pipeline.
        draw(pipeline(ps_show, t->format.target, DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN), data);
        if (!back.empty()) to(t, D3D12_RESOURCE_STATE_PRESENT);
    }

    void execute()
    {
        OK(list->Close());
        ID3D12CommandList *lists[] = {list};
        queue->ExecuteCommandLists(1, lists);
    }
    void wait(UINT64 value) { if (fence->GetCompletedValue() < value) OK(fence->SetEventOnCompletion(value, nullptr)); }
    void next()
    {
        OK(queue->Signal(fence, ++fence_value));
        frame_fence[frame] = fence_value;
        frame = (frame + 1) % kFrames;
        wait(frame_fence[frame]);
        OK(allocators[frame]->Reset());
        OK(list->Reset(allocators[frame], nullptr));
        constant_offset = 0;
    }
    void submit() override { execute(); next(); }
    void finish() override { submit(); wait(fence_value); }

    Target *open_window(HWND window, int width, int height, int buffers) override
    {
        IDXGIFactory2 *factory = nullptr;
        OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
        DXGI_SWAP_CHAIN_DESC1 desc = {(UINT)width, (UINT)height, DXGI_FORMAT_B8G8R8A8_UNORM, FALSE, {1, 0}, DXGI_USAGE_RENDER_TARGET_OUTPUT, (UINT)buffers, DXGI_SCALING_STRETCH, DXGI_SWAP_EFFECT_FLIP_DISCARD};
        IDXGISwapChain1 *first = nullptr;
        OK(factory->CreateSwapChainForHwnd(queue, window, &desc, nullptr, nullptr, &first));
        OK(first->QueryInterface(IID_PPV_ARGS(&swapchain)));
        for (int i = 0; i < buffers; i++) {
            auto t = new Target{width, height, {DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM}};
            OK(swapchain->GetBuffer(i, IID_PPV_ARGS(&t->texture12)));
            views(t, false);
            back.push_back(t);
        }
        return &window_target;
    }
    void present(int interval) override { execute(); OK(swapchain->Present(interval, 0)); next(); }

    Image read(Target *t) override
    {
        D3D12_RESOURCE_DESC desc = t->texture12->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout;
        UINT64 bytes;
        device->GetCopyableFootprints(&desc, 0, 1, 0, &layout, nullptr, nullptr, &bytes);
        ID3D12Resource *readback = buffer(bytes, D3D12_HEAP_TYPE_READBACK);
        to(t, D3D12_RESOURCE_STATE_COPY_SOURCE);
        D3D12_TEXTURE_COPY_LOCATION from = {t->texture12, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, into = {readback, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
        into.PlacedFootprint = layout;
        list->CopyTextureRegion(&into, 0, 0, 0, &from, nullptr);
        finish();
        void *data = nullptr;
        OK(readback->Map(0, nullptr, &data));
        Image image = decode((const uint8_t *)data, layout.Footprint.RowPitch, t);
        readback->Unmap(0, nullptr);
        readback->Release();
        return image;
    }

    bool load_ngx(HMODULE module) override { return ngx.load(module, "D3D12"); }
    unsigned ngx_init() override { return ngx.Init_ProjectID("7a4c1d0e-0000-4000-8000-000000000001", 0, "1.0", L"C:\\", device, 0x15, nullptr); }
    unsigned ngx_capabilities(NgxParameters **out) override { return ngx.GetCapabilityParameters(out); }
    unsigned ngx_allocate(NgxParameters **out) override { return ngx.AllocateParameters(out); }
    unsigned ngx_destroy(NgxParameters *p) override { return ngx.DestroyParameters(p); }
    unsigned ngx_create(NgxParameters *p, NgxHandle **out) override { return ngx.CreateFeature(list, NGX_FEATURE_DLSS, p, out); }
    unsigned ngx_evaluate(NgxHandle *h, NgxParameters *p) override { return ngx.EvaluateFeature(list, h, p, nullptr); }
    unsigned ngx_release(NgxHandle *h) override { finish(); return ngx.ReleaseFeature(h); }
};
