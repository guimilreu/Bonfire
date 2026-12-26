// Pipelines and shaders as games use them: vertex data, depth, texture sampling, geometry, tessellation, blending.

static const char *kTriangle = "float4 main(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0.5, 1); }";
static const char *kConstantColour = "cbuffer C : register(b0) { float4 c; }; float4 main() : SV_Target { return c; }";

struct ColourPass {
    ID3D12RootSignature *root;
    ID3D12PipelineState *pipeline;
    ColourPass(Gpu &gpu, UINT samples = 1)
    {
        root = gpu.plain_root();
        auto desc = gpu.graphics_desc(root, compile(kTriangle, L"vs_6_0"), compile(kConstantColour, L"ps_6_0"));
        desc.SampleDesc.Count = samples;
        pipeline = gpu.graphics(desc);
    }
};
static const float kRed[4] = {1, 0, 0, 1}, kGreen[4] = {0, 1, 0, 1};

static ID3D12Resource *filled_texture(Gpu &gpu, const std::vector<UINT> &texels, UINT width, UINT height, UINT layers = 1, UINT mips = 1)
{
    // The texels of every layer and mip follow each other, tightly packed.
    auto texture = gpu.texture(DXGI_FORMAT_R8G8B8A8_UNORM, width, height, D3D12_RESOURCE_FLAG_NONE, 1, layers, mips);
    D3D12_RESOURCE_DESC desc = texture->GetDesc();
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints(layers * mips);
    UINT64 size = 0;
    gpu.device->GetCopyableFootprints(&desc, 0, layers * mips, 0, footprints.data(), nullptr, nullptr, &size);
    auto staging = gpu.buffer(size, D3D12_HEAP_TYPE_UPLOAD);
    char *mapped = nullptr;
    OK(staging->Map(0, nullptr, (void **)&mapped));
    size_t next = 0;
    for (UINT i = 0; i < footprints.size(); i++) {
        auto &f = footprints[i];
        for (UINT y = 0; y < f.Footprint.Height; y++, next += f.Footprint.Width)
            memcpy(mapped + f.Offset + y * f.Footprint.RowPitch, &texels[next], f.Footprint.Width * 4);
        D3D12_TEXTURE_COPY_LOCATION to = {texture, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, from = {staging, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
        to.SubresourceIndex = i;
        from.PlacedFootprint = f;
        gpu.list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    }
    REQUIRE(next == texels.size());
    return texture;
}

// b0: 8 constants, a table with t0 to t3, u0 as a root UAV, s0 linear, s1 point, s2 comparison: root signature 1.1.
struct Sampling {
    ID3D12RootSignature *root = nullptr;
    ID3D12DescriptorHeap *heap;
    ID3D12Resource *out;
    Sampling(Gpu &gpu)
    {
        D3D12_DESCRIPTOR_RANGE1 range = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 4, 0, 0, D3D12_DESCRIPTOR_RANGE_FLAG_DESCRIPTORS_VOLATILE, 0};
        D3D12_ROOT_PARAMETER1 params[3] = {};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants.Num32BitValues = 8;
        params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        params[1].DescriptorTable = {1, &range};
        params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
        params[2].Descriptor.Flags = D3D12_ROOT_DESCRIPTOR_FLAG_DATA_VOLATILE;
        D3D12_STATIC_SAMPLER_DESC samplers[3] = {};
        for (UINT i = 0; i < 3; i++) {
            samplers[i].AddressU = samplers[i].AddressV = samplers[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samplers[i].MaxLOD = 16;
            samplers[i].ShaderRegister = i;
            samplers[i].ComparisonFunc = D3D12_COMPARISON_FUNC_LESS;
        }
        samplers[0].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        samplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
        samplers[2].Filter = D3D12_FILTER_COMPARISON_MIN_MAG_MIP_POINT;
        D3D12_VERSIONED_ROOT_SIGNATURE_DESC desc = {};
        desc.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
        desc.Desc_1_1 = {3, params, 3, samplers, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ID3DBlob *blob = nullptr;
        OK(D3D12SerializeVersionedRootSignature(&desc, &blob, nullptr));
        OK(gpu.device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&root)));
        heap = gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 4, true);
        out = gpu.buffer(1024);
    }
    std::vector<float> run(Gpu &gpu, const char *source, UINT count)
    {
        gpu.list->SetPipelineState(gpu.compute(root, compile(source, L"cs_6_0")));
        gpu.list->SetDescriptorHeaps(1, &heap);
        gpu.list->SetComputeRootSignature(root);
        gpu.list->SetComputeRootDescriptorTable(1, heap->GetGPUDescriptorHandleForHeapStart());
        gpu.list->SetComputeRootUnorderedAccessView(2, out->GetGPUVirtualAddress());
        gpu.list->Dispatch(1, 1, 1);
        return gpu.read<float>(out, count);
    }
};
static void near_value(float got, float expected, int line)
{
    if (fabs(got - expected) > 0.01) throw Failure{"line " + std::to_string(line) + ": got " + std::to_string(got) + ", expected " + std::to_string(expected)};
}
#define NEAR_VALUE(got, expected) near_value(got, expected, __LINE__)
static UINT grey(UINT v) { return v | v << 8 | v << 16 | 0xff000000u; }

