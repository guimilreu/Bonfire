// Command lists, queues, resources and device calls.

TEST(draw_colour)
{
    ColourPass pass(gpu);
    Target target(gpu);
    gpu.list->SetGraphicsRootSignature(pass.root);
    gpu.list->SetPipelineState(pass.pipeline);
    gpu.list->SetGraphicsRoot32BitConstants(0, 4, kRed, 0);
    gpu.list->DrawInstanced(3, 1, 0, 0);
    for (UINT p : gpu.pixels(target.texture)) EQUAL(p, 0xff0000ffu);
}

TEST(clear_with_empty_rect_list)
{
    // A pointer with a count of zero means the whole view.
    Target target(gpu);
    D3D12_RECT unused = {};
    gpu.list->ClearRenderTargetView(target.rtv, kRed, 0, &unused);
    for (UINT p : gpu.pixels(target.texture)) EQUAL(p, 0xff0000ffu);
}

TEST(draw_with_null_depth_view)
{
    ColourPass pass(gpu);
    Target target(gpu);
    auto dsv = gpu.cpu(gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1));
    D3D12_DEPTH_STENCIL_VIEW_DESC view = {};
    view.Format = DXGI_FORMAT_D32_FLOAT;
    view.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    gpu.device->CreateDepthStencilView(nullptr, &view, dsv);
    gpu.list->OMSetRenderTargets(1, &target.rtv, FALSE, &dsv);
    gpu.list->SetGraphicsRootSignature(pass.root);
    gpu.list->SetPipelineState(pass.pipeline);
    gpu.list->SetGraphicsRoot32BitConstants(0, 4, kGreen, 0);
    gpu.list->DrawInstanced(3, 1, 0, 0);
    for (UINT p : gpu.pixels(target.texture)) EQUAL(p, 0xff00ff00u);
}

TEST(long_command_list)
{
    // Root arguments of this many dispatches do not fit in the first 4 MB block of the allocator.
    auto root = gpu.plain_root();
    auto pipeline = gpu.compute(root, compile(R"(cbuffer C : register(b0) { uint n; }; RWStructuredBuffer<uint> o : register(u0);
        [numthreads(1,1,1)] void main() { o[0] += 1; o[1] = n; })", L"cs_6_0"));
    auto out = gpu.buffer(256), zero = gpu.upload(std::vector<UINT>{0, 0});
    const UINT count = 100000;
    for (UINT round = 1; round <= 2; round++) {
        gpu.list->CopyBufferRegion(out, 0, zero, 0, 8);
        gpu.list->SetPipelineState(pipeline);
        gpu.list->SetComputeRootSignature(root);
        gpu.list->SetComputeRootUnorderedAccessView(2, out->GetGPUVirtualAddress());
        D3D12_RESOURCE_BARRIER barrier = {};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        for (UINT i = 1; i <= count; i++) {
            gpu.list->SetComputeRoot32BitConstant(0, i, 0);
            gpu.list->Dispatch(1, 1, 1);
            gpu.list->ResourceBarrier(1, &barrier);
        }
        auto got = gpu.read(out, 2);
        EQUAL(got[0], count); EQUAL(got[1], count);
    }
}

TEST(bundle)
{
    ColourPass pass(gpu);
    Target target(gpu);
    ID3D12CommandAllocator *allocator = nullptr;
    ID3D12GraphicsCommandList *bundle = nullptr;
    OK(gpu.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_BUNDLE, IID_PPV_ARGS(&allocator)));
    OK(gpu.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_BUNDLE, allocator, pass.pipeline, IID_PPV_ARGS(&bundle)));
    EQUAL(bundle->GetType(), D3D12_COMMAND_LIST_TYPE_BUNDLE);
    bundle->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    bundle->DrawInstanced(3, 1, 0, 0);
    OK(bundle->Close());
    gpu.list->SetGraphicsRootSignature(pass.root);
    gpu.list->SetGraphicsRoot32BitConstants(0, 4, kRed, 0);
    gpu.list->ExecuteBundle(bundle);
    // The same bundle again, with other root constants and only on the right half: both are inherited.
    D3D12_RECT right = {32, 0, 64, 64};
    gpu.list->RSSetScissorRects(1, &right);
    gpu.list->SetGraphicsRoot32BitConstants(0, 4, kGreen, 0);
    gpu.list->ExecuteBundle(bundle);
    auto pixels = gpu.pixels(target.texture);
    EQUAL(pixels[0], 0xff0000ffu); EQUAL(pixels[63], 0xff00ff00u);
}

