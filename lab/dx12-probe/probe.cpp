// Smoke test of the D3D12 path: creates a device and swapchain, clears the screen to blue for N frames,
// and checks in the backbuffer that the color arrived. Exits with 0 only if everything worked.
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(hr, what) \
    if (FAILED(hr)) { printf("failed: %s (0x%08lx)\n", what, (unsigned long)(hr)); return 1; }

static const UINT kWidth = 640, kHeight = 360, kBuffers = 2;

static D3D12_RESOURCE_BARRIER transition(ID3D12Resource *resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after)
{
    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = resource;
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = before;
    barrier.Transition.StateAfter = after;
    return barrier;
}

int main(int argc, char **argv)
{
    int frames = argc > 1 ? atoi(argv[1]) : 120;
    if (frames < 1) frames = 120;

    WNDCLASSA wc = {};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "BonfireProbe12";
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowA("BonfireProbe12", "Bonfire DX12 probe", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                              100, 100, kWidth, kHeight, NULL, NULL, wc.hInstance, NULL);

    ID3D12Device *device = NULL;
    CHECK(D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)), "D3D12CreateDevice");

    D3D12_COMMAND_QUEUE_DESC queue_desc = {};
    queue_desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ID3D12CommandQueue *queue = NULL;
    CHECK(device->CreateCommandQueue(&queue_desc, IID_PPV_ARGS(&queue)), "CreateCommandQueue");

    IDXGIFactory4 *factory = NULL;
    CHECK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");

    DXGI_SWAP_CHAIN_DESC1 sc_desc = {};
    sc_desc.Width = kWidth;
    sc_desc.Height = kHeight;
    sc_desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sc_desc.SampleDesc.Count = 1;
    sc_desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sc_desc.BufferCount = kBuffers;
    sc_desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    IDXGISwapChain1 *swap1 = NULL;
    CHECK(factory->CreateSwapChainForHwnd(queue, hwnd, &sc_desc, NULL, NULL, &swap1), "CreateSwapChainForHwnd");
    IDXGISwapChain3 *swap = NULL;
    CHECK(swap1->QueryInterface(IID_PPV_ARGS(&swap)), "IDXGISwapChain3");

    D3D12_DESCRIPTOR_HEAP_DESC heap_desc = {};
    heap_desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    heap_desc.NumDescriptors = kBuffers;
    ID3D12DescriptorHeap *rtv_heap = NULL;
    CHECK(device->CreateDescriptorHeap(&heap_desc, IID_PPV_ARGS(&rtv_heap)), "CreateDescriptorHeap");
    UINT rtv_size = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_CPU_DESCRIPTOR_HANDLE rtv_start = rtv_heap->GetCPUDescriptorHandleForHeapStart();

    ID3D12Resource *buffers[kBuffers] = {};
    for (UINT i = 0; i < kBuffers; i++) {
        CHECK(swap->GetBuffer(i, IID_PPV_ARGS(&buffers[i])), "GetBuffer");
        D3D12_CPU_DESCRIPTOR_HANDLE handle = {rtv_start.ptr + i * rtv_size};
        device->CreateRenderTargetView(buffers[i], NULL, handle);
    }

    ID3D12CommandAllocator *allocator = NULL;
    CHECK(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)), "CreateCommandAllocator");
    ID3D12GraphicsCommandList *list = NULL;
    CHECK(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator, NULL, IID_PPV_ARGS(&list)), "CreateCommandList");
    list->Close();

    ID3D12Fence *fence = NULL;
    CHECK(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "CreateFence");
    HANDLE fence_event = CreateEventA(NULL, FALSE, FALSE, NULL);
    UINT64 fence_value = 0;

    // Readback buffer to check the color of the last frame.
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint = {};
    UINT64 readback_size = 0;
    D3D12_RESOURCE_DESC bb_desc = buffers[0]->GetDesc();
    device->GetCopyableFootprints(&bb_desc, 0, 1, 0, &footprint, NULL, NULL, &readback_size);
    D3D12_HEAP_PROPERTIES readback_heap = {};
    readback_heap.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC readback_desc = {};
    readback_desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    readback_desc.Width = readback_size;
    readback_desc.Height = 1;
    readback_desc.DepthOrArraySize = 1;
    readback_desc.MipLevels = 1;
    readback_desc.SampleDesc.Count = 1;
    readback_desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource *readback = NULL;
    CHECK(device->CreateCommittedResource(&readback_heap, D3D12_HEAP_FLAG_NONE, &readback_desc,
                                          D3D12_RESOURCE_STATE_COPY_DEST, NULL, IID_PPV_ARGS(&readback)),
          "CreateCommittedResource(readback)");

    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    const float blue[4] = {0.0f, 0.0f, 1.0f, 1.0f};

    for (int frame = 0; frame < frames; frame++) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);

        UINT index = swap->GetCurrentBackBufferIndex();
        D3D12_CPU_DESCRIPTOR_HANDLE rtv = {rtv_start.ptr + index * rtv_size};
        bool last = frame == frames - 1;

        CHECK(allocator->Reset(), "allocator Reset");
        CHECK(list->Reset(allocator, NULL), "list Reset");
        D3D12_RESOURCE_BARRIER to_target = transition(buffers[index], D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
        list->ResourceBarrier(1, &to_target);
        list->ClearRenderTargetView(rtv, blue, 0, NULL);
        if (last) {
            D3D12_RESOURCE_BARRIER to_copy = transition(buffers[index], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
            list->ResourceBarrier(1, &to_copy);
            D3D12_TEXTURE_COPY_LOCATION src = {};
            src.pResource = buffers[index];
            src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            D3D12_TEXTURE_COPY_LOCATION dst = {};
            dst.pResource = readback;
            dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            dst.PlacedFootprint = footprint;
            list->CopyTextureRegion(&dst, 0, 0, 0, &src, NULL);
            D3D12_RESOURCE_BARRIER to_present = transition(buffers[index], D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
            list->ResourceBarrier(1, &to_present);
        } else {
            D3D12_RESOURCE_BARRIER to_present = transition(buffers[index], D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
            list->ResourceBarrier(1, &to_present);
        }
        CHECK(list->Close(), "list Close");
        ID3D12CommandList *lists[] = {list};
        queue->ExecuteCommandLists(1, lists);
        CHECK(swap->Present(1, 0), "Present");

        CHECK(queue->Signal(fence, ++fence_value), "Signal");
        if (fence->GetCompletedValue() < fence_value) {
            fence->SetEventOnCompletion(fence_value, fence_event);
            WaitForSingleObject(fence_event, INFINITE);
        }
    }
    QueryPerformanceCounter(&t1);

    unsigned char *pixels = NULL;
    CHECK(readback->Map(0, NULL, (void **)&pixels), "Map");
    const unsigned char *center = pixels + footprint.Offset + (kHeight / 2) * footprint.Footprint.RowPitch + (kWidth / 2) * 4;
    int r = center[0], g = center[1], b = center[2];
    readback->Unmap(0, NULL);

    double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart / frames;
    printf("%d frames, %.2f ms per frame on average\n", frames, ms);
    printf("center pixel: %d,%d,%d (expected 0,0,255)\n", r, g, b);
    if (r != 0 || g != 0 || b != 255) return 1;
    printf("OK\n");
    return 0;
}
