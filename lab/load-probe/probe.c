/* Loads the D3D11 path as a game does, in two parts:
   1. shaders: time from a new pixel shader to its first finished draw, which is the hitch a player sees;
   2. frames: a full screen pass that is heavy on the GPU, as fast as it goes.
   The window always covers the screen, whatever the size of the image: macOS presents a smaller window through the
   compositor, which would be measured instead of the GPU.
   Usage: probe.exe [shaders] [seconds] [width] [height] [work per pixel] [present] [seed]
   With present 0, frames wait for the GPU but never go to the screen, which leaves its refresh out of the result.
   With the same seed the shaders are the same in every run, which measures the caches. */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char vs_src[] =
    "float4 main(uint id : SV_VertexID) : SV_Position { return float4(id == 1 ? 3 : -1, id == 2 ? 3 : -1, 0, 1); }";

/* %f makes every shader unique, so that no cache answers for the compiler. */
static const char ps_src[] =
    "cbuffer c : register(b0) { float time; float work; float2 size; };\n"
    "float noise(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * %f); }\n"
    "float layer(float2 p) { float2 i = floor(p), f = frac(p); f = f * f * (3 - 2 * f);\n"
    "  return lerp(lerp(noise(i), noise(i + float2(1, 0)), f.x), lerp(noise(i + float2(0, 1)), noise(i + 1), f.x), f.y); }\n"
    "float4 main(float4 at : SV_Position) : SV_Target {\n"
    "  float2 p = at.xy / size * 6; float sum = 0, scale = 0.5; float3 color = 0;\n"
    "  [loop] for (int i = 0; i < (int)work; i++) {\n"
    "    sum += layer(p + time) * scale;\n"
    "    if (sum > %f) { color.r += sqrt(sum) * scale; p = p.yx * 1.7 + sum; } else { color.g += pow(abs(sum), 1.3); p = p * 1.9 - sum; }\n"
    "    color.b += atan2(p.x, p.y + 0.01) * 0.02; scale = max(scale * 0.6, 0.05);\n"
    "  }\n"
    "  return float4(saturate(color), 1); }";

static LARGE_INTEGER frequency;

static double now_ms(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart * 1e3 / frequency.QuadPart;
}

/* Processor time of this process: unlike the clock, it barely depends on what else the machine is doing. */
static double cpu_ms(void)
{
    FILETIME created, ended, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &ended, &kernel, &user);
    return (((ULONGLONG)kernel.dwHighDateTime << 32 | kernel.dwLowDateTime) + ((ULONGLONG)user.dwHighDateTime << 32 | user.dwLowDateTime)) / 1e4;
}

static int fail(const char *step, HRESULT hr)
{
    printf("FAILED at %s (hr=0x%08lx)\n", step, (unsigned long)hr);
    exit(1);
}