GAP(predication)
{
    ColourPass pass(gpu);
    Target target(gpu);
    auto values = gpu.upload(std::vector<UINT64>{0, 1});
    auto draw = [&](UINT64 offset, D3D12_PREDICATION_OP op, LONG left) {
        D3D12_RECT rect = {left, 0, left + 16, 64};
        gpu.list->RSSetScissorRects(1, &rect);
        gpu.list->SetPredication(values, offset, op);
        gpu.list->DrawInstanced(3, 1, 0, 0);
    };
    gpu.list->SetGraphicsRootSignature(pass.root);
    gpu.list->SetPipelineState(pass.pipeline);
    gpu.list->SetGraphicsRoot32BitConstants(0, 4, kRed, 0);
    draw(0, D3D12_PREDICATION_OP_EQUAL_ZERO, 0);       // zero: skipped
    draw(8, D3D12_PREDICATION_OP_EQUAL_ZERO, 16);      // not zero: drawn
    draw(0, D3D12_PREDICATION_OP_NOT_EQUAL_ZERO, 32);  // zero: drawn
    gpu.list->SetPredication(nullptr, 0, D3D12_PREDICATION_OP_EQUAL_ZERO);
    D3D12_RECT rect = {48, 0, 64, 64};
    gpu.list->RSSetScissorRects(1, &rect);
    gpu.list->DrawInstanced(3, 1, 0, 0);
    auto pixels = gpu.pixels(target.texture);
    EQUAL(pixels[0], 0); EQUAL(pixels[16], 0xff0000ffu); EQUAL(pixels[32], 0xff0000ffu); EQUAL(pixels[48], 0xff0000ffu);
}

TEST(timestamps)
{
    UINT64 frequency = 0, gpu_time = 0, cpu_time = 0;
    OK(gpu.queue->GetTimestampFrequency(&frequency));
    REQUIRE(frequency >= 1000000);
    OK(gpu.queue->GetClockCalibration(&gpu_time, &cpu_time));
    REQUIRE(gpu_time && cpu_time);
    D3D12_QUERY_HEAP_DESC desc = {D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 4, 0};
    ID3D12QueryHeap *heap = nullptr;
    OK(gpu.device->CreateQueryHeap(&desc, IID_PPV_ARGS(&heap)));
    auto root = gpu.plain_root();
    auto pipeline = gpu.compute(root, compile(R"(cbuffer C : register(b0) { uint n; }; RWStructuredBuffer<uint> o : register(u0);
        [numthreads(64,1,1)] void main(uint3 id : SV_DispatchThreadID) { uint x = id.x + 1; for (uint i = 0; i < n; i++) x = x * 1664525 + 1013904223; o[id.x & 31] = x; })", L"cs_6_0"));
    auto out = gpu.buffer(256), result = gpu.buffer(256, D3D12_HEAP_TYPE_READBACK);
    gpu.list->SetPipelineState(pipeline);
    gpu.list->SetComputeRootSignature(root);
    gpu.list->SetComputeRootUnorderedAccessView(2, out->GetGPUVirtualAddress());
    gpu.list->EndQuery(heap, D3D12_QUERY_TYPE_TIMESTAMP, 0);
    gpu.list->SetComputeRoot32BitConstant(0, 2000, 0);
    gpu.list->Dispatch(64, 1, 1);
    gpu.list->EndQuery(heap, D3D12_QUERY_TYPE_TIMESTAMP, 1);
    gpu.list->SetComputeRoot32BitConstant(0, 200000, 0);
    gpu.list->Dispatch(64, 1, 1);
    gpu.list->EndQuery(heap, D3D12_QUERY_TYPE_TIMESTAMP, 2);
    gpu.list->ResolveQueryData(heap, D3D12_QUERY_TYPE_TIMESTAMP, 0, 3, result, 0);
    gpu.flush();
    UINT64 *times = nullptr;
    OK(result->Map(0, nullptr, (void **)&times));
    double small = (times[1] - times[0]) * 1000.0 / frequency, large = (times[2] - times[1]) * 1000.0 / frequency;
    printf("     timestamps: %.3f ms and %.3f ms\n", small, large);
    REQUIRE(times[0] && times[1] > times[0] && times[2] > times[1]);
    REQUIRE(large > small * 5 && large < 2000);
    UINT64 now = 0;
    OK(gpu.queue->GetClockCalibration(&now, &cpu_time));
    REQUIRE(times[0] > gpu_time && times[2] < now);
}

TEST(occlusion_query)
{
    ColourPass pass(gpu);
    Target target(gpu);
    D3D12_QUERY_HEAP_DESC desc = {D3D12_QUERY_HEAP_TYPE_OCCLUSION, 2, 0};
    ID3D12QueryHeap *heap = nullptr;
    OK(gpu.device->CreateQueryHeap(&desc, IID_PPV_ARGS(&heap)));
    auto result = gpu.buffer(256);
    gpu.list->SetGraphicsRootSignature(pass.root);
    gpu.list->SetPipelineState(pass.pipeline);
    gpu.list->BeginQuery(heap, D3D12_QUERY_TYPE_OCCLUSION, 0);
    gpu.list->DrawInstanced(3, 1, 0, 0);
    gpu.list->EndQuery(heap, D3D12_QUERY_TYPE_OCCLUSION, 0);
    gpu.list->BeginQuery(heap, D3D12_QUERY_TYPE_OCCLUSION, 1);
    gpu.list->EndQuery(heap, D3D12_QUERY_TYPE_OCCLUSION, 1);
    gpu.list->ResolveQueryData(heap, D3D12_QUERY_TYPE_OCCLUSION, 0, 2, result, 0);
    auto got = gpu.read<UINT64>(result, 2);
    EQUAL(got[0], 64 * 64); EQUAL(got[1], 0);
}

struct Multisampled {
    ID3D12Resource *texture;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv;
    // The left half is red and the right one green.
    Multisampled(Gpu &gpu)
    {
        ColourPass pass(gpu, 4);
        texture = gpu.texture(DXGI_FORMAT_R8G8B8A8_UNORM, 64, 64, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 4);
        rtv = gpu.cpu(gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1));
        gpu.device->CreateRenderTargetView(texture, nullptr, rtv);
        gpu.list->ClearRenderTargetView(rtv, kGreen, 0, nullptr);
        gpu.list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        D3D12_RECT left = {0, 0, 32, 64};
        gpu.list->RSSetScissorRects(1, &left);
        gpu.list->SetGraphicsRootSignature(pass.root);
        gpu.list->SetPipelineState(pass.pipeline);
        gpu.list->SetGraphicsRoot32BitConstants(0, 4, kRed, 0);
        gpu.list->DrawInstanced(3, 1, 0, 0);
    }
};