TEST(texture_sampling)
{
    Sampling s(gpu);
    std::vector<UINT> texels;
    for (UINT i = 0; i < 16; i++) texels.push_back(grey(i * 17));
    for (UINT i = 0; i < 4; i++) texels.push_back(grey(51));
    texels.push_back(grey(255));
    gpu.device->CreateShaderResourceView(filled_texture(gpu, texels, 4, 4, 1, 3), nullptr, gpu.cpu(s.heap, 0));
    auto got = s.run(gpu, R"(Texture2D<float4> t : register(t0); SamplerState soft : register(s0), hard : register(s1); RWStructuredBuffer<float> o : register(u0);
        [numthreads(1,1,1)] void main() {
            o[0] = t.SampleLevel(hard, float2(0.9, 0.1), 0).x; o[1] = t.SampleLevel(soft, float2(0.25, 0.125), 0).x;
            o[2] = t.SampleLevel(hard, float2(0.5, 0.5), 2).x; o[3] = t.SampleLevel(soft, float2(0.5, 0.5), 1.5).x;
            float4 g = t.Gather(hard, float2(0.25, 0.25)); o[4] = g.x; o[5] = g.y; o[6] = g.z; o[7] = g.w;
            o[8] = t.Load(int3(2, 3, 0)).x; o[9] = t.Load(int3(9, 9, 0)).x;
            uint w, h, n; t.GetDimensions(0, w, h, n); o[10] = w; o[11] = h; o[12] = n;
            o[13] = t.SampleGrad(hard, float2(0.5, 0.5), float2(1, 0), float2(0, 1)).x;
            o[14] = t.SampleLevel(hard, float2(0.1, 0.1), 0, int2(1, 2)).x; o[15] = t[uint2(1, 1)].x;
        })", 16);
    const float expected[] = {3 / 15.f, 0.5f / 15, 1, 0.6f, 4 / 15.f, 5 / 15.f, 1 / 15.f, 0, 14 / 15.f, 0, 4, 4, 3, 1, 9 / 15.f, 5 / 15.f};
    for (UINT i = 0; i < 16; i++) NEAR_VALUE(got[i], expected[i]);
}

TEST(texture_arrays_and_cubes)
{
    Sampling s(gpu);
    std::vector<UINT> texels;
    for (UINT layer = 0; layer < 12; layer++) for (UINT i = 0; i < 4; i++) texels.push_back(grey(layer * 20));
    auto texture = filled_texture(gpu, texels, 2, 2, 12);
    D3D12_SHADER_RESOURCE_VIEW_DESC view = {};
    view.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
    view.Texture2DArray = {0, 1, 2, 4, 0, 0};
    gpu.device->CreateShaderResourceView(texture, &view, gpu.cpu(s.heap, 0));
    view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
    view.TextureCube = {0, 1, 0};
    gpu.device->CreateShaderResourceView(texture, &view, gpu.cpu(s.heap, 1));
    view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
    view.TextureCubeArray = {0, 1, 0, 2, 0};
    gpu.device->CreateShaderResourceView(texture, &view, gpu.cpu(s.heap, 2));
    view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    view.Shader4ComponentMapping = D3D12_ENCODE_SHADER_4_COMPONENT_MAPPING(5, 0, 4, 1);
    view.Texture2D = {0, 1, 0, 0};
    gpu.device->CreateShaderResourceView(texture, &view, gpu.cpu(s.heap, 3));
    auto got = s.run(gpu, R"(Texture2DArray<float4> a : register(t0); TextureCube<float4> c : register(t1); TextureCubeArray<float4> ca : register(t2); Texture2D<float4> swizzled : register(t3);
        SamplerState hard : register(s1); RWStructuredBuffer<float> o : register(u0);
        [numthreads(1,1,1)] void main() {
            o[0] = a.SampleLevel(hard, float3(0.5, 0.5, 1), 0).x; o[1] = a.Load(int4(0, 0, 3, 0)).x;
            o[2] = c.SampleLevel(hard, float3(-1, 0, 0), 0).x; o[3] = c.SampleLevel(hard, float3(0, 0, 1), 0).x;
            o[4] = ca.SampleLevel(hard, float4(0, 1, 0, 1), 0).x;
            float4 v = swizzled.Load(int3(0, 0, 0)); o[5] = v.x; o[6] = v.y; o[7] = v.z; o[8] = v.w;
            uint w, h, n; a.GetDimensions(w, h, n); o[9] = n;
        })", 10);
    const float expected[] = {60 / 255.f, 100 / 255.f, 20 / 255.f, 80 / 255.f, 160 / 255.f, 1, 0, 0, 0, 4};
    for (UINT i = 0; i < 10; i++) NEAR_VALUE(got[i], expected[i]);
}

