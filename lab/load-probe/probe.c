/* Loads the D3D11 path as a game does, in two parts:
   1. shaders: time from new pixel shaders to their first finished draw, which is the hitch a player sees;
   2. frames: a full screen pass that is heavy on the GPU, as fast as it goes.
   The window always covers the screen, whatever the size of the image: macOS presents a smaller window through the
   compositor, which would be measured instead of the GPU.
   Usage: probe.exe [shaders] [seconds] [width] [height] [work per pixel] [present] [seed] [together]
   With present 0, frames wait for the GPU but never go to the screen, which leaves its refresh out of the result.
   Together is how many new shaders appear at once, as when a new place or enemy comes into view.
   With the same seed the shaders are the same in every run, which measures the caches.
   The image line is a hash of the second scene at a fixed instant: equal in two engines, equal pixels. */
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

static void print_image_hash(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *back, ID3D11RenderTargetView *rtv,
                             ID3D11Buffer *constants, ID3D11PixelShader *ps, float work)
{
    D3D11_TEXTURE2D_DESC td;
    ID3D11Texture2D *copy;
    D3D11_MAPPED_SUBRESOURCE map;
    ULONGLONG hash = 14695981039346656037ull;
    unsigned lit = 0;
    HRESULT hr;
    ID3D11Texture2D_GetDesc(back, &td);
    D3D11_VIEWPORT view = { 0, 0, td.Width, td.Height, 0, 1 };
    float data[4] = { 0.25f, work, td.Width, td.Height }, black[4] = { 0 };
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = ID3D11Device_CreateTexture2D(dev, &td, NULL, &copy);
    if (FAILED(hr)) fail("CreateTexture2D", hr);
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)constants, 0, NULL, data, 0, 0);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, black);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &view);
    ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)copy, (ID3D11Resource *)back);
    hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)copy, 0, D3D11_MAP_READ, 0, &map);
    if (FAILED(hr)) fail("Map", hr);
    for (UINT y = 0; y < td.Height; y++)
    {
        const DWORD *row = (const DWORD *)((const char *)map.pData + y * map.RowPitch);
        for (UINT x = 0; x < td.Width; x++)
        {
            hash = (hash ^ row[x]) * 1099511628211ull;
            lit += (row[x] & 0xffffff) != 0;
        }
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)copy, 0);
    ID3D11Texture2D_Release(copy);
    printf("image: %016llx   %.1f%% of the pixels are not black\n", hash, lit * 100.0 / (td.Width * td.Height));
}

int main(int argc, char **argv)
{
    int shaders = argc > 1 ? atoi(argv[1]) : 100;
    double seconds = argc > 2 ? atof(argv[2]) : 8;
    int width = argc > 3 ? atoi(argv[3]) : 1280, height = argc > 4 ? atoi(argv[4]) : 720;
    float work = argc > 5 ? atof(argv[5]) : 40;
    int present = argc > 6 ? atoi(argv[6]) : 1, together = argc > 8 ? atoi(argv[8]) : 1;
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
    ID3D11PixelShader *ps = NULL, **created;
    ID3D11Buffer *constants;
    D3D11_TEXTURE2D_DESC td = { 0 };
    D3D11_BUFFER_DESC bd = { 0 };
    D3D11_RASTERIZER_DESC raster = { 0 };
    ID3D11RasterizerState *both_sides;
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
    /* The triangle faces away from the viewer, and the default state would discard it. */
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &raster, &both_sides);
    ID3D11DeviceContext_RSSetState(ctx, both_sides);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &constants);

    if (shaders)
    {
        int stalls = shaders / together;
        double *times = malloc(stalls * sizeof(double)), total = 0, cpu = cpu_ms();
        D3D11_VIEWPORT view = { 0, 0, 16, 16, 0, 1 };
        float data[4] = { 0, 2, 16, 16 };
        ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)constants, 0, NULL, data, 0, 0);
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &small_rtv, NULL);
        ID3D11DeviceContext_RSSetViewports(ctx, 1, &view);
        created = malloc(together * sizeof(*created));
        for (int i = 0; i < stalls; i++)
        {
            D3D11_MAPPED_SUBRESOURCE map;
            double begin = now_ms();
            for (int j = 0; j < together; j++)
            {
                ID3DBlob *next = code[i * together + j];
                hr = ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(next), ID3D10Blob_GetBufferSize(next), NULL, &created[j]);
                if (FAILED(hr)) fail("CreatePixelShader", hr);
            }
            for (int j = 0; j < together; j++)
            {
                ID3D11DeviceContext_PSSetShader(ctx, created[j], NULL, 0);
                ID3D11DeviceContext_Draw(ctx, 3, 0);
            }
            ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)small);
            hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &map);
            if (FAILED(hr)) fail("Map", hr);
            ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
            times[i] = now_ms() - begin;
            total += times[i];
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
        }
        cpu = cpu_ms() - cpu;
        qsort(times, stalls, sizeof(double), compare);
        printf("shaders: %d stalls of %d   mean %.2f ms   median %.2f ms   p90 %.2f ms   p99 %.2f ms   processor %.2f ms each\n",
               stalls, together, total / stalls, times[stalls / 2], times[(int)(stalls * 0.9)], times[(int)(stalls * 0.99)], cpu / stalls);
    }

    if (seconds > 0)
    {
        enum { MAX = 1 << 17 };
        double *times = malloc(MAX * sizeof(double)), begin, last;
        D3D11_VIEWPORT view = { 0, 0, width, height, 0, 1 };
        int frames = 0;
        ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(code[shaders]), ID3D10Blob_GetBufferSize(code[shaders]), NULL, &ps);
        print_image_hash(dev, ctx, back, rtv, constants, ps, work);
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