TEST(msaa_resolve)
{
    Target target(gpu), region(gpu);
    Multisampled source(gpu);
    gpu.list->ResolveSubresource(target.texture, 0, source.texture, 0, DXGI_FORMAT_R8G8B8A8_UNORM);
    ID3D12GraphicsCommandList1 *list1 = nullptr;
    OK(gpu.list->QueryInterface(IID_PPV_ARGS(&list1)));
    list1->ResolveSubresourceRegion(region.texture, 0, 0, 0, source.texture, 0, nullptr, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOLVE_MODE_AVERAGE);
    for (auto texture : {target.texture, region.texture}) {
        auto pixels = gpu.pixels(texture);
        EQUAL(pixels[0], 0xff0000ffu); EQUAL(pixels[63], 0xff00ff00u);
    }
}

GAP(msaa_resolve_part)
{
    Target target(gpu);
    Multisampled source(gpu);
    ID3D12GraphicsCommandList1 *list1 = nullptr;
    OK(gpu.list->QueryInterface(IID_PPV_ARGS(&list1)));
    D3D12_RECT middle = {16, 0, 48, 32};
    list1->ResolveSubresourceRegion(target.texture, 0, 8, 4, source.texture, 0, &middle, DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOLVE_MODE_AVERAGE);
    auto part = gpu.pixels(target.texture);
    EQUAL(part[0], 0); EQUAL(part[4 * 64 + 8], 0xff0000ffu); EQUAL(part[4 * 64 + 8 + 31], 0xff00ff00u); EQUAL(part[4 * 64 + 8 + 32], 0); EQUAL(part[36 * 64 + 8], 0);
}

TEST(clears_before_and_between_draws)
{
    // A clear right before a pass can become its load action, but one after a draw, or of a part, can not.
    ColourPass pass(gpu);
    Target a(gpu), b(gpu);
    auto draw = [&](LONG left, const float *colour) {
        D3D12_RECT rect = {left, 0, left + 16, 64};
        gpu.list->RSSetScissorRects(1, &rect);
        gpu.list->SetGraphicsRootSignature(pass.root);
        gpu.list->SetPipelineState(pass.pipeline);
        gpu.list->SetGraphicsRoot32BitConstants(0, 4, colour, 0);
        gpu.list->DrawInstanced(3, 1, 0, 0);
    };
    const float blue[4] = {0, 0, 1, 1};
    D3D12_RECT part = {48, 0, 64, 64};
    gpu.list->ClearRenderTargetView(a.rtv, kRed, 0, nullptr);
    gpu.list->ClearRenderTargetView(b.rtv, kGreen, 0, nullptr);
    gpu.list->ClearRenderTargetView(a.rtv, blue, 0, nullptr);
    gpu.list->ClearRenderTargetView(a.rtv, kGreen, 1, &part);
    gpu.list->OMSetRenderTargets(1, &a.rtv, FALSE, nullptr);
    draw(0, kRed);
    gpu.list->OMSetRenderTargets(1, &b.rtv, FALSE, nullptr);
    draw(0, kRed);
    gpu.list->ClearRenderTargetView(b.rtv, blue, 0, nullptr);
    draw(16, kRed);
    auto first = gpu.pixels(a.texture), second = gpu.pixels(b.texture);
    EQUAL(first[0], 0xff0000ffu); EQUAL(first[16], 0xffff0000u); EQUAL(first[48], 0xff00ff00u);
    EQUAL(second[0], 0xffff0000u); EQUAL(second[16], 0xff0000ffu); EQUAL(second[48], 0xffff0000u);
}

TEST(render_pass)
{
    ID3D12GraphicsCommandList4 *list4 = nullptr;
    OK(gpu.list->QueryInterface(IID_PPV_ARGS(&list4)));
    ColourPass pass(gpu);
    Target target(gpu);
    auto run = [&](D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE type, const D3D12_RECT &rect, const float *colour) {
        D3D12_RENDER_PASS_RENDER_TARGET_DESC rt = {};
        rt.cpuDescriptor = target.rtv;
        rt.BeginningAccess.Type = type;
        rt.BeginningAccess.Clear.ClearValue = {DXGI_FORMAT_R8G8B8A8_UNORM, {{0, 0, 1, 1}}};
        rt.EndingAccess.Type = D3D12_RENDER_PASS_ENDING_ACCESS_TYPE_PRESERVE;
        list4->BeginRenderPass(1, &rt, nullptr, D3D12_RENDER_PASS_FLAG_NONE);
        list4->RSSetScissorRects(1, &rect);
        list4->SetGraphicsRootSignature(pass.root);
        list4->SetPipelineState(pass.pipeline);
        list4->SetGraphicsRoot32BitConstants(0, 4, colour, 0);
        list4->DrawInstanced(3, 1, 0, 0);
        list4->EndRenderPass();
    };
    run(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_CLEAR, {0, 0, 16, 64}, kRed);
    run(D3D12_RENDER_PASS_BEGINNING_ACCESS_TYPE_PRESERVE, {16, 0, 32, 64}, kGreen);
    auto pixels = gpu.pixels(target.texture);
    EQUAL(pixels[0], 0xff0000ffu); EQUAL(pixels[16], 0xff00ff00u); EQUAL(pixels[40], 0xffff0000u);
}

