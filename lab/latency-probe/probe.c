/* Measures the way of an input event to the screen. A second thread posts events to the window at random moments,
   as a mouse does; the game loop reads them, works, draws, and presents.
   Prints "event <frame> <time in ns>" for each event and "sample <frame> <time in ns>" for the moment at which a frame
   read its input. report.py joins them with DXMT_FRAME_LOG and DXMT_PRESENT_LOG, which have the same clock and frames.
   Usage: probe.exe [frames] [processor ms per frame] [work per pixel] [sync interval] [waitable: 0|1] [uneven ms] */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char vs_src[] =
    "float4 main(uint id : SV_VertexID) : SV_Position { return float4(id == 1 ? 3 : -1, id == 2 ? 3 : -1, 0, 1); }";
static const char ps_src[] =
    "cbuffer c : register(b0) { float work; float lit; float2 pad; };\n"
    "float4 main(float4 at : SV_Position) : SV_Target { float a = at.x;\n"
    "  [loop] for (int i = 0; i < (int)work; i++) a += sin(a * 1.7) * cos(a + i);\n"
    "  return float4(frac(a) * 0.2, lit, 0.3, 1); }";

static HWND window;
static volatile LONG done;

/* the clock of DXMT_FRAME_LOG */
static long long now_ns(void)
{
    FILETIME t;
    GetSystemTimePreciseAsFileTime(&t);
    return ((((long long)t.dwHighDateTime << 32) | t.dwLowDateTime) - 116444736000000000ll) * 100;
}

static DWORD WINAPI player(void *arg)
{
    while (!done)
    {
        Sleep(20 + rand() % 60);
        PostMessageA(window, WM_APP, 0, (LPARAM)now_ns());
    }
    return 0;
}

static void must(HRESULT hr, const char *step)
{
    if (SUCCEEDED(hr)) return;
    printf("FAILED at %s (hr=0x%08lx)\n", step, (unsigned long)hr);
    exit(1);
}

static ID3DBlob *compile(const char *source, const char *target)
{
    ID3DBlob *blob = NULL;
    must(D3DCompile(source, strlen(source), NULL, NULL, NULL, "main", target, 0, 0, &blob, NULL), "D3DCompile");
    return blob;
}

int main(int argc, char **argv)
{
    enum { WIDTH = 640, HEIGHT = 360 };
    int frames = argc > 1 ? atoi(argv[1]) : 600, sync = argc > 4 ? atoi(argv[4]) : 1, waitable = argc > 5 && atoi(argv[5]);
    double cpu = argc > 2 ? atof(argv[2]) : 2, uneven = argc > 6 ? atof(argv[6]) : 0;
    float data[4] = { argc > 3 ? atof(argv[3]) : 4 };
    WNDCLASSA wc = { 0 };
    DXGI_SWAP_CHAIN_DESC scd = { 0 };
    D3D11_BUFFER_DESC bd = { 0 };
    D3D11_RASTERIZER_DESC raster = { 0 };
    D3D11_VIEWPORT view = { 0, 0, WIDTH, HEIGHT, 0, 1 };
    long long *samples = calloc(frames, sizeof(*samples));
    struct { int frame; long long time; } *events = calloc(frames * 4, sizeof(*events));
    int event_count = 0;
    ID3D11RasterizerState *both_sides;
    IDXGISwapChain *swap;
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    ID3D11Texture2D *back;
    ID3D11RenderTargetView *rtv;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Buffer *constants;
    ID3DBlob *blob;
    HANDLE ready = NULL, thread;

    setvbuf(stdout, NULL, _IONBF, 0);
    timeBeginPeriod(1);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "BonfireLatency";
    RegisterClassA(&wc);
    /* On top, because macOS shows no frames of a covered window. */
    window = CreateWindowExA(WS_EX_TOPMOST, "BonfireLatency", "Bonfire latency probe", WS_POPUP | WS_VISIBLE, 100, 100, WIDTH, HEIGHT, NULL, NULL, wc.hInstance, NULL);
    scd.BufferCount = 2;
    scd.BufferDesc.Width = WIDTH;
    scd.BufferDesc.Height = HEIGHT;
    scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = window;
    scd.SampleDesc.Count = 1;
    scd.Windowed = TRUE;
    if (waitable)
    {
        scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        scd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    }
    must(D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &scd, &swap, &dev, NULL, &ctx), "device");
    if (waitable)
    {
        IDXGISwapChain2 *swap2;
        must(IDXGISwapChain_QueryInterface(swap, &IID_IDXGISwapChain2, (void **)&swap2), "IDXGISwapChain2");
        must(IDXGISwapChain2_SetMaximumFrameLatency(swap2, 1), "SetMaximumFrameLatency");
        ready = IDXGISwapChain2_GetFrameLatencyWaitableObject(swap2);
        if (!ready) must(E_FAIL, "GetFrameLatencyWaitableObject");
    }
    IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&back);
    must(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, NULL, &rtv), "CreateRenderTargetView");
    bd.ByteWidth = 16;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    must(ID3D11Device_CreateBuffer(dev, &bd, NULL, &constants), "CreateBuffer");
    blob = compile(vs_src, "vs_5_0");
    must(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), NULL, &vs), "CreateVertexShader");
    blob = compile(ps_src, "ps_5_0");
    must(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), NULL, &ps), "CreatePixelShader");
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &raster, &both_sides);
    ID3D11DeviceContext_RSSetState(ctx, both_sides);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &view);
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &constants);

    thread = CreateThread(NULL, 0, player, NULL, 0, NULL);
    for (int frame = 0; frame < frames; frame++)
    {
        MSG msg;
        long long end;
        if (ready) WaitForSingleObject(ready, 1000);
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_APP && event_count < frames * 4)
            {
                events[event_count].frame = frame;
                events[event_count++].time = msg.lParam;
                data[1] = 1 - data[1];
            }
            DispatchMessageA(&msg);
        }
        samples[frame] = now_ns();
        end = samples[frame] + (cpu + uneven * rand() / RAND_MAX) * 1e6;
        while (now_ns() < end);
        ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)constants, 0, NULL, data, 0, 0);
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
        ID3D11DeviceContext_Draw(ctx, 3, 0);
        must(IDXGISwapChain_Present(swap, sync, 0), "Present");
    }
    done = 1;
    WaitForSingleObject(thread, 1000);
    for (int i = 0; i < frames; i++) printf("sample %d %lld\n", i, samples[i]);
    for (int i = 0; i < event_count; i++) printf("event %d %lld\n", events[i].frame, events[i].time);
    printf("OK\n");
    return 0;
}
