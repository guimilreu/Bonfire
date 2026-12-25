/* Smoke test of the D3D11 path: draws a triangle, reads the backbuffer back, and checks the pixels.
   Exits with 0 if the image is right. Prints the adapter to show which D3D11 implementation answered. */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WIDTH 640
#define HEIGHT 360

static const char vs_src[] = "float4 main(float2 p : POSITION) : SV_Position { return float4(p, 0, 1); }";
static const char ps_src[] = "float4 main() : SV_Target { return float4(0, 1, 0, 1); }";

static int fail(const char *step, HRESULT hr)
{
    printf("FAILED at %s (hr=0x%08lx)\n", step, (unsigned long)hr);
    return 1;
}

int main(int argc, char **argv)
{
    /* Frames to draw: the default is enough for the smoke test; measurements need more. */
    int frames = argc > 1 ? atoi(argv[1]) : 120;
    if (frames < 1) frames = 120;
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "BonfireProbe";
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowA("BonfireProbe", "Bonfire DX11 probe", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                              100, 100, WIDTH, HEIGHT, NULL, NULL, wc.hInstance, NULL);

    DXGI_SWAP_CHAIN_DESC scd = {0};
    scd.BufferCount = 2;
    scd.BufferDesc.Width = WIDTH;
    scd.BufferDesc.Height = HEIGHT;
    scd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.OutputWindow = hwnd;
    scd.SampleDesc.Count = 1;
    scd.Windowed = TRUE;

    D3D_FEATURE_LEVEL wanted = D3D_FEATURE_LEVEL_11_0, got;
    IDXGISwapChain *swap;
    ID3D11Device *dev;
    ID3D11DeviceContext *ctx;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &wanted, 1,
                                               D3D11_SDK_VERSION, &scd, &swap, &dev, &got, &ctx);
    if (FAILED(hr)) return fail("D3D11CreateDeviceAndSwapChain", hr);

    IDXGIDevice *dxgi_dev;
    IDXGIAdapter *adapter;
    DXGI_ADAPTER_DESC ad;
    ID3D11Device_QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxgi_dev);
    IDXGIDevice_GetAdapter(dxgi_dev, &adapter);
    IDXGIAdapter_GetDesc(adapter, &ad);
    printf("adapter: %ls (feature level 0x%x)\n", ad.Description, got);

    ID3D11Texture2D *back;
    ID3D11RenderTargetView *rtv;
    IDXGISwapChain_GetBuffer(swap, 0, &IID_ID3D11Texture2D, (void **)&back);
    hr = ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)back, NULL, &rtv);
    if (FAILED(hr)) return fail("CreateRenderTargetView", hr);

    ID3DBlob *vs_blob, *ps_blob, *errors = NULL;
    hr = D3DCompile(vs_src, strlen(vs_src), NULL, NULL, NULL, "main", "vs_5_0", 0, 0, &vs_blob, &errors);
    if (FAILED(hr)) return fail("D3DCompile vs", hr);
    hr = D3DCompile(ps_src, strlen(ps_src), NULL, NULL, NULL, "main", "ps_5_0", 0, 0, &ps_blob, &errors);
    if (FAILED(hr)) return fail("D3DCompile ps", hr);

    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11InputLayout *layout;
    ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vs_blob), ID3D10Blob_GetBufferSize(vs_blob), NULL, &vs);
    ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(ps_blob), ID3D10Blob_GetBufferSize(ps_blob), NULL, &ps);
    D3D11_INPUT_ELEMENT_DESC il = {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
    hr = ID3D11Device_CreateInputLayout(dev, &il, 1, ID3D10Blob_GetBufferPointer(vs_blob), ID3D10Blob_GetBufferSize(vs_blob), &layout);
    if (FAILED(hr)) return fail("CreateInputLayout", hr);

    float verts[] = {-0.5f, -0.5f, 0.0f, 0.5f, 0.5f, -0.5f};
    D3D11_BUFFER_DESC bd = {0};
    bd.ByteWidth = sizeof(verts);
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA init = {verts, 0, 0};
    ID3D11Buffer *vb;
    hr = ID3D11Device_CreateBuffer(dev, &bd, &init, &vb);
    if (FAILED(hr)) return fail("CreateBuffer", hr);

    D3D11_RASTERIZER_DESC rd = {0};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    ID3D11RasterizerState *rs;
    ID3D11Device_CreateRasterizerState(dev, &rd, &rs);

    D3D11_TEXTURE2D_DESC td;
    ID3D11Texture2D_GetDesc(back, &td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D *staging;
    hr = ID3D11Device_CreateTexture2D(dev, &td, NULL, &staging);
    if (FAILED(hr)) return fail("CreateTexture2D staging", hr);

    D3D11_VIEWPORT vp = {0, 0, WIDTH, HEIGHT, 0, 1};
    UINT stride = 2 * sizeof(float), offset = 0;
    float blue[4] = {0, 0, 1, 1};
    unsigned char center[4] = {0}, corner[4] = {0};

    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    for (int frame = 0; frame < frames; frame++) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);

        ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
        ID3D11DeviceContext_RSSetViewports(ctx, 1, &vp);
        ID3D11DeviceContext_RSSetState(ctx, rs);
        ID3D11DeviceContext_ClearRenderTargetView(ctx, rtv, blue);
        ID3D11DeviceContext_IASetInputLayout(ctx, layout);
        ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ID3D11DeviceContext_IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &offset);
        ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0);
        ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
        ID3D11DeviceContext_Draw(ctx, 3, 0);

        if (frame == frames - 1) {
            D3D11_MAPPED_SUBRESOURCE map;
            ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)back);
            hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &map);
            if (FAILED(hr)) return fail("Map staging", hr);
            const unsigned char *px = map.pData;
            memcpy(center, px + (HEIGHT / 2) * map.RowPitch + (WIDTH / 2) * 4, 4);
            memcpy(corner, px + 5 * map.RowPitch + 5 * 4, 4);
            ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
        }
        hr = IDXGISwapChain_Present(swap, 1, 0);
        if (FAILED(hr)) return fail("Present", hr);
    }

    QueryPerformanceCounter(&t1);
    double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart / frames;
    printf("%d frames, %.2f ms per frame on average\n", frames, ms);
    printf("center pixel: %d,%d,%d (expected 0,255,0)\n", center[0], center[1], center[2]);
    printf("corner pixel: %d,%d,%d (expected 0,0,255)\n", corner[0], corner[1], corner[2]);

    int ok = center[0] == 0 && center[1] == 255 && center[2] == 0 &&
             corner[0] == 0 && corner[1] == 0 && corner[2] == 255;
    printf(ok ? "OK\n" : "FAILED: the image is not the expected one\n");
    return ok ? 0 : 1;
}