TEST(unordered_access_between_draws)
{
    // The pixels of a draw write a buffer, and the vertices of the next one, in the same pass, read it after a barrier.
    auto root = gpu.plain_root();
    auto write = gpu.graphics(gpu.graphics_desc(root, compile(kTriangle, L"vs_6_0"),
        compile("RWStructuredBuffer<uint> o : register(u0); float4 main(float4 p : SV_Position) : SV_Target { float a = p.x; for (uint i = 0; i < 2000; i++) a = sin(a + p.y); InterlockedAdd(o[0], 1 + (a == 7)); return float4(1, 0, 0, 1); }", L"ps_6_0")));
    auto read = gpu.graphics(gpu.graphics_desc(root,
        compile("RWStructuredBuffer<uint> o : register(u0); struct V { float4 p : SV_Position; float4 c : COLOR; }; V main(uint i : SV_VertexID) { V v; v.p = float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0.5, 1); v.c = o[0] == 4096 ? float4(0, 1, 0, 1) : float4(0, 0, 1, 1); return v; }", L"vs_6_0"),
        compile("float4 main(float4 p : SV_Position, float4 c : COLOR) : SV_Target { return c; }", L"ps_6_0")));
    Target target(gpu);
    auto counter = gpu.buffer(256);
    gpu.list->SetGraphicsRootSignature(root);
    gpu.list->SetGraphicsRootUnorderedAccessView(2, counter->GetGPUVirtualAddress());
    gpu.list->SetPipelineState(write);
    gpu.list->DrawInstanced(3, 1, 0, 0);
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    barrier.UAV.pResource = counter;
    gpu.list->ResourceBarrier(1, &barrier);
    D3D12_RECT right = {32, 0, 64, 64};
    gpu.list->RSSetScissorRects(1, &right);
    gpu.list->SetPipelineState(read);
    gpu.list->DrawInstanced(3, 1, 0, 0);
    auto pixels = gpu.pixels(target.texture);
    EQUAL(pixels[0], 0xff0000ffu); EQUAL(pixels[40], 0xff00ff00u);
}

