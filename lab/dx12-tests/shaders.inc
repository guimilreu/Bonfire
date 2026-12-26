// Shader model features, from 6.0 to 6.7.

TEST(sm60_buffers)
{
    auto out = gpu.run(R"(StructuredBuffer<uint> i : register(t0); RWStructuredBuffer<uint> o : register(u0);
        [numthreads(8,1,1)] void main(uint3 id : SV_DispatchThreadID) { o[id.x] = i[id.x] * 3 + id.x; })",
        L"cs_6_0", {1, 2, 3, 4, 5, 6, 7, 8}, 8);
    for (UINT i = 0; i < 8; i++) EQUAL(out[i], (i + 1) * 3 + i);
}

TEST(sm60_wave_ops)
{
    auto out = gpu.run(R"(RWStructuredBuffer<uint> o : register(u0);
        [numthreads(32,1,1)] void main(uint3 id : SV_DispatchThreadID) {
            uint n = WaveActiveCountBits(true), sum = WaveActiveSum(1u), before = WavePrefixSum(1u);
            uint first = WaveReadLaneFirst(id.x), most = WaveActiveMax(WaveGetLaneIndex());
            bool all_same = WaveActiveAllEqual(WaveGetLaneCount());
            o[id.x] = (sum == n) + (before == WavePrefixCountBits(true)) * 2 + (first <= id.x) * 4 + (most < WaveGetLaneCount()) * 8
                + all_same * 16 + (countbits(WaveActiveBallot(true).x) == min(n, 32)) * 32
                + (WaveActiveAnyTrue(id.x == first)) * 64 + (WaveActiveBitOr(1u << WaveGetLaneIndex()) != 0) * 128;
        })", L"cs_6_0", {}, 32);
    for (UINT v : out) EQUAL(v, 255);
}

TEST(sm60_int64)
{
    auto out = gpu.run(R"(RWStructuredBuffer<uint> o : register(u0); StructuredBuffer<uint> i : register(t0);
        [numthreads(1,1,1)] void main() {
            uint64_t a = ((uint64_t)i[0] << 32) | i[1]; uint64_t b = a * 3 + 7;
            o[0] = (uint)b; o[1] = (uint)(b >> 32); o[2] = firstbitlow(a); o[3] = (uint)(a % 1000);
        })", L"cs_6_0", {0x12, 0x80000000u}, 4);
    UINT64 a = (0x12ull << 32) | 0x80000000u, b = a * 3 + 7;
    EQUAL(out[0], (UINT)b); EQUAL(out[1], (UINT)(b >> 32)); EQUAL(out[2], 31); EQUAL(out[3], (UINT)(a % 1000));
}

TEST(sm60_typed_uav_and_counter)
{
    // An append buffer through a descriptor table, with its hidden counter in a separate resource.
    D3D12_DESCRIPTOR_RANGE range = {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 2, 0, 0, 0};
    D3D12_ROOT_PARAMETER param = {};
    param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    param.DescriptorTable = {1, &range};
    auto root = gpu.root({1, &param, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE});
    auto pipeline = gpu.compute(root, compile(R"(AppendStructuredBuffer<uint> list : register(u0); RWBuffer<float4> typed : register(u1);
        [numthreads(16,1,1)] void main(uint3 id : SV_DispatchThreadID) { if (id.x & 1) list.Append(id.x); typed[id.x] = id.x / 15.0; })", L"cs_6_0"));
    auto items = gpu.buffer(256), counter = gpu.buffer(256), typed = gpu.buffer(256);
    auto heap = gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 2, true);
    D3D12_UNORDERED_ACCESS_VIEW_DESC view = {};
    view.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
    view.Buffer.NumElements = 16;
    view.Buffer.StructureByteStride = 4;
    gpu.device->CreateUnorderedAccessView(items, counter, &view, gpu.cpu(heap, 0));
    view.Buffer.StructureByteStride = 0;
    view.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    gpu.device->CreateUnorderedAccessView(typed, nullptr, &view, gpu.cpu(heap, 1));
    auto zero = gpu.upload(std::vector<UINT>{0});
    gpu.list->CopyBufferRegion(counter, 0, zero, 0, 4);
    gpu.list->SetPipelineState(pipeline);
    gpu.list->SetDescriptorHeaps(1, &heap);
    gpu.list->SetComputeRootSignature(root);
    gpu.list->SetComputeRootDescriptorTable(0, heap->GetGPUDescriptorHandleForHeapStart());
    gpu.list->Dispatch(1, 1, 1);
    EQUAL(gpu.read(counter, 1)[0], 8);
    UINT sum = 0;
    for (UINT v : gpu.read(items, 8)) sum += v;
    EQUAL(sum, 64);
    auto colours = gpu.read(typed, 16);
    EQUAL(colours[15], 0xffffffffu); EQUAL(colours[0], 0); EQUAL(colours[5] & 255, 85);
}

