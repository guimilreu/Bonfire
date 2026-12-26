/* Makes late frames on purpose, each with a known cause, to check that the frame log blames the right one.
   Prints one line per late frame: "<frame> <cause>", with the names of HitchCause in BonfireKit.
   Usage: probe.exe [rounds]   (run it with DXMT_FRAME_LOG set) */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WARM_UP = 200, GAP = 30, MAX_ROUNDS = 16, TOGETHER = 16 };

static const char vs_src[] =
    "float4 main(uint id : SV_VertexID) : SV_Position { return float4(id == 1 ? 3 : -1, id == 2 ? 3 : -1, 0, 1); }";
static const char ps_src[] =
    "cbuffer c : register(b0) { float work; float3 pad; };\n"
    "float4 main(float4 at : SV_Position) : SV_Target { float a = at.x * %f;\n"
    "  [loop] for (int i = 0; i < (int)work; i++) { a += sin(a * %f) * cos(a + i); if (a > %f) a = pow(abs(a), 0.3); }\n"
    "  return float4(frac(a), 0.2, 0.3, 1); }";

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

static ID3D11PixelShader *new_shader(ID3D11Device *dev)
{
    char source[1024];
    ID3D11PixelShader *ps;
    ID3DBlob *blob;
    snprintf(source, sizeof(source), ps_src, 1 + rand() / 4000.0, 1 + rand() / 5000.0, 2 + rand() / 6000.0);
    blob = compile(source, "ps_5_0");
    must(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), NULL, &ps), "CreatePixelShader");
    ID3D10Blob_Release(blob);
    return ps;
}

int main(int argc, char **argv)
{
    static const char *causes[] = { "pipelineCompilation", "gpu", "game", "gameWaiting", "resources" };
    enum { CAUSES = sizeof(causes) / sizeof(*causes), SIZE = 2048 };
    int rounds = argc > 1 ? min(atoi(argv[1]), MAX_ROUNDS) : 3, frames = WARM_UP + rounds * CAUSES * GAP + GAP;
    WNDCLASSA wc = { 0 };
    DXGI_SWAP_CHAIN_DESC scd = { 0 };
    D3D11_BUFFER_DESC bd = { 0 };
    D3D11_VIEWPORT view = { 0, 0, 640, 360, 0, 1 };
    IDXGISwapChain *swap;
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    ID3D11Texture2D *back;
    ID3D11RenderTargetView *rtv;
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ordinary, *fresh[MAX_ROUNDS * TOGETHER];
    ID3D11Buffer *constants;
    D3D11_RASTERIZER_DESC raster = { 0 };
    ID3D11RasterizerState *both_sides;
    ID3DBlob *blob;
    HWND window;
    void *pixels = malloc(SIZE * SIZE * 4);

    setvbuf(stdout, NULL, _IONBF, 0);
    srand(GetTickCount());
    memset(pixels, 0x55, SIZE * SIZE * 4);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "BonfireHitch";
    RegisterClassA(&wc);
    window = CreateWindowA("BonfireHitch", "Bonfire hitch probe", WS_POPUP | WS_VISIBLE, 100, 100, 640, 360, NULL, NULL, wc.hInstance, NULL);
    scd.BufferCount = 2;
    scd.BufferDesc.Width = 640;
    scd.BufferDesc.Height = 360;
    scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = window;
    scd.SampleDesc.Count = 1;
    scd.Windowed = TRUE;
    must(D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &scd, &swap, &dev, NULL, &ctx), "device");
    IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&back);
    must(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, NULL, &rtv), "CreateRenderTargetView");
    bd.ByteWidth = 16;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    must(ID3D11Device_CreateBuffer(dev, &bd, NULL, &constants), "CreateBuffer");
    blob = compile(vs_src, "vs_5_0");
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), NULL, &vs);
    ordinary = new_shader(dev);
    /* Compiling HLSL is not what a game does while it runs, so it happens before the first frame. */
    for (int i = 0; i < rounds * TOGETHER; i++) fresh[i] = new_shader(dev);

    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(ctx, 0, 1, &constants);
    /* The triangle faces away from the viewer, and the default state would discard it. */
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    ID3D11Device_CreateRasterizerState(dev, &raster, &both_sides);
    ID3D11DeviceContext_RSSetState(ctx, both_sides);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &view);
    for (int frame = 0; frame < frames; frame++)
    {
        int turn = frame >= WARM_UP && (frame - WARM_UP) % GAP == 0 ? (frame - WARM_UP) / GAP : -1;
        int cause = turn >= 0 && turn < rounds * CAUSES ? turn % CAUSES : -1;
        float data[4] = { cause == 1 ? 12000 : 4 };
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
        if (cause >= 0) printf("%d %s\n", frame, causes[cause]);
        if (cause == 2) for (DWORD end = GetTickCount() + 90; GetTickCount() < end;);
        if (cause == 3) Sleep(90);
        if (cause == 4)
            for (int i = 0; i < 40; i++)
            {
                D3D11_TEXTURE2D_DESC td = { SIZE, SIZE, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
                D3D11_SUBRESOURCE_DATA init = { pixels, SIZE * 4 };
                ID3D11Texture2D *texture;
                must(ID3D11Device_CreateTexture2D(dev, &td, &init, &texture), "CreateTexture2D");
                ID3D11Texture2D_Release(texture);
            }
        ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)constants, 0, NULL, data, 0, 0);
        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
        for (int i = 0; cause == 0 && i < TOGETHER; i++)
        {
            ID3D11DeviceContext_PSSetShader(ctx, fresh[turn / CAUSES * TOGETHER + i], NULL, 0);
            ID3D11DeviceContext_Draw(ctx, 3, 0);
        }
        ID3D11DeviceContext_PSSetShader(ctx, ordinary, NULL, 0);
        ID3D11DeviceContext_Draw(ctx, 3, 0);
        must(IDXGISwapChain_Present(swap, 1, 0), "Present");
    }
    printf("OK\n");
    return 0;
}