TEST(depth_and_shadow_map)
{
    // A triangle writes depth 0.5, a second one behind it must not pass, then the depth is read as a shadow map.
    auto root = gpu.plain_root();
    auto desc = gpu.graphics_desc(root, compile("cbuffer C : register(b0) { float4 c; float z; }; float4 main(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, z, 1); }", L"vs_6_0"),
                                  compile(kConstantColour, L"ps_6_0"));
    desc.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    desc.DepthStencilState.DepthEnable = TRUE;
    desc.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS;
    auto pipeline = gpu.graphics(desc);
    Target target(gpu);
    auto depth = gpu.texture(DXGI_FORMAT_R32_TYPELESS, 64, 64, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
    auto dsv = gpu.cpu(gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1));
    D3D12_DEPTH_STENCIL_VIEW_DESC view = {DXGI_FORMAT_D32_FLOAT, D3D12_DSV_DIMENSION_TEXTURE2D, D3D12_DSV_FLAG_NONE, {}};
    gpu.device->CreateDepthStencilView(depth, &view, dsv);
    gpu.list->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
    gpu.list->OMSetRenderTargets(1, &target.rtv, FALSE, &dsv);
    gpu.list->SetGraphicsRootSignature(root);
    gpu.list->SetPipelineState(pipeline);
    auto draw = [&](const float *colour, float z, LONG right) {
        D3D12_RECT rect = {0, 0, right, 64};
        gpu.list->RSSetScissorRects(1, &rect);
        gpu.list->SetGraphicsRoot32BitConstants(0, 4, colour, 0);
        gpu.list->SetGraphicsRoot32BitConstants(0, 1, &z, 4);
        gpu.list->DrawInstanced(3, 1, 0, 0);
    };
    draw(kRed, 0.5, 32);
    draw(kGreen, 0.75, 64);
    Sampling s(gpu);
    D3D12_SHADER_RESOURCE_VIEW_DESC srv = {DXGI_FORMAT_R32_FLOAT, D3D12_SRV_DIMENSION_TEXTURE2D, D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING, {}};
    srv.Texture2D.MipLevels = 1;
    gpu.device->CreateShaderResourceView(depth, &srv, gpu.cpu(s.heap, 0));
    auto got = s.run(gpu, R"(Texture2D<float> t : register(t0); SamplerComparisonState c : register(s2); RWStructuredBuffer<float> o : register(u0);
        [numthreads(1,1,1)] void main() {
            o[0] = t.Load(int3(5, 5, 0)); o[1] = t.Load(int3(50, 5, 0));
            o[2] = t.SampleCmpLevelZero(c, float2(0.25, 0.5), 0.4); o[3] = t.SampleCmpLevelZero(c, float2(0.25, 0.5), 0.6); o[4] = t.SampleCmpLevelZero(c, float2(0.75, 0.5), 0.6);
            o[5] = dot(t.GatherCmp(c, float2(0.75, 0.5), 0.6), 1);
        })", 6);
    const float expected[] = {0.5, 0.75, 1, 0, 1, 4};
    for (UINT i = 0; i < 6; i++) NEAR_VALUE(got[i], expected[i]);
    auto pixels = gpu.pixels(target.texture);
    EQUAL(pixels[0], 0xff0000ffu); EQUAL(pixels[63], 0xff00ff00u);
}