GAP(sm61_barycentrics)
{
    auto root = gpu.plain_root();
    auto vs = compile("float4 main(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1); }", L"vs_6_1");
    auto ps = compile("float4 main(float4 p : SV_Position, float3 b : SV_Barycentrics) : SV_Target { return float4(b, 1); }", L"ps_6_1");
    auto pipeline = gpu.graphics(gpu.graphics_desc(root, vs, ps));
    Target target(gpu);
    gpu.list->SetGraphicsRootSignature(root);
    gpu.list->SetPipelineState(pipeline);
    gpu.list->DrawInstanced(3, 1, 0, 0);
    auto pixels = gpu.pixels(target.texture);
    // At the first vertex the weight is all on it; the three weights always add up to one.
    REQUIRE((pixels[0] & 255) > 250);
    for (UINT p : pixels) { UINT sum = (p & 255) + ((p >> 8) & 255) + ((p >> 16) & 255); REQUIRE(sum >= 253 && sum <= 257); }
    REQUIRE(((pixels[63] >> 8) & 255) > 120);
}

GAP(sm61_attribute_at_vertex)
{
    auto root = gpu.plain_root();
    auto vs = compile("struct V { float4 p : SV_Position; nointerpolation float v : V; }; V main(uint i : SV_VertexID) { V o; o.p = float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1); o.v = (i + 1) * 0.2; return o; }", L"vs_6_1");
    auto ps = compile("float4 main(float4 p : SV_Position, nointerpolation float v : V) : SV_Target { return float4(GetAttributeAtVertex(v, 0), GetAttributeAtVertex(v, 1), GetAttributeAtVertex(v, 2), 1); }", L"ps_6_1");
    auto pipeline = gpu.graphics(gpu.graphics_desc(root, vs, ps));
    Target target(gpu);
    gpu.list->SetGraphicsRootSignature(root);
    gpu.list->SetPipelineState(pipeline);
    gpu.list->DrawInstanced(3, 1, 0, 0);
    EQUAL(gpu.pixels(target.texture)[0], 0xff996633u);
}

TEST(sm62_16bit_types)
{
    auto out = gpu.run(R"(ByteAddressBuffer i : register(t0); RWByteAddressBuffer o : register(u0);
        [numthreads(1,1,1)] void main() {
            float16_t2 h = i.Load<float16_t2>(0); uint16_t2 u = i.Load<uint16_t2>(4);
            o.Store<float16_t2>(0, h * (float16_t)2); o.Store<uint16_t2>(4, u + (uint16_t)65535);
            o.Store(8, asuint((float)(h.x + h.y))); o.Store(12, (uint)f16tof32(f32tof16(3.0)));
        })", L"cs_6_2", {0x40003c00u /* 1.0, 2.0 */, 0x00050001u}, 4, {L"-enable-16bit-types"});
    EQUAL(out[0], 0x44004000u); EQUAL(out[1], 0x00040000u); EQUAL(as_float(out[2]), 3.0f); EQUAL(out[3], 3);
}