TEST(render_result_read_by_vertices)
{
    // Three passes in a row, each with vertices placed by the pixels of the one before.
    Sampling s(gpu);
    D3D12_ROOT_PARAMETER params[2] = {};
    D3D12_DESCRIPTOR_RANGE range = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.Num32BitValues = 1;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable = {1, &range};
    auto root = gpu.root({2, params, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE});
    auto pipeline = gpu.graphics(gpu.graphics_desc(root,
        compile("Texture2D<float4> t : register(t0); struct V { float4 p : SV_Position; float4 c : COLOR; }; V main(uint i : SV_VertexID) { V v; v.p = float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0.5, 1); v.c = t.Load(int3(63, 63, 0)) + float4(0.2, 0, 0, 1); return v; }", L"vs_6_0"),
        compile("cbuffer C : register(b0) { uint n; }; float4 main(float4 p : SV_Position, float4 c : COLOR) : SV_Target { float a = p.x; for (uint i = 0; i < n; i++) a = sin(a + p.y); return c + (a == 7); }", L"ps_6_0")));
    Target a(gpu), b(gpu);
    Target *targets[2] = {&a, &b};
    gpu.device->CreateShaderResourceView(a.texture, nullptr, gpu.cpu(s.heap, 0));
    gpu.device->CreateShaderResourceView(b.texture, nullptr, gpu.cpu(s.heap, 1));
    gpu.list->SetDescriptorHeaps(1, &s.heap);
    gpu.list->SetGraphicsRootSignature(root);
    gpu.list->SetGraphicsRoot32BitConstant(0, 5000, 0);
    gpu.list->SetPipelineState(pipeline);
    for (UINT i = 0; i < 4; i++) {
        Target &to = *targets[i % 2], &from = *targets[(i + 1) % 2];
        D3D12_RESOURCE_BARRIER barriers[2] = {};
        barriers[0].Transition = {from.texture, 0, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
        barriers[1].Transition = {to.texture, 0, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET};
        gpu.list->ResourceBarrier(2, barriers);
        D3D12_GPU_DESCRIPTOR_HANDLE handle = s.heap->GetGPUDescriptorHandleForHeapStart();
        handle.ptr += ((i + 1) % 2) * gpu.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        gpu.list->SetGraphicsRootDescriptorTable(1, handle);
        gpu.list->OMSetRenderTargets(1, &to.rtv, FALSE, nullptr);
        gpu.list->DrawInstanced(3, 1, 0, 0);
    }
    EQUAL(gpu.pixels(b.texture)[0] & 255, 204);
}

TEST(vertices_wait_across_passes)
{
    // Slow pixels fill A. A later pass places its colours by A, first with an unrelated pass after the barrier, then with
    // the barrier in the middle of the pass that reads.
    Sampling s(gpu);
    D3D12_ROOT_PARAMETER params[1] = {};
    D3D12_DESCRIPTOR_RANGE range = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable = {1, &range};
    auto root = gpu.root({1, params, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE});
    auto slow = gpu.graphics(gpu.graphics_desc(root, compile(kTriangle, L"vs_6_0"),
        compile("float4 main(float4 p : SV_Position) : SV_Target { float a = p.x; for (uint i = 0; i < 20000; i++) a = sin(a + p.y); return float4(0, 1, 0, 1) + (a == 7); }", L"ps_6_0")));
    auto plain = gpu.graphics(gpu.graphics_desc(root, compile(kTriangle, L"vs_6_0"),
        compile("float4 main(float4 p : SV_Position) : SV_Target { return float4(0, 0, 1, 1); }", L"ps_6_0")));
    auto read = gpu.graphics(gpu.graphics_desc(root,
        compile("Texture2D<float4> t : register(t0); struct V { float4 p : SV_Position; float4 c : COLOR; }; V main(uint i : SV_VertexID) { V v; v.p = float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0.5, 1); v.c = t.Load(int3(63, 63, 0)); return v; }", L"vs_6_0"),
        compile("float4 main(float4 p : SV_Position, float4 c : COLOR) : SV_Target { return c; }", L"ps_6_0")));
    for (int middle = 0; middle < 2; middle++) {
        Target a(gpu), b(gpu), c(gpu);
        gpu.device->CreateShaderResourceView(a.texture, nullptr, gpu.cpu(s.heap, 0));
        auto barrier = [&] {
            D3D12_RESOURCE_BARRIER transition = {};
            transition.Transition = {a.texture, 0, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
            gpu.list->ResourceBarrier(1, &transition);
        };
        gpu.list->SetDescriptorHeaps(1, &s.heap);
        gpu.list->SetGraphicsRootSignature(root);
        gpu.list->SetGraphicsRootDescriptorTable(0, s.heap->GetGPUDescriptorHandleForHeapStart());
        gpu.list->OMSetRenderTargets(1, &a.rtv, FALSE, nullptr);
        gpu.list->SetPipelineState(slow);
        gpu.list->DrawInstanced(3, 1, 0, 0);
        if (!middle) barrier();
        gpu.list->OMSetRenderTargets(1, &b.rtv, FALSE, nullptr);
        gpu.list->SetPipelineState(plain);
        gpu.list->DrawInstanced(3, 1, 0, 0);
        if (middle) barrier();
        else gpu.list->OMSetRenderTargets(1, &c.rtv, FALSE, nullptr);
        gpu.list->SetPipelineState(read);
        gpu.list->DrawInstanced(3, 1, 0, 0);
        EQUAL(gpu.pixels(middle ? b.texture : c.texture)[0], 0xff00ff00u);
    }
}

TEST(execute_indirect)
{
    auto root = gpu.plain_root();
    ColourPass pass(gpu);
    Target target(gpu);
    // Dispatch with a root constant for each command, limited by the count buffer.
    struct Command { UINT value; D3D12_DISPATCH_ARGUMENTS dispatch; };
    auto pipeline = gpu.compute(root, compile("cbuffer C : register(b0) { uint n; }; RWStructuredBuffer<uint> o : register(u0); [numthreads(1,1,1)] void main() { o[n] = n * 10; }", L"cs_6_0"));
    D3D12_INDIRECT_ARGUMENT_DESC args[2] = {};
    args[0].Type = D3D12_INDIRECT_ARGUMENT_TYPE_CONSTANT;
    args[0].Constant.Num32BitValuesToSet = 1;
    args[1].Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
    D3D12_COMMAND_SIGNATURE_DESC desc = {sizeof(Command), 2, args, 0};
    ID3D12CommandSignature *dispatches = nullptr, *draws = nullptr;
    OK(gpu.device->CreateCommandSignature(&desc, root, IID_PPV_ARGS(&dispatches)));
    std::vector<Command> commands;
    for (UINT i = 0; i < 8; i++) commands.push_back({i, {1, 1, 1}});
    auto buffer = gpu.upload(commands), count = gpu.upload(std::vector<UINT>{5}), out = gpu.buffer(256);
    gpu.list->CopyBufferRegion(out, 0, gpu.upload(std::vector<UINT>(8, 1)), 0, 32);
    gpu.list->SetPipelineState(pipeline);
    gpu.list->SetComputeRootSignature(root);
    gpu.list->SetComputeRootUnorderedAccessView(2, out->GetGPUVirtualAddress());
    gpu.list->ExecuteIndirect(dispatches, 8, buffer, 0, count, 0);
    // A plain draw.
    D3D12_INDIRECT_ARGUMENT_DESC draw = {};
    draw.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
    desc = {sizeof(D3D12_DRAW_ARGUMENTS), 1, &draw, 0};
    OK(gpu.device->CreateCommandSignature(&desc, nullptr, IID_PPV_ARGS(&draws)));
    gpu.list->SetGraphicsRootSignature(pass.root);
    gpu.list->SetPipelineState(pass.pipeline);
    gpu.list->SetGraphicsRoot32BitConstants(0, 4, kGreen, 0);
    gpu.list->ExecuteIndirect(draws, 1, gpu.upload(std::vector<D3D12_DRAW_ARGUMENTS>{{3, 1, 0, 0}}), 0, nullptr, 0);
    auto got = gpu.read(out, 8);
    for (UINT i = 0; i < 8; i++) EQUAL(got[i], i < 5 ? i * 10 : 1);
    EQUAL(gpu.pixels(target.texture)[100], 0xff00ff00u);
}

TEST(queues_and_fences)
{
    // Compute queue writes, copy queue moves it, direct queue reads: each one waits for the one before on the GPU.
    auto root = gpu.plain_root();
    auto pipeline = gpu.compute(root, compile(R"(RWStructuredBuffer<uint> o : register(u0);
        [numthreads(64,1,1)] void main(uint3 id : SV_DispatchThreadID) { uint x = 1; for (uint i = 0; i < 100000; i++) x = x * 5 + id.x; o[id.x] = id.x + (x == 3); })", L"cs_6_0"));
    auto a = gpu.buffer(256), b = gpu.buffer(256);
    ID3D12Fence *fence = nullptr;
    OK(gpu.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    auto submit = [&](D3D12_COMMAND_LIST_TYPE type, UINT64 wait, UINT64 signal, std::function<void(ID3D12GraphicsCommandList *)> record) {
        D3D12_COMMAND_QUEUE_DESC desc = {type, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0};
        ID3D12CommandQueue *queue = nullptr;
        ID3D12CommandAllocator *allocator = nullptr;
        ID3D12GraphicsCommandList *list = nullptr;
        OK(gpu.device->CreateCommandQueue(&desc, IID_PPV_ARGS(&queue)));
        OK(gpu.device->CreateCommandAllocator(type, IID_PPV_ARGS(&allocator)));
        OK(gpu.device->CreateCommandList(0, type, allocator, nullptr, IID_PPV_ARGS(&list)));
        EQUAL(list->GetType(), type);
        record(list);
        OK(list->Close());
        if (wait) OK(queue->Wait(fence, wait));
        ID3D12CommandList *lists[] = {list};
        queue->ExecuteCommandLists(1, lists);
        OK(queue->Signal(fence, signal));
    };
    submit(D3D12_COMMAND_LIST_TYPE_COPY, 1, 2, [&](auto *list) { list->CopyBufferRegion(b, 0, a, 0, 256); });
    submit(D3D12_COMMAND_LIST_TYPE_COMPUTE, 0, 1, [&](auto *list) {
        list->SetPipelineState(pipeline);
        list->SetComputeRootSignature(root);
        list->SetComputeRootUnorderedAccessView(2, a->GetGPUVirtualAddress());
        list->Dispatch(1, 1, 1);
    });
    OK(gpu.queue->Wait(fence, 2));
    auto got = gpu.read(b, 64);
    for (UINT i = 0; i < 64; i++) EQUAL(got[i], i);
}

TEST(multiple_fence_wait)
{
    ID3D12Device1 *device = nullptr;
    OK(gpu.device->QueryInterface(IID_PPV_ARGS(&device)));
    ID3D12Fence *fences[2] = {};
    for (auto &fence : fences) OK(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    UINT64 values[2] = {3, 5};
    HANDLE all = CreateEventA(nullptr, FALSE, FALSE, nullptr), any = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    OK(device->SetEventOnMultipleFenceCompletion(fences, values, 2, D3D12_MULTIPLE_FENCE_WAIT_FLAG_ALL, all));
    OK(device->SetEventOnMultipleFenceCompletion(fences, values, 2, D3D12_MULTIPLE_FENCE_WAIT_FLAG_ANY, any));
    REQUIRE(WaitForSingleObject(any, 50) == WAIT_TIMEOUT);
    OK(fences[1]->Signal(5));
    REQUIRE(WaitForSingleObject(any, 2000) == WAIT_OBJECT_0);
    REQUIRE(WaitForSingleObject(all, 50) == WAIT_TIMEOUT);
    OK(fences[0]->Signal(3));
    REQUIRE(WaitForSingleObject(all, 2000) == WAIT_OBJECT_0);
    OK(device->SetEventOnMultipleFenceCompletion(fences, values, 2, D3D12_MULTIPLE_FENCE_WAIT_FLAG_ALL, nullptr));
}

TEST(pipeline_cache_objects)
{
    auto root = gpu.plain_root();
    auto shader = compile("RWStructuredBuffer<uint> o : register(u0); [numthreads(1,1,1)] void main() { o[0] = 42; }", L"cs_6_0");
    auto pipeline = gpu.compute(root, shader);
    ID3DBlob *cached = nullptr;
    OK(pipeline->GetCachedBlob(&cached));
    REQUIRE(cached->GetBufferSize() > 0);
    D3D12_COMPUTE_PIPELINE_STATE_DESC desc = {};
    desc.pRootSignature = root;
    desc.CS = code(shader);
    desc.CachedPSO = {cached->GetBufferPointer(), cached->GetBufferSize()};
    ID3D12PipelineState *again = nullptr;
    OK(gpu.device->CreateComputePipelineState(&desc, IID_PPV_ARGS(&again)));
    desc.CachedPSO = {};
    ID3D12Device1 *device = nullptr;
    OK(gpu.device->QueryInterface(IID_PPV_ARGS(&device)));
    ID3D12PipelineLibrary *library = nullptr;
    OK(device->CreatePipelineLibrary(nullptr, 0, IID_PPV_ARGS(&library)));
    REQUIRE(library->LoadComputePipeline(L"one", &desc, IID_PPV_ARGS(&again)) == E_INVALIDARG);
    OK(library->StorePipeline(L"one", pipeline));
    std::vector<char> data(library->GetSerializedSize());
    OK(library->Serialize(data.data(), data.size()));
    ID3D12PipelineLibrary *second = nullptr;
    OK(device->CreatePipelineLibrary(data.data(), data.size(), IID_PPV_ARGS(&second)));
    OK(second->LoadComputePipeline(L"one", &desc, IID_PPV_ARGS(&again)));
    auto out = gpu.buffer(256);
    gpu.list->SetPipelineState(again);
    gpu.list->SetComputeRootSignature(root);
    gpu.list->SetComputeRootUnorderedAccessView(2, out->GetGPUVirtualAddress());
    gpu.list->Dispatch(1, 1, 1);
    EQUAL(gpu.read(out, 1)[0], 42);
    data.back() ^= 1;
    REQUIRE(FAILED(device->CreatePipelineLibrary(data.data(), data.size(), IID_PPV_ARGS(&second))) || data.empty());
}

TEST(placed_and_aliased)
{
    D3D12_HEAP_DESC desc = {};
    desc.SizeInBytes = 1 << 20;
    desc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
    ID3D12Heap *heap = nullptr;
    OK(gpu.device->CreateHeap(&desc, IID_PPV_ARGS(&heap)));
    D3D12_RESOURCE_DESC buffer = gpu.buffer(65536)->GetDesc(), texture = {};
    texture.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    texture.Width = texture.Height = 64;
    texture.DepthOrArraySize = texture.MipLevels = 1;
    texture.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texture.SampleDesc.Count = 1;
    texture.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    ID3D12Resource *a = nullptr, *b = nullptr;
    OK(gpu.device->CreatePlacedResource(heap, 65536, &buffer, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&a)));
    OK(gpu.device->CreatePlacedResource(heap, 65536, &texture, D3D12_RESOURCE_STATE_RENDER_TARGET, nullptr, IID_PPV_ARGS(&b)));
    gpu.list->CopyBufferRegion(a, 0, gpu.upload(std::vector<UINT>{1234}), 0, 4);
    EQUAL(gpu.read(a, 1)[0], 1234);
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_ALIASING;
    barrier.Aliasing = {a, b};
    gpu.list->ResourceBarrier(1, &barrier);
    auto rtv = gpu.cpu(gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1));
    gpu.device->CreateRenderTargetView(b, nullptr, rtv);
    gpu.list->ClearRenderTargetView(rtv, kRed, 0, nullptr);
    for (UINT p : gpu.pixels(b)) EQUAL(p, 0xff0000ffu);
}

TEST(copy_between_buffers_as_textures)
{
    auto in = gpu.upload([] { std::vector<UINT> v(256); for (UINT i = 0; i < 256; i++) v[i] = i; return v; }()), out = gpu.buffer(1024);
    D3D12_TEXTURE_COPY_LOCATION from = {in, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}}, to = {out, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
    from.PlacedFootprint.Footprint = to.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, 64, 4, 1, 256};
    D3D12_BOX box = {2, 1, 0, 6, 3, 1};
    gpu.list->CopyTextureRegion(&to, 8, 0, 0, &from, &box);
    auto got = gpu.read(out, 256);
    EQUAL(got[8], 66); EQUAL(got[11], 69); EQUAL(got[72], 130); EQUAL(got[12], 0);
}

TEST(newer_list_and_residency_calls)
{
    ID3D12Device4 *device = nullptr;
    OK(gpu.device->QueryInterface(IID_PPV_ARGS(&device)));
    ID3D12GraphicsCommandList *list = nullptr;
    OK(device->CreateCommandList1(0, D3D12_COMMAND_LIST_TYPE_DIRECT, D3D12_COMMAND_LIST_FLAG_NONE, IID_PPV_ARGS(&list)));
    OK(list->Reset(gpu.allocator, nullptr) == S_OK ? E_FAIL : S_OK);  // the allocator is still recording for gpu.list
    auto buffer = gpu.buffer(65536);
    ID3D12Pageable *objects[] = {buffer};
    D3D12_RESIDENCY_PRIORITY priority = D3D12_RESIDENCY_PRIORITY_HIGH;
    OK(device->SetResidencyPriority(1, objects, &priority));
    OK(device->Evict(1, objects));
    ID3D12Fence *fence = nullptr;
    OK(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)));
    OK(device->EnqueueMakeResident(D3D12_RESIDENCY_FLAG_NONE, 1, objects, fence, 1));
    OK(fence->SetEventOnCompletion(1, nullptr));
    D3D12_HEAP_PROPERTIES heap = {};
    heap.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc = buffer->GetDesc();
    ID3D12Resource *second = nullptr;
    OK(device->CreateCommittedResource1(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COMMON, nullptr, nullptr, IID_PPV_ARGS(&second)));
    gpu.list->SetMarker(0, "marker", 7);
}