static int compare(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static ID3DBlob *compile(const char *source, const char *target)
{
    ID3DBlob *blob = NULL, *errors = NULL;
    HRESULT hr = D3DCompile(source, strlen(source), NULL, NULL, NULL, "main", target, 0, 0, &blob, &errors);
    if (FAILED(hr))
    {
        if (errors) printf("%s\n", (char *)ID3D10Blob_GetBufferPointer(errors));
        fail("D3DCompile", hr);
    }
    return blob;
}

int main(int argc, char **argv)
{
    int shaders = argc > 1 ? atoi(argv[1]) : 100;
    double seconds = argc > 2 ? atof(argv[2]) : 8;
    int width = argc > 3 ? atoi(argv[3]) : 1280, height = argc > 4 ? atoi(argv[4]) : 720;
    float work = argc > 5 ? atof(argv[5]) : 40;
    int present = argc > 6 ? atoi(argv[6]) : 1;
    D3D11_QUERY_DESC finished = { D3D11_QUERY_EVENT, 0 };
    ID3D11Query *query;
    WNDCLASSA wc = { 0 };
    DXGI_SWAP_CHAIN_DESC scd = { 0 };
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    IDXGISwapChain *swap;
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    ID3D11Texture2D *back, *small, *staging;
    ID3D11RenderTargetView *rtv, *small_rtv;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps = NULL;
    ID3D11Buffer *constants;
    D3D11_TEXTURE2D_DESC td = { 0 };
    D3D11_BUFFER_DESC bd = { 0 };
    ID3DBlob *blob, **code;
    HWND window;
    HRESULT hr;
    MSG msg;

    QueryPerformanceFrequency(&frequency);
    srand(argc > 7 ? atoi(argv[7]) : GetTickCount() ^ GetCurrentProcessId());
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "BonfireLoad";
    RegisterClassA(&wc);
    window = CreateWindowA("BonfireLoad", "Bonfire load probe", WS_POPUP | WS_VISIBLE, 0, 0, GetSystemMetrics(SM_CXSCREEN),
                           GetSystemMetrics(SM_CYSCREEN), NULL, NULL, wc.hInstance, NULL);

    scd.BufferCount = 2;
    scd.BufferDesc.Width = width;
    scd.BufferDesc.Height = height;
    scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = window;
    scd.SampleDesc.Count = 1;
    scd.Windowed = TRUE;
    hr = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &scd, &swap, &dev, NULL, &ctx);
    if (FAILED(hr)) fail("D3D11CreateDeviceAndSwapChain", hr);
    IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&back);
    hr = ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, NULL, &rtv);
    if (FAILED(hr)) fail("CreateRenderTargetView", hr);

    td.Width = td.Height = 16;
    td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;
    ID3D11Device_CreateTexture2D(dev, &td, NULL, &small);
    ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)small, NULL, &small_rtv);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Device_CreateTexture2D(dev, &td, NULL, &staging);

    bd.ByteWidth = 16;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    hr = ID3D11Device_CreateBuffer(dev, &bd, NULL, &constants);
    if (FAILED(hr)) fail("CreateBuffer", hr);
    blob = compile(vs_src, "vs_5_0");
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), NULL, &vs);

    code = malloc((shaders + 1) * sizeof(*code));
    for (int i = 0; i <= shaders; i++)
    {
        char source[4096];
        /* The last one is the fixed scene of the second part. */
        double seed = i < shaders ? 40000 + rand() % 9000 + rand() / (RAND_MAX + 1.0) : 43758.5453;
        snprintf(source, sizeof(source), ps_src, seed, i < shaders ? 0.3 + (rand() % 1000) / 2500.0 : 0.5);
        code[i] = compile(source, "ps_5_0");
    }

    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &constants);

    if (shaders)
    {
        double *times = malloc(shaders * sizeof(double)), total = 0, cpu = cpu_ms();
        D3D11_VIEWPORT view = { 0, 0, 16, 16, 0, 1 };
        float data[4] = { 0, 2, 16, 16 };
        ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)constants, 0, NULL, data, 0, 0);
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &small_rtv, NULL);
        ID3D11DeviceContext_RSSetViewports(ctx, 1, &view);
        for (int i = 0; i < shaders; i++)
        {
            D3D11_MAPPED_SUBRESOURCE map;
            double begin = now_ms();
            hr = ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(code[i]), ID3D10Blob_GetBufferSize(code[i]), NULL, &ps);
            if (FAILED(hr)) fail("CreatePixelShader", hr);
            ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
            ID3D11DeviceContext_Draw(ctx, 3, 0);
            ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)small);
            hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &map);
            if (FAILED(hr)) fail("Map", hr);
            ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
            times[i] = now_ms() - begin;
            total += times[i];
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
        }
        cpu = cpu_ms() - cpu;
        qsort(times, shaders, sizeof(double), compare);
        printf("shaders: %d   mean %.2f ms   median %.2f ms   p99 %.2f ms   processor %.2f ms each\n", shaders,
               total / shaders, times[shaders / 2], times[(int)(shaders * 0.99)], cpu / shaders);
    }

    if (seconds > 0)
    {
        enum { MAX = 1 << 17 };
        double *times = malloc(MAX * sizeof(double)), begin, last;
        D3D11_VIEWPORT view = { 0, 0, width, height, 0, 1 };
        int frames = 0;
        ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(code[shaders]), ID3D10Blob_GetBufferSize(code[shaders]), NULL, &ps);
        hr = ID3D11Device_CreateQuery(dev, &finished, &query);
        if (FAILED(hr)) fail("CreateQuery", hr);
        /* The first second warms up and is left out. */
        begin = last = now_ms() + 1000;
        while (frames < MAX && now_ms() < begin + seconds * 1000)
        {
            float data[4] = { now_ms() / 4000.0 - (int)(now_ms() / 4000.0), work, width, height };
            double t;
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
            ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)constants, 0, NULL, data, 0, 0);
            ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
            ID3D11DeviceContext_RSSetViewports(ctx, 1, &view);
            ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
            ID3D11DeviceContext_Draw(ctx, 3, 0);
            if (present) hr = IDXGISwapChain_Present(swap, 0, 0);
            else
            {
                ID3D11DeviceContext_End(ctx, (ID3D11Asynchronous *)query);
                ID3D11DeviceContext_Flush(ctx);
                while ((hr = ID3D11DeviceContext_GetData(ctx, (ID3D11Asynchronous *)query, NULL, 0, 0)) == S_FALSE) SwitchToThread();
            }
            if (FAILED(hr)) fail("Present", hr);
            t = now_ms();
            if (t < begin) { last = t; continue; }
            times[frames++] = t - last;
            last = t;
        }
        if (frames < 10) fail("frames: too few", 0);
        begin = 0;
        for (int i = 0; i < frames; i++) begin += times[i];
        qsort(times, frames, sizeof(double), compare);
        printf("frames: %dx%d   %.1f fps   median %.2f ms   p99 %.2f ms\n", width, height, frames * 1000.0 / begin,
               times[frames / 2], times[(int)(frames * 0.99)]);
    }
    printf("OK\n");
    return 0;
}