TEST(sm64_dot_products)
{
    auto out = gpu.run(R"(StructuredBuffer<uint> i : register(t0); RWStructuredBuffer<uint> o : register(u0);
        [numthreads(1,1,1)] void main() {
            o[0] = dot4add_u8packed(i[0], i[1], 10); o[1] = dot4add_i8packed(i[0], i[1], 10);
            o[2] = asuint(dot2add((half2)asfloat(uint2(i[2], i[3])), half2(2, 4), 1.0));
        })", L"cs_6_4", {0xff020304u, 0x02030405u, as_uint(1.5f), as_uint(2.5f)}, 3, {L"-enable-16bit-types"});
    EQUAL(out[0], 255 * 2 + 2 * 3 + 3 * 4 + 4 * 5 + 10);
    EQUAL((int)out[1], -2 + 2 * 3 + 3 * 4 + 4 * 5 + 10);
    EQUAL(as_float(out[2]), 14.0f);
}

TEST(sm65_wave_multi_prefix)
{
    auto out = gpu.run(R"(RWStructuredBuffer<uint> o : register(u0);
        [numthreads(32,1,1)] void main(uint3 id : SV_DispatchThreadID) {
            uint key = id.x % 3; uint4 mask = WaveMatch(key);
            uint before = 0, product = 1, bits = 0;
            uint lane = WaveGetLaneIndex();
            for (uint i = 0; i < lane; i++) if (mask[i / 32] & (1u << (i % 32))) { before += i + 1; bits++; product *= 2; }
            o[id.x] = (WaveMultiPrefixSum(lane + 1, mask) == before) + (WaveMultiPrefixCountBits(true, mask) == bits) * 2
                + (WaveMultiPrefixProduct(2u, mask) == product) * 4;
        })", L"cs_6_5", {}, 32);
    for (UINT v : out) EQUAL(v, 7);
}

TEST(sm66_pack_unpack)
{
    auto out = gpu.run(R"(StructuredBuffer<uint> i : register(t0); RWStructuredBuffer<uint> o : register(u0);
        [numthreads(1,1,1)] void main() {
            int4 s = unpack_s8s32((int8_t4_packed)i[0]); uint4 u = unpack_u8u32((uint8_t4_packed)i[0]);
            o[0] = (uint)(s.x + s.y + s.z + s.w); o[1] = u.x + u.y + u.z + u.w;
            o[2] = (uint)pack_u8(uint4(1, 2, 3, 260)); o[3] = (uint)pack_clamp_u8(int4(-5, 2, 300, 4)); o[4] = (uint)pack_clamp_s8(int4(-500, 2, 300, -4));
        })", L"cs_6_6", {0xff7f0201u}, 5);
    EQUAL((int)out[0], 1 + 2 + 127 - 1); EQUAL(out[1], 1 + 2 + 127 + 255);
    EQUAL(out[2], 0x04030201u); EQUAL(out[3], 0x04ff0200u); EQUAL(out[4], 0xfc7f0280u);
}

TEST(sm66_plain_shader)
{
    // From 6.6 on, every resource goes through createHandleFromBinding and annotateHandle.
    auto out = gpu.run(R"(cbuffer C : register(b0) { uint4 c; }; ByteAddressBuffer i : register(t0); RWStructuredBuffer<uint2> o : register(u0);
        [numthreads(4,1,1)] void main(uint3 id : SV_DispatchThreadID) { o[id.x] = uint2(i.Load(id.x * 4) + c.x, id.x); })",
        L"cs_6_6", {10, 20, 30, 40}, 8);
    for (UINT i = 0; i < 4; i++) { EQUAL(out[i * 2], (i + 1) * 10); EQUAL(out[i * 2 + 1], i); }
}