TEST(depth_output_without_depth_target)
{
    // A pass that has no depth target can still use a shader that writes depth: the depth goes nowhere.
    auto root = gpu.plain_root();
    auto pipeline = gpu.graphics(gpu.graphics_desc(root, compile(kTriangle, L"vs_6_0"),
        compile("struct O { float4 c : SV_Target; float z : SV_Depth; }; O main() { O o; o.c = float4(0, 1, 0, 1); o.z = 0.25; return o; }", L"ps_6_0")));
    Target target(gpu);
    gpu.list->OMSetRenderTargets(1, &target.rtv, FALSE, nullptr);
    gpu.list->SetGraphicsRootSignature(root);
    gpu.list->SetPipelineState(pipeline);
    gpu.list->DrawInstanced(3, 1, 0, 0);
    EQUAL(gpu.pixels(target.texture)[0], 0xff00ff00u);
}

TEST(vertex_index_and_instance_data)
{
    auto root = gpu.plain_root();
    auto desc = gpu.graphics_desc(root, compile("struct V { float4 p : SV_Position; float4 c : COLOR; }; V main(float2 p : POSITION, float4 c : COLOR, float x : OFFSET) { V v; v.p = float4(p.x + x, p.y, 0, 1); v.c = c; return v; }", L"vs_6_0"),
                                  compile("float4 main(float4 p : SV_Position, float4 c : COLOR) : SV_Target { return c; }", L"ps_6_0"));
    D3D12_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"OFFSET", 0, DXGI_FORMAT_R16_FLOAT, 2, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 8, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
    };
    desc.InputLayout = {elements, 3};
    auto pipeline = gpu.graphics(desc);
    Target target(gpu);
    struct Vertex { float x, y; UINT colour; };
    // The first one is never used: the draw starts at vertex 1 and index 1, and at instance 1.
    std::vector<Vertex> vertices = {{9, 9, 0}, {-1, 1, 0xff0000ffu}, {-0.5, 1, 0xff0000ffu}, {-1, -1, 0xff0000ffu}, {-0.5, -1, 0xff0000ffu}};
    std::vector<USHORT> indices = {99, 0, 1, 2, 2, 1, 3, 0}, offsets = {0x4900 /* 10 */, 0, 0x3c00 /* 1 */, 0};
    auto vb = gpu.upload(vertices), ib = gpu.upload(indices), instances = gpu.upload(offsets);
    D3D12_VERTEX_BUFFER_VIEW view = {vb->GetGPUVirtualAddress(), (UINT)(vertices.size() * sizeof(Vertex)), sizeof(Vertex)}, second = {instances->GetGPUVirtualAddress(), 8, 2};
    D3D12_INDEX_BUFFER_VIEW index_view = {ib->GetGPUVirtualAddress(), 16, DXGI_FORMAT_R16_UINT};
    gpu.list->SetGraphicsRootSignature(root);
    gpu.list->SetPipelineState(pipeline);
    gpu.list->IASetVertexBuffers(0, 1, &view);
    gpu.list->IASetVertexBuffers(2, 1, &second);
    gpu.list->IASetIndexBuffer(&index_view);
    gpu.list->DrawIndexedInstanced(6, 2, 1, 1, 1);
    auto pixels = gpu.pixels(target.texture);
    EQUAL(pixels[0], 0xff0000ffu); EQUAL(pixels[15], 0xff0000ffu); EQUAL(pixels[17], 0); EQUAL(pixels[33], 0xff0000ffu); EQUAL(pixels[50], 0);
}