template <typename T> static bool feature(Gpu &gpu, D3D12_FEATURE id, T &data)
{
    return SUCCEEDED(gpu.device->CheckFeatureSupport(id, &data, sizeof(data)));
}

TEST(honest_capabilities)
{
    D3D12_FEATURE_DATA_D3D12_OPTIONS options = {};
    D3D12_FEATURE_DATA_D3D12_OPTIONS1 options1 = {};
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5 = {};
    REQUIRE(feature(gpu, D3D12_FEATURE_D3D12_OPTIONS, options) && feature(gpu, D3D12_FEATURE_D3D12_OPTIONS1, options1) && feature(gpu, D3D12_FEATURE_D3D12_OPTIONS5, options5));
    EQUAL(options.StandardSwizzle64KBSupported, FALSE);
    EQUAL(options5.RaytracingTier, D3D12_RAYTRACING_TIER_NOT_SUPPORTED);
    REQUIRE(!options1.WaveOps || (options1.WaveLaneCountMin && options1.TotalLaneCount));
    ID3D12Device *ultimate = nullptr;
    REQUIRE(FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_2, IID_PPV_ARGS(&ultimate))));
    // A game asks for the newest model it knows and expects the highest supported one back.
    D3D12_FEATURE_DATA_SHADER_MODEL model = {D3D_SHADER_MODEL_6_7};
    REQUIRE(feature(gpu, D3D12_FEATURE_SHADER_MODEL, model));
    EQUAL(model.HighestShaderModel, D3D_SHADER_MODEL_6_6);
    D3D12_FEATURE_DATA_D3D12_OPTIONS7 options7 = {};
    REQUIRE(feature(gpu, D3D12_FEATURE_D3D12_OPTIONS7, options7));
    EQUAL(options7.MeshShaderTier, D3D12_MESH_SHADER_TIER_NOT_SUPPORTED);
    D3D12_FEATURE_DATA_FORMAT_SUPPORT depth = {DXGI_FORMAT_D32_FLOAT}, compressed = {DXGI_FORMAT_BC7_UNORM}, video = {DXGI_FORMAT_NV12};
    REQUIRE(feature(gpu, D3D12_FEATURE_FORMAT_SUPPORT, depth) && feature(gpu, D3D12_FEATURE_FORMAT_SUPPORT, compressed));
    REQUIRE((depth.Support1 & D3D12_FORMAT_SUPPORT1_DEPTH_STENCIL) && !(depth.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET));
    REQUIRE((compressed.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE) && !(compressed.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET));
    feature(gpu, D3D12_FEATURE_FORMAT_SUPPORT, video);
    EQUAL(video.Support1, 0);
}