static ID3D12DescriptorHeap *numbered_buffers(Gpu &gpu, UINT count, UINT output_index, ID3D12Resource *output)
{
    auto heap = gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, count, true);
    for (UINT i = 0; i < count; i++) {
        if (i == output_index) {
            D3D12_UNORDERED_ACCESS_VIEW_DESC view = {};
            view.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            view.Buffer.NumElements = 32;
            view.Buffer.StructureByteStride = 4;
            gpu.device->CreateUnorderedAccessView(output, nullptr, &view, gpu.cpu(heap, i));
            continue;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC view = {};
        view.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.Buffer.NumElements = 4;
        view.Buffer.StructureByteStride = 4;
        gpu.device->CreateShaderResourceView(gpu.upload(std::vector<UINT>{i * 100, 0, 0, 0}), &view, gpu.cpu(heap, i));
    }
    return heap;
}

TEST(bindless_unbounded_table)
{
    auto out = gpu.buffer(256);
    auto heap = numbered_buffers(gpu, 9, 0, out);
    D3D12_DESCRIPTOR_RANGE ranges[2] = {{D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0}, {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, ~0u, 0, 1, 1}};
    D3D12_ROOT_PARAMETER param = {};
    param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    param.DescriptorTable = {2, ranges};
    auto root = gpu.root({1, &param, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE});
    auto pipeline = gpu.compute(root, compile(R"(StructuredBuffer<uint> all[] : register(t0, space1); RWStructuredBuffer<uint> o : register(u0);
        [numthreads(8,1,1)] void main(uint3 id : SV_DispatchThreadID) { o[id.x] = all[NonUniformResourceIndex(7 - id.x)][0]; })", L"cs_6_0"));
    gpu.list->SetPipelineState(pipeline);
    gpu.list->SetDescriptorHeaps(1, &heap);
    gpu.list->SetComputeRootSignature(root);
    gpu.list->SetComputeRootDescriptorTable(0, heap->GetGPUDescriptorHandleForHeapStart());
    gpu.list->Dispatch(1, 1, 1);
    auto got = gpu.read(out, 8);
    for (UINT i = 0; i < 8; i++) EQUAL(got[i], (8 - i) * 100);
}

TEST(sm66_descriptor_heap_indexing)
{
    auto out = gpu.buffer(256);
    auto heap = numbered_buffers(gpu, 9, 3, out);
    auto root = gpu.plain_root(D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED);
    auto pipeline = gpu.compute(root, compile(R"(cbuffer C : register(b0) { uint target; };
        [numthreads(3,1,1)] void main(uint3 id : SV_DispatchThreadID) {
            StructuredBuffer<uint> i = ResourceDescriptorHeap[NonUniformResourceIndex(id.x + 4)];
            RWStructuredBuffer<uint> o = ResourceDescriptorHeap[target];
            o[id.x] = i[0];
        })", L"cs_6_6"));
    gpu.list->SetPipelineState(pipeline);
    gpu.list->SetDescriptorHeaps(1, &heap);
    gpu.list->SetComputeRootSignature(root);
    gpu.list->SetComputeRoot32BitConstant(0, 3, 0);
    gpu.list->Dispatch(1, 1, 1);
    auto got = gpu.read(out, 3);
    for (UINT i = 0; i < 3; i++) EQUAL(got[i], (i + 4) * 100);
}

TEST(sm66_texture_and_sampler_heap)
{
    auto root = gpu.plain_root((D3D12_ROOT_SIGNATURE_FLAGS)(D3D12_ROOT_SIGNATURE_FLAG_CBV_SRV_UAV_HEAP_DIRECTLY_INDEXED | D3D12_ROOT_SIGNATURE_FLAG_SAMPLER_HEAP_DIRECTLY_INDEXED));
    auto heap = gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 4, true), samplers = gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 4, true);
    auto texture = gpu.texture(DXGI_FORMAT_R8G8B8A8_UNORM, 2, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    auto rtv = gpu.cpu(gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1));
    gpu.device->CreateRenderTargetView(texture, nullptr, rtv);
    const float white[4] = {1, 1, 1, 1}, black[4] = {};
    D3D12_RECT right = {1, 0, 2, 1};
    gpu.list->ClearRenderTargetView(rtv, black, 0, nullptr);
    gpu.list->ClearRenderTargetView(rtv, white, 1, &right);
    gpu.device->CreateShaderResourceView(texture, nullptr, gpu.cpu(heap, 2));
    D3D12_SAMPLER_DESC sampler = {};
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD = 16;
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    gpu.device->CreateSampler(&sampler, gpu.cpu(samplers, 1));
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
    gpu.device->CreateSampler(&sampler, gpu.cpu(samplers, 3));
    auto pipeline = gpu.compute(root, compile(R"(RWStructuredBuffer<float> o : register(u0);
        [numthreads(1,1,1)] void main() {
            Texture2D<float4> t = ResourceDescriptorHeap[2]; SamplerState soft = SamplerDescriptorHeap[1], hard = SamplerDescriptorHeap[3];
            o[0] = t.SampleLevel(soft, float2(0.5, 0.5), 0).x; o[1] = t.SampleLevel(hard, float2(0.4, 0.5), 0).x; o[2] = t.Load(int3(1, 0, 0)).x;
        })", L"cs_6_6"));
    auto out = gpu.buffer(256);
    ID3D12DescriptorHeap *heaps[] = {heap, samplers};
    gpu.list->SetPipelineState(pipeline);
    gpu.list->SetDescriptorHeaps(2, heaps);
    gpu.list->SetComputeRootSignature(root);
    gpu.list->SetComputeRootUnorderedAccessView(2, out->GetGPUVirtualAddress());
    gpu.list->Dispatch(1, 1, 1);
    auto got = gpu.read<float>(out, 3);
    REQUIRE(fabs(got[0] - 0.5) < 0.01); EQUAL(got[1], 0); EQUAL(got[2], 1);
}

TEST(sm66_atomic64)
{
    auto out = gpu.run(R"(RWStructuredBuffer<uint64_t> o : register(u0);
        [numthreads(32,1,1)] void main(uint3 id : SV_DispatchThreadID) { InterlockedMax(o[0], ((uint64_t)id.x << 32) | 7); })", L"cs_6_6", {}, 2);
    EQUAL(out[1], 31); EQUAL(out[0], 7);
}

TEST(sm66_atomic64_operations)
{
    // Metal has no 64-bit atomic that returns the old value, and no signed one, so those do not exist here.
    auto out = gpu.run(R"(RWByteAddressBuffer o : register(u0);
        [numthreads(32,1,1)] void main(uint3 id : SV_DispatchThreadID) {
            o.InterlockedMax64(0, ((uint64_t)id.x << 40) | 5); o.InterlockedOr64(8, (uint64_t)1 << (id.x + 16));
        })", L"cs_6_6", {}, 4);
    EQUAL(out[0], 5); EQUAL(out[1], 31u << 8);
    EQUAL(out[2], 0xffff0000u); EQUAL(out[3], 0xffffu);
}

TEST(sm66_atomic64_add)
{
    auto out = gpu.run(R"(RWStructuredBuffer<uint64_t> o : register(u0);
        [numthreads(32,1,1)] void main(uint3 id : SV_DispatchThreadID) { InterlockedAdd(o[0], (uint64_t)1 << 31); })", L"cs_6_6", {}, 2);
    EQUAL(out[0], 0); EQUAL(out[1], 16);
}

TEST(unbounded_uav_and_cbv_tables)
{
    auto heap = gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 40, true);
    std::vector<ID3D12Resource *> outputs;
    for (UINT i = 0; i < 20; i++) {
        D3D12_UNORDERED_ACCESS_VIEW_DESC view = {};
        view.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
        view.Buffer.NumElements = 4;
        view.Buffer.StructureByteStride = 4;
        outputs.push_back(gpu.buffer(256));
        gpu.device->CreateUnorderedAccessView(outputs[i], nullptr, &view, gpu.cpu(heap, i));
        D3D12_CONSTANT_BUFFER_VIEW_DESC constants = {gpu.upload(std::vector<UINT>(64, i * 7 + 1))->GetGPUVirtualAddress(), 256};
        gpu.device->CreateConstantBufferView(&constants, gpu.cpu(heap, 20 + i));
    }
    D3D12_DESCRIPTOR_RANGE uavs = {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, ~0u, 0, 0, 0}, cbvs = {D3D12_DESCRIPTOR_RANGE_TYPE_CBV, ~0u, 0, 1, 0};
    D3D12_ROOT_PARAMETER params[2] = {};
    params[0].ParameterType = params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable = {1, &uavs};
    params[1].DescriptorTable = {1, &cbvs};
    auto root = gpu.root({2, params, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE});
    auto pipeline = gpu.compute(root, compile(R"(struct C { uint v; }; ConstantBuffer<C> c[] : register(b0, space1); RWStructuredBuffer<uint> o[] : register(u0);
        [numthreads(20,1,1)] void main(uint3 id : SV_DispatchThreadID) { o[NonUniformResourceIndex(id.x)][1] = c[NonUniformResourceIndex(19 - id.x)].v; })", L"cs_6_0"));
    gpu.list->SetPipelineState(pipeline);
    gpu.list->SetDescriptorHeaps(1, &heap);
    gpu.list->SetComputeRootSignature(root);
    D3D12_GPU_DESCRIPTOR_HANDLE start = heap->GetGPUDescriptorHandleForHeapStart();
    gpu.list->SetComputeRootDescriptorTable(0, start);
    start.ptr += 20 * gpu.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    gpu.list->SetComputeRootDescriptorTable(1, start);
    gpu.list->Dispatch(1, 1, 1);
    for (UINT i = 0; i < 20; i++) EQUAL(gpu.read(outputs[i], 2)[1], (19 - i) * 7 + 1);
}

TEST(sm66_quad_and_helper_lanes)
{
    auto root = gpu.plain_root();
    auto vs = compile("float4 main(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1); }", L"vs_6_6");
    auto ps = compile("float4 main(float4 p : SV_Position) : SV_Target { bool any_left = QuadReadAcrossX(p.x) != p.x; return float4(IsHelperLane() ? 0 : 1, any_left, ddx_fine(p.x), 1); }", L"ps_6_6");
    auto pipeline = gpu.graphics(gpu.graphics_desc(root, vs, ps));
    Target target(gpu);
    gpu.list->SetGraphicsRootSignature(root);
    gpu.list->SetPipelineState(pipeline);
    gpu.list->DrawInstanced(3, 1, 0, 0);
    for (UINT p : gpu.pixels(target.texture)) EQUAL(p, 0xffffffffu);
}

TEST(sm67_quad_any_all)
{
    auto root = gpu.plain_root();
    auto vs = compile("float4 main(uint i : SV_VertexID) : SV_Position { return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0, 1); }", L"vs_6_7");
    auto ps = compile("float4 main(float4 p : SV_Position) : SV_Target { bool one = ((uint)p.x & 1) == 0 && ((uint)p.y & 1) == 0; return float4(QuadAny(one), QuadAll(one), QuadAll(p.x > 0), 1); }", L"ps_6_7");
    auto pipeline = gpu.graphics(gpu.graphics_desc(root, vs, ps));
    Target target(gpu);
    gpu.list->SetGraphicsRootSignature(root);
    gpu.list->SetPipelineState(pipeline);
    gpu.list->DrawInstanced(3, 1, 0, 0);
    for (UINT p : gpu.pixels(target.texture)) EQUAL(p, 0xffff00ffu);
}