TEST(geometry_shader)
{
    auto root = gpu.plain_root();
    auto desc = gpu.graphics_desc(root, compile("float4 main(uint i : SV_VertexID) : POSITION { return float4(i * 0.5 - 1, 1, 0, 1); }", L"vs_6_0"),
                                  compile("float4 main(float4 p : SV_Position, float4 c : COLOR, uint id : SV_PrimitiveID) : SV_Target { return float4(c.xy, id / 255.0, 1); }", L"ps_6_0"));
    auto gs = compile(R"(struct V { float4 p : SV_Position; float4 c : COLOR; uint id : SV_PrimitiveID; };
        [maxvertexcount(4)] void main(point float4 p[1] : POSITION, uint id : SV_PrimitiveID, inout TriangleStream<V> o) {
            for (uint i = 0; i < 4; i++) { V v; v.p = p[0] + float4((i & 1) * 0.25, (i >> 1) * -2.0, 0, 0); v.c = float4(1, i >> 1, 0, 1); v.id = id + 10; o.Append(v); }
        })", L"gs_6_0");
    desc.GS = code(gs);
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT;
    auto pipeline = gpu.graphics(desc);
    Target target(gpu);
    gpu.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_POINTLIST);
    gpu.list->SetGraphicsRootSignature(root);
    gpu.list->SetPipelineState(pipeline);
    gpu.list->DrawInstanced(4, 1, 0, 0);
    auto pixels = gpu.pixels(target.texture);
    for (UINT i = 0; i < 4; i++) {
        EQUAL(pixels[i * 16 + 2] & 0xffff00ffu, 0xff0000ffu | (10 + i) << 16);
        EQUAL(pixels[i * 16 + 10], 0);
    }
    REQUIRE(((pixels[63 * 64] >> 8) & 255) > 245 && ((pixels[0] >> 8) & 255) < 10);
}

TEST(tessellation)
{
    auto root = gpu.plain_root();
    auto desc = gpu.graphics_desc(root, compile("float2 main(uint i : SV_VertexID) : POSITION { return float2(i & 1, i >> 1); }", L"vs_6_0"),
                                  compile("float4 main(float4 p : SV_Position, float2 uv : UV) : SV_Target { return float4(uv, 0, 1); }", L"ps_6_0"));
    const char *patch = R"(struct P { float2 p : POSITION; }; struct C { float edges[4] : SV_TessFactor; float inside[2] : SV_InsideTessFactor; };
        struct D { float4 p : SV_Position; float2 uv : UV; };
        C constants(InputPatch<P, 4> p) { C c; c.edges[0] = c.edges[1] = c.edges[2] = c.edges[3] = 5; c.inside[0] = c.inside[1] = 3; return c; }
        [domain("quad")] [partitioning("integer")] [outputtopology("triangle_cw")] [outputcontrolpoints(4)] [patchconstantfunc("constants")] [maxtessfactor(8)]
        P hull(InputPatch<P, 4> p, uint i : SV_OutputControlPointID) { P o; o.p = p[i].p * 0.5; return o; }
        [domain("quad")] D domain_main(C c, float2 uv : SV_DomainLocation, const OutputPatch<P, 4> p) {
            float2 at = lerp(lerp(p[0].p, p[1].p, uv.x), lerp(p[2].p, p[3].p, uv.x), uv.y);
            D d; d.p = float4(at.x * 2 - 1, 1 - at.y * 2, 0, 1); d.uv = uv; return d;
        })";
    auto hs = compile(patch, L"hs_6_0", {}, L"hull"), ds = compile(patch, L"ds_6_0", {}, L"domain_main");
    desc.HS = code(hs);
    desc.DS = code(ds);
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_PATCH;
    auto pipeline = gpu.graphics(desc);
    Target target(gpu);
    gpu.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_4_CONTROL_POINT_PATCHLIST);
    gpu.list->SetGraphicsRootSignature(root);
    gpu.list->SetPipelineState(pipeline);
    gpu.list->DrawInstanced(4, 1, 0, 0);
    auto pixels = gpu.pixels(target.texture);
    // The patch covers the upper left quarter, with a gradient that no crack interrupts.
    for (UINT y = 0; y < 64; y++) for (UINT x = 0; x < 64; x++) {
        UINT p = pixels[y * 64 + x];
        if (x >= 32 || y >= 32) { EQUAL(p, 0); continue; }
        REQUIRE(abs((int)(p & 255) - (int)((x + 0.5) * 255 / 32)) <= 2 && abs((int)(p >> 8 & 255) - (int)((y + 0.5) * 255 / 32)) <= 2);
    }
}