static void print_caps(Gpu &gpu)
{
    D3D12_FEATURE_DATA_D3D12_OPTIONS o = {};
    D3D12_FEATURE_DATA_D3D12_OPTIONS1 o1 = {};
    D3D12_FEATURE_DATA_D3D12_OPTIONS4 o4 = {};
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5 = {};
    D3D12_FEATURE_DATA_D3D12_OPTIONS7 o7 = {};
    feature(gpu, D3D12_FEATURE_D3D12_OPTIONS, o); feature(gpu, D3D12_FEATURE_D3D12_OPTIONS1, o1); feature(gpu, D3D12_FEATURE_D3D12_OPTIONS4, o4);
    feature(gpu, D3D12_FEATURE_D3D12_OPTIONS5, o5); feature(gpu, D3D12_FEATURE_D3D12_OPTIONS7, o7);
    for (UINT model = D3D_SHADER_MODEL_6_7; model >= D3D_SHADER_MODEL_6_0; model--) {
        D3D12_FEATURE_DATA_SHADER_MODEL data = {(D3D_SHADER_MODEL)model};
        if (feature(gpu, D3D12_FEATURE_SHADER_MODEL, data)) { printf("shader model        6.%d\n", data.HighestShaderModel & 15); break; }
    }
    printf("binding tier        %d\nheap tier           %d\ntiled resources     %d\nwave ops            %d (%u to %u lanes)\nint64 ops           %d\n16-bit ops          %d\nrender passes       %d\nray tracing         %d\nmesh shaders        %d\nbarycentrics        ",
           o.ResourceBindingTier, o.ResourceHeapTier, o.TiledResourcesTier, o1.WaveOps, o1.WaveLaneCountMin, o1.WaveLaneCountMax, o1.Int64ShaderOps,
           o4.Native16BitShaderOpsSupported, o5.RenderPassesTier, o5.RaytracingTier, o7.MeshShaderTier);
    D3D12_FEATURE_DATA_D3D12_OPTIONS3 o3 = {};
    feature(gpu, D3D12_FEATURE_D3D12_OPTIONS3, o3);
    printf("%d\n", o3.BarycentricsSupported);
    for (UINT id = 0; id <= 60; id++) {
        // Asked with a buffer of the wrong size, which every known feature refuses with E_INVALIDARG.
        char data[1] = {};
        HRESULT hr = gpu.device->CheckFeatureSupport((D3D12_FEATURE)id, data, 1);
        if (hr == E_NOTIMPL) printf("feature %u: not answered\n", id);
    }
}
