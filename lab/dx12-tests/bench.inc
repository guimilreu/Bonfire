// tests.exe -bench: costs of recording, submission, pipeline creation and frame pacing. Only the last part opens a window.

static double now_ms()
{
    LARGE_INTEGER counter, frequency;
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    return counter.QuadPart * 1000.0 / frequency.QuadPart;
}
static double median(std::vector<double> values)
{
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

static void bench_recording(Gpu &gpu)
{
    ColourPass pass(gpu);
    Target target(gpu);
    gpu.flush();
    const UINT draws = 10000;
    std::vector<double> reset, record, submit, gpu_time;
    for (int frame = 0; frame < 60; frame++) {
        double start = now_ms();
        OK(gpu.list->Close());
        OK(gpu.allocator->Reset());
        OK(gpu.list->Reset(gpu.allocator, pass.pipeline));
        double t0 = now_ms();
        gpu.list->OMSetRenderTargets(1, &target.rtv, FALSE, nullptr);
        gpu.viewport(64, 64);
        gpu.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        gpu.list->SetGraphicsRootSignature(pass.root);
        D3D12_RECT rect = {0, 0, 1, 1};
        gpu.list->RSSetScissorRects(1, &rect);
        for (UINT i = 0; i < draws; i++) {
            gpu.list->SetGraphicsRoot32BitConstant(0, i, 0);
            gpu.list->DrawInstanced(3, 1, 0, 0);
        }
        double t1 = now_ms();
        OK(gpu.list->Close());
        ID3D12CommandList *lists[] = {gpu.list};
        gpu.queue->ExecuteCommandLists(1, lists);
        double t2 = now_ms();
        OK(gpu.queue->Signal(gpu.fence, ++gpu.fence_value));
        OK(gpu.fence->SetEventOnCompletion(gpu.fence_value, nullptr));
        double t3 = now_ms();
        OK(gpu.allocator->Reset());
        OK(gpu.list->Reset(gpu.allocator, nullptr));
        if (frame < 10) continue;
        reset.push_back(t0 - start); record.push_back(t1 - t0); submit.push_back(t2 - t1); gpu_time.push_back(t3 - t2);
    }
    printf("%u draws: reset %.3f ms, record %.2f ms, submit %.2f ms, wait %.2f ms\n", draws, median(reset), median(record), median(submit), median(gpu_time));
}

static void bench_passes(Gpu &gpu)
{
    // Large targets, each cleared and drawn once, as a frame of a deferred renderer does.
    ColourPass pass(gpu);
    std::vector<Target *> targets;
    for (int i = 0; i < 12; i++) targets.push_back(new Target(gpu, 2560));
    gpu.flush();
    std::vector<double> times;
    for (int frame = 0; frame < 40; frame++) {
        gpu.viewport(2560, 2560);
        D3D12_RECT rect = {0, 0, 64, 64};
        gpu.list->RSSetScissorRects(1, &rect);
        gpu.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        gpu.list->SetGraphicsRootSignature(pass.root);
        gpu.list->SetPipelineState(pass.pipeline);
        for (Target *target : targets) {
            gpu.list->ClearRenderTargetView(target->rtv, kRed, 0, nullptr);
            gpu.list->OMSetRenderTargets(1, &target->rtv, FALSE, nullptr);
            gpu.list->DrawInstanced(3, 1, 0, 0);
        }
        double start = now_ms();
        gpu.flush();
        if (frame >= 10) times.push_back(now_ms() - start);
    }
    printf("12 passes of 2560x2560, each cleared: %.2f ms from submit to done\n", median(times));
}

static void bench_pipelines(Gpu &gpu)
{
    auto root = gpu.plain_root();
    std::vector<IDxcBlob *> shaders;
    for (int i = 0; i < 40; i++) {
        std::string source = "cbuffer C : register(b0) { float4 c; }; ByteAddressBuffer t : register(t0); RWByteAddressBuffer u : register(u0);\n"
            "[numthreads(8,8,1)] void main(uint3 id : SV_DispatchThreadID) { float4 v = c * " + std::to_string(i + 2) + ";\n";
        for (int j = 0; j < 40; j++) source += "v = sin(v * " + std::to_string(j) + ".5) + asfloat(t.Load4((id.x + " + std::to_string(j) + ") * 16)); if (v.x > id.y) v.yzw += sqrt(abs(v.xyz));\n";
        source += "u.Store4(id.x * 16, asuint(v)); }";
        shaders.push_back(compile(source.c_str(), L"cs_6_0"));
    }
    double start = now_ms();
    for (auto shader : shaders) gpu.compute(root, shader);
    double first = now_ms() - start;
    start = now_ms();
    for (auto shader : shaders) gpu.compute(root, shader);
    printf("40 compute pipelines: %.1f ms, and once more in the same process: %.1f ms\n", first, now_ms() - start);
}

// Time from the start of a frame, where a game reads its input, to the end of its rendering, with a heavy GPU load.
// With `log`, the start of each frame goes to a file in seconds, to be joined with the rows of DXMT_PRESENT_LOG. The two
// clocks can differ by a constant, which `-bench clock` prints.
static void bench_pacing(Gpu &gpu, UINT load, const char *log)
{
    const UINT width = 640, height = 360, buffers = 3;
    WNDCLASSA wc = {};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "BonfireBench12";
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowA("BonfireBench12", "Bonfire DX12 bench", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 100, 100, width, height, nullptr, nullptr, wc.hInstance, nullptr);
    IDXGIFactory4 *factory = nullptr;
    OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    DXGI_SWAP_CHAIN_DESC1 desc = {};
    desc.Width = width; desc.Height = height; desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; desc.BufferCount = buffers; desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    IDXGISwapChain1 *swap1 = nullptr;
    IDXGISwapChain3 *swap = nullptr;
    OK(factory->CreateSwapChainForHwnd(gpu.queue, hwnd, &desc, nullptr, nullptr, &swap1));
    OK(swap1->QueryInterface(IID_PPV_ARGS(&swap)));
    ColourPass pass(gpu);
    auto heap = gpu.heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, buffers);
    ID3D12CommandAllocator *allocators[buffers];
    UINT64 done[buffers] = {};
    for (UINT i = 0; i < buffers; i++) {
        ID3D12Resource *buffer = nullptr;
        OK(swap->GetBuffer(i, IID_PPV_ARGS(&buffer)));
        gpu.device->CreateRenderTargetView(buffer, nullptr, gpu.cpu(heap, i));
        OK(gpu.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocators[i])));
    }
    OK(gpu.list->Close());
    const int frames = 400;
    static double started[frames], finished[frames];
    // Its own thread, so that the completion time is not the time at which the game looked.
    HANDLE watcher = CreateThread(nullptr, 0, [](void *p) -> DWORD {
        Gpu &gpu = *(Gpu *)p;
        for (int i = 0; i < frames; i++) { gpu.fence->SetEventOnCompletion(i + 1, nullptr); finished[i] = now_ms(); }
        return 0;
    }, &gpu, 0, nullptr);
    for (int frame = 0; frame < frames; frame++) {
        MSG msg;
        while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
        // What games do: they wait for the frame that used this back buffer, and no sooner.
        UINT index = swap->GetCurrentBackBufferIndex();
        OK(gpu.fence->SetEventOnCompletion(done[index], nullptr));
        started[frame] = now_ms();
        auto rtv = gpu.cpu(heap, index);
        OK(allocators[index]->Reset());
        OK(gpu.list->Reset(allocators[index], pass.pipeline));
        gpu.list->ClearRenderTargetView(rtv, kGreen, 0, nullptr);
        gpu.list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        gpu.viewport(width, height);
        gpu.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        gpu.list->SetGraphicsRootSignature(pass.root);
        gpu.list->SetGraphicsRoot32BitConstants(0, 4, kRed, 0);
        gpu.list->DrawInstanced(3, load, 0, 0);
        OK(gpu.list->Close());
        ID3D12CommandList *lists[] = {gpu.list};
        gpu.queue->ExecuteCommandLists(1, lists);
        OK(gpu.queue->Signal(gpu.fence, done[index] = ++gpu.fence_value));
        OK(swap->Present(1, 0));
    }
    WaitForSingleObject(watcher, INFINITE);
    std::vector<double> latency, interval;
    for (int i = 100; i < frames; i++) { latency.push_back(finished[i] - started[i]); interval.push_back(started[i] - started[i - 1]); }
    std::sort(latency.begin(), latency.end());
    printf("pacing, load %u: %.2f ms per frame, input to rendered %.2f ms (median), %.2f ms (99%%)\n", load,
           (started[frames - 1] - started[100]) / (frames - 101), median(latency), latency[latency.size() * 99 / 100]);
    if (FILE *file = log ? fopen(log, "w") : nullptr) {
        for (int i = 0; i < frames; i++) fprintf(file, "%d,%.6f\n", i, started[i] / 1000);
        fclose(file);
    }
    DestroyWindow(hwnd);
}

static int bench(int argc, char **argv)
{
    try {
        std::string what = argc > 2 ? argv[2] : "";
        Gpu gpu;
        if (what == "pacing") { bench_pacing(gpu, argc > 3 ? atoi(argv[3]) : 1, argc > 4 ? argv[4] : nullptr); return 0; }
        if (what == "clock") {
            UINT64 gpu_time = 0, cpu_time = 0;
            LARGE_INTEGER frequency;
            QueryPerformanceFrequency(&frequency);
            OK(gpu.queue->GetClockCalibration(&gpu_time, &cpu_time));
            printf("%.6f\n", (double)cpu_time / frequency.QuadPart - gpu_time / 1e9);
            return 0;
        }
        if (what == "pipelines") { bench_pipelines(gpu); return 0; }
        bench_recording(gpu);
        bench_passes(gpu);
        return 0;
    } catch (const Failure &failure) {
        printf("FAIL bench: %s\n", failure.text.c_str());
        return 1;
    }
}