TEST(blending_and_two_targets)
{
    auto root = gpu.plain_root();
    auto desc = gpu.graphics_desc(root, compile(kTriangle, L"vs_6_0"),
                                  compile("struct O { float4 a : SV_Target0; float4 b : SV_Target1; }; O main(float4 p : SV_Position) { if (p.x > 32) discard; O o; o.a = float4(1, 0, 0, 0.5); o.b = float4(0.25, 0.5, 0.75, 1); return o; }", L"ps_6_0"));
    desc.NumRenderTargets = 2;
    desc.RTVFormats[1] = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BlendState.IndependentBlendEnable = TRUE;
    desc.BlendState.RenderTarget[0] = {TRUE, FALSE, D3D12_BLEND_SRC_ALPHA, D3D12_BLEND_INV_SRC_ALPHA, D3D12_BLEND_OP_ADD, D3D12_BLEND_ONE, D3D12_BLEND_ZERO, D3D12_BLEND_OP_ADD, D3D12_LOGIC_OP_NOOP, 15};
    desc.BlendState.RenderTarget[1].RenderTargetWriteMask = 5;
    auto pipeline = gpu.graphics(desc);
    Target a(gpu), b(gpu);
    gpu.list->ClearRenderTargetView(a.rtv, kGreen, 0, nullptr);
    D3D12_CPU_DESCRIPTOR_HANDLE both[] = {a.rtv, b.rtv};
    gpu.list->OMSetRenderTargets(2, both, FALSE, nullptr);
    gpu.list->SetGraphicsRootSignature(root);
    gpu.list->SetPipelineState(pipeline);
    gpu.list->DrawInstanced(3, 1, 0, 0);
    auto first = gpu.pixels(a.texture), second = gpu.pixels(b.texture);
    UINT p = first[0];
    REQUIRE(abs((int)(p & 255) - 128) <= 1 && abs((int)(p >> 8 & 255) - 128) <= 1 && abs((int)(p >> 24) - 128) <= 1);
    EQUAL(first[40], 0xff00ff00u);
    REQUIRE((second[0] & 0xff00ff00u) == 0 && abs((int)(second[0] & 255) - 64) <= 1 && abs((int)(second[0] >> 16 & 255) - 191) <= 1);
    EQUAL(second[40], 0);
}

TEST(clear_unordered_access)
{
    auto visible = gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2, true), plain = gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2);
    auto buffer = gpu.buffer(64);
    auto texture = gpu.texture(DXGI_FORMAT_R8G8B8A8_UNORM, 8, 8, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    D3D12_UNORDERED_ACCESS_VIEW_DESC raw = {};
    raw.Format = DXGI_FORMAT_R32_TYPELESS;
    raw.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    raw.Buffer.FirstElement = 4;
    raw.Buffer.NumElements = 8;
    raw.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
    for (auto heap : {visible, plain}) {
        gpu.device->CreateUnorderedAccessView(buffer, nullptr, &raw, gpu.cpu(heap, 0));
        gpu.device->CreateUnorderedAccessView(texture, nullptr, nullptr, gpu.cpu(heap, 1));
    }
    gpu.list->SetDescriptorHeaps(1, &visible);
    D3D12_GPU_DESCRIPTOR_HANDLE handle = visible->GetGPUDescriptorHandleForHeapStart();
    const UINT value[4] = {7, 7, 7, 7};
    gpu.list->ClearUnorderedAccessViewUint(handle, gpu.cpu(plain, 0), buffer, value, 0, nullptr);
    handle.ptr += gpu.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    const float colour[4] = {1, 0, 0.2, 1};
    gpu.list->ClearUnorderedAccessViewFloat(handle, gpu.cpu(plain, 1), texture, colour, 0, nullptr);
    auto words = gpu.read(buffer, 16);
    for (UINT i = 0; i < 16; i++) EQUAL(words[i], i >= 4 && i < 12 ? 7 : 0);
    for (UINT p : gpu.pixels(texture)) EQUAL(p, 0xff3300ffu);
}

TEST(groupshared_and_barriers)
{
    auto out = gpu.run(R"(RWStructuredBuffer<uint> o : register(u0); groupshared uint words[64]; groupshared uint total;
        [numthreads(64,1,1)] void main(uint3 id : SV_DispatchThreadID, uint i : SV_GroupIndex, uint3 g : SV_GroupID) {
            if (i == 0) total = 0;
            words[i] = i * (g.x + 1);
            GroupMemoryBarrierWithGroupSync();
            uint before; InterlockedAdd(total, words[63 - i], before);
            GroupMemoryBarrierWithGroupSync();
            if (i == 5) { o[g.x] = total; uint old; InterlockedCompareExchange(o[8], g.x == 99 ? 1 : 0, 0, old); InterlockedAdd(o[9], 1); }
        })", L"cs_6_0", {}, 10, {}, 4);
    for (UINT g = 0; g < 4; g++) EQUAL(out[g], 2016 * (g + 1));
    EQUAL(out[9], 4);
}
