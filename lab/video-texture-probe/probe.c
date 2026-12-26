/* Checks the video texture formats NV12 and P010 of Direct3D 11 bit by bit: creation, initial data, copies through
   staging textures, updates, Map, and views of both planes for shaders, render targets and unordered access.
   Usage: probe.exe   (needs no window; prints one line per check, and ends with 0 only if all of them passed) */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <string.h>

enum { W = 64, H = 48, PITCH = 256, SLICES = 2, ROWS = H + H / 2 };

static ID3D11Device *dev;
static ID3D11DeviceContext *ctx;
static int wide, failures; /* wide: P010, two bytes for each value */
static const char *name;

static void check(BOOL good, const char *what)
{
    printf("%s %-46s %s\n", name, what, good ? "ok" : "FAILED");
    if (!good) failures++;
}

static void must(HRESULT hr, const char *step)
{
    if (SUCCEEDED(hr)) return;
    printf("%s FAILED at %s (hr=0x%08lx)\n", name, step, (unsigned long)hr);
    fflush(stdout);
    ExitProcess(1);
}

/* A frame in memory: H rows of brightness, then H/2 rows of colour pairs. Every seed gives other values. */
typedef struct { BYTE data[ROWS * PITCH]; } Frame;

static unsigned value(int x, int row, int seed)
{
    unsigned v = x * 3 + row * 5 + seed * 41 + (row >= H) * 97 + x * row / 7;
    return wide ? (v * 13 & 1023) << 6 : v & 255; /* P010 keeps its 10 bits at the top */
}

static void put(BYTE *base, int pitch, int x, int row, unsigned v)
{
    if (wide) ((WORD *)(base + row * pitch))[x] = v;
    else base[row * pitch + x] = v;
}

static unsigned get(const BYTE *base, int pitch, int x, int row)
{
    return wide ? ((const WORD *)(base + row * pitch))[x] : base[row * pitch + x];
}

static void fill(BYTE *base, int pitch, int seed)
{
    for (int row = 0; row < ROWS; row++)
        for (int x = 0; x < W; x++) put(base, pitch, x, row, value(x, row, seed));
}

static ID3D11Texture2D *texture(D3D11_USAGE usage, UINT bind, UINT access, int slices, const D3D11_SUBRESOURCE_DATA *data)
{
    D3D11_TEXTURE2D_DESC d = { W, H, 1, slices, wide ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12, { 1, 0 }, usage, bind, access, 0 };
    ID3D11Texture2D *t;
    must(ID3D11Device_CreateTexture2D(dev, &d, data, &t), "CreateTexture2D");
    return t;
}

/* Reads a slice back and compares it with `want` */
static BOOL holds(ID3D11Texture2D *t, UINT slice, const Frame *want)
{
    ID3D11Texture2D *staging = texture(D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 1, NULL);
    D3D11_MAPPED_SUBRESOURCE m;
    int wrong = 0;
    ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)staging, 0, 0, 0, 0, (ID3D11Resource *)t, slice, NULL);
    must(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m), "Map(READ)");
    for (int row = 0; row < ROWS; row++)
        for (int x = 0; x < W; x++) {
            unsigned is = get(m.pData, m.RowPitch, x, row), should = get(want->data, PITCH, x, row);
            if (is != should && !wrong++) printf("  first difference at %d,%d: %u instead of %u\n", x, row, is, should);
        }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
    ID3D11Texture2D_Release(staging);
    return !wrong;
}

static ID3DBlob *compile(const char *source, const char *target)
{
    ID3DBlob *blob = NULL;
    must(D3DCompile(source, strlen(source), NULL, NULL, NULL, "main", target, 0, 0, &blob, NULL), "D3DCompile");
    return blob;
}

static HRESULT srv(ID3D11Texture2D *t, DXGI_FORMAT format, ID3D11ShaderResourceView **view)
{
    D3D11_SHADER_RESOURCE_VIEW_DESC d = { format, D3D11_SRV_DIMENSION_TEXTURE2D };
    d.Texture2D.MipLevels = 1;
    *view = NULL;
    return ID3D11Device_CreateShaderResourceView(dev, (ID3D11Resource *)t, &d, view);
}

/* Draws brightness and colour of `t` into an ordinary target, the way a player does, and compares every pixel */
static BOOL draws(ID3D11Texture2D *t, const Frame *want, BOOL as_integers)
{
    static const char vs_src[] =
        "float4 main(uint id : SV_VertexID) : SV_Position { return float4(id == 2 ? 3 : -1, id == 1 ? 3 : -1, 0, 1); }";
    static const char ps_src[] =
        "Texture2D<float> luma : register(t0); Texture2D<float2> chroma : register(t1);\n"
        "float4 main(float4 at : SV_Position) : SV_Target { return float4(luma[at.xy], chroma[at.xy / 2], 1); }";
    static const char ps_int_src[] =
        "Texture2D<uint> luma : register(t0); Texture2D<uint2> chroma : register(t1);\n"
        "uint4 main(float4 at : SV_Position) : SV_Target { return uint4(luma[at.xy], chroma[at.xy / 2], 1); }";
    D3D11_TEXTURE2D_DESC d = { W, H, 1, 1, as_integers ? DXGI_FORMAT_R16G16B16A16_UINT : DXGI_FORMAT_R16G16B16A16_UNORM,
                               { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
    D3D11_VIEWPORT view = { 0, 0, W, H, 0, 1 };
    ID3DBlob *vb = compile(vs_src, "vs_5_0"), *pb = compile(as_integers ? ps_int_src : ps_src, "ps_5_0");
    ID3D11VertexShader *vs;
    ID3D11PixelShader *ps;
    ID3D11Texture2D *target, *staging;
    ID3D11RenderTargetView *rtv, *none = NULL;
    ID3D11ShaderResourceView *views[2], *empty[2] = { 0 };
    D3D11_MAPPED_SUBRESOURCE m;
    int wrong = 0, scale = wide || as_integers ? 1 : 257; /* 8 bits stretched to 16 */
    must(ID3D11Device_CreateVertexShader(dev, ID3D10Blob_GetBufferPointer(vb), ID3D10Blob_GetBufferSize(vb), NULL, &vs), "CreateVertexShader");
    must(ID3D11Device_CreatePixelShader(dev, ID3D10Blob_GetBufferPointer(pb), ID3D10Blob_GetBufferSize(pb), NULL, &ps), "CreatePixelShader");
    must(ID3D11Device_CreateTexture2D(dev, &d, NULL, &target), "CreateTexture2D(target)");
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    must(ID3D11Device_CreateTexture2D(dev, &d, NULL, &staging), "CreateTexture2D(staging)");
    must(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)target, NULL, &rtv), "CreateRenderTargetView");
    must(srv(t, as_integers ? (wide ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R8_UINT) : (wide ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM), &views[0]), "brightness view");
    must(srv(t, as_integers ? (wide ? DXGI_FORMAT_R16G16_UINT : DXGI_FORMAT_R8G8_UINT) : (wide ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM), &views[1]), "colour view");
    ID3D11DeviceContext_IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(ctx, vs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(ctx, ps, NULL, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 2, views);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &rtv, NULL);
    ID3D11DeviceContext_RSSetViewports(ctx, 1, &view);
    ID3D11DeviceContext_Draw(ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(ctx, 0, 2, empty);
    ID3D11DeviceContext_OMSetRenderTargets(ctx, 1, &none, NULL);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)target);
    must(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &m), "Map(target)");
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const WORD *is = (const WORD *)((BYTE *)m.pData + y * m.RowPitch) + x * 4;
            unsigned should[3] = { get(want->data, PITCH, x, y), get(want->data, PITCH, x / 2 * 2, H + y / 2), get(want->data, PITCH, x / 2 * 2 + 1, H + y / 2) };
            for (int i = 0; i < 3; i++)
                if (is[i] != should[i] * scale && !wrong++) printf("  first difference at %d,%d channel %d: %u instead of %u\n", x, y, i, is[i], should[i] * scale);
        }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
    ID3D11ShaderResourceView_Release(views[0]); ID3D11ShaderResourceView_Release(views[1]);
    ID3D11RenderTargetView_Release(rtv); ID3D11Texture2D_Release(target); ID3D11Texture2D_Release(staging);
    ID3D11VertexShader_Release(vs); ID3D11PixelShader_Release(ps); ID3D10Blob_Release(vb); ID3D10Blob_Release(pb);
    return !wrong;
}

static void clears(void)
{
    ID3D11Texture2D *t = texture(D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 1, NULL);
    D3D11_RENDER_TARGET_VIEW_DESC d = { wide ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM, D3D11_RTV_DIMENSION_TEXTURE2D };
    ID3D11RenderTargetView *view;
    static Frame want;
    int most = wide ? 65535 : 255;
    float colour[4] = { 51 / 255.0f, 204 / 255.0f, 0, 0 };
    for (int row = 0; row < ROWS; row++)
        for (int x = 0; x < W; x++) put(want.data, PITCH, x, row, row < H || !(x & 1) ? most / 5 : most / 5 * 4);
    must(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, &d, &view), "brightness target");
    ID3D11DeviceContext_ClearRenderTargetView(ctx, view, colour);
    ID3D11RenderTargetView_Release(view);
    d.Format = wide ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;
    must(ID3D11Device_CreateRenderTargetView(dev, (ID3D11Resource *)t, &d, &view), "colour target");
    ID3D11DeviceContext_ClearRenderTargetView(ctx, view, colour);
    ID3D11RenderTargetView_Release(view);
    check(holds(t, 0, &want), "both planes as render targets");
    ID3D11Texture2D_Release(t);
}

static void computes(void)
{
    static const char cs_src[] =
        "RWTexture2D<float> luma : register(u0); RWTexture2D<float2> chroma : register(u1);\n"
        "[numthreads(1, 1, 1)] void main(uint3 at : SV_DispatchThreadID)\n"
        "{ luma[at.xy] = at.x / %s; if (all(at.xy < uint2(32, 24))) chroma[at.xy] = float2(at.y, 100 + at.x) / %s; }";
    ID3D11Texture2D *t = texture(D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, 0, 1, NULL);
    D3D11_UNORDERED_ACCESS_VIEW_DESC d = { wide ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R8_UNORM, D3D11_UAV_DIMENSION_TEXTURE2D };
    ID3D11UnorderedAccessView *views[2], *empty[2] = { 0 };
    ID3D11ComputeShader *cs;
    ID3DBlob *blob;
    static Frame want;
    char source[512];
    snprintf(source, sizeof(source), cs_src, wide ? "65535.0" : "255.0", wide ? "65535.0" : "255.0");
    blob = compile(source, "cs_5_0");
    for (int row = 0; row < ROWS; row++)
        for (int x = 0; x < W; x++) put(want.data, PITCH, x, row, row < H ? x : x & 1 ? 100 + x / 2 : row - H);
    must(ID3D11Device_CreateComputeShader(dev, ID3D10Blob_GetBufferPointer(blob), ID3D10Blob_GetBufferSize(blob), NULL, &cs), "CreateComputeShader");
    must(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t, &d, &views[0]), "brightness access");
    d.Format = wide ? DXGI_FORMAT_R16G16_UNORM : DXGI_FORMAT_R8G8_UNORM;
    must(ID3D11Device_CreateUnorderedAccessView(dev, (ID3D11Resource *)t, &d, &views[1]), "colour access");
    ID3D11DeviceContext_CSSetShader(ctx, cs, NULL, 0);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 2, views, NULL);
    ID3D11DeviceContext_Dispatch(ctx, W, H, 1);
    ID3D11DeviceContext_CSSetUnorderedAccessViews(ctx, 0, 2, empty, NULL);
    check(holds(t, 0, &want), "both planes written by a compute shader");
    ID3D11UnorderedAccessView_Release(views[0]); ID3D11UnorderedAccessView_Release(views[1]);
    ID3D11ComputeShader_Release(cs); ID3D10Blob_Release(blob); ID3D11Texture2D_Release(t);
}

static void refuses(void)
{
    ID3D11Texture2D *t = texture(D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 1, NULL), *odd = NULL;
    D3D11_TEXTURE2D_DESC d = { W + 1, H, 1, 1, wide ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE };
    ID3D11ShaderResourceView *view = NULL;
    check(FAILED(ID3D11Device_CreateTexture2D(dev, &d, NULL, &odd)), "odd width is refused");
    check(FAILED(srv(t, wide ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12, &view)), "view of the whole format is refused");
    check(FAILED(srv(t, DXGI_FORMAT_R8G8B8A8_UNORM, &view)), "view of another size is refused");
    ID3D11Texture2D_Release(t);
}

static void all(void)
{
    static Frame a, b, mixed, zero;
    D3D11_SUBRESOURCE_DATA data[SLICES] = { { a.data, PITCH }, { b.data, PITCH } };
    D3D11_BOX box = { 16, 8, 0, 48, 40, 1 };
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D *t, *list, *staging, *other;
    ID3D11DeviceContext *deferred;
    ID3D11CommandList *commands;
    UINT support = 0;
    name = wide ? "P010" : "NV12";
    fill(a.data, PITCH, 1);
    fill(b.data, PITCH, 2);
    /* `mixed` is `a` with the box out of `b` */
    mixed = a;
    for (int row = 0; row < ROWS; row++)
        for (int x = box.left; x < box.right; x++) {
            BOOL inside = row < H ? row >= box.top && row < box.bottom : row - H >= box.top / 2 && row - H < box.bottom / 2;
            if (inside) put(mixed.data, PITCH, x, row, get(b.data, PITCH, x, row));
        }

    must(ID3D11Device_CheckFormatSupport(dev, wide ? DXGI_FORMAT_P010 : DXGI_FORMAT_NV12, &support), "CheckFormatSupport");
    check((support & D3D11_FORMAT_SUPPORT_TEXTURE2D) && (support & D3D11_FORMAT_SUPPORT_SHADER_SAMPLE), "format is reported as supported");

    t = texture(D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 1, NULL);
    check(holds(t, 0, &zero), "new texture is empty");
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)t, 0, NULL, a.data, PITCH, 0);
    check(holds(t, 0, &a), "UpdateSubresource");
    check(draws(t, &a, FALSE), "both planes in a pixel shader");
    check(draws(t, &a, TRUE), "both planes in a pixel shader, as integers");

    list = texture(D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, SLICES, data);
    check(holds(list, 0, &a) && holds(list, 1, &b), "array with initial data");
    ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)t, 0, box.left, box.top, 0, (ID3D11Resource *)list, 1, &box);
    check(holds(t, 0, &mixed), "copy of a part from an array slice");
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)t, 0, NULL, b.data, PITCH, 0);
    ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)list, 1, NULL, a.data, PITCH, 0);
    {
        /* the source of a partial update starts at the box: gather that part of `b` first */
        static Frame part;
        int w = box.right - box.left, h = box.bottom - box.top, bytes = w << wide;
        for (int row = 0; row < h; row++) memcpy(part.data + row * PITCH, b.data + (box.top + row) * PITCH + (box.left << wide), bytes);
        for (int row = 0; row < h / 2; row++) memcpy(part.data + (h + row) * PITCH, b.data + (H + box.top / 2 + row) * PITCH + (box.left << wide), bytes);
        ID3D11DeviceContext_UpdateSubresource(ctx, (ID3D11Resource *)list, 1, &box, part.data, PITCH, 0);
    }
    check(holds(list, 1, &mixed) && holds(list, 0, &a), "UpdateSubresource of a part of an array slice");

    staging = texture(D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE, 1, NULL);
    must(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_WRITE, 0, &m), "Map(WRITE)");
    fill(m.pData, m.RowPitch, 1);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)t, (ID3D11Resource *)staging);
    check(holds(t, 0, &a), "Map of a staging texture and CopyResource");
    other = texture(D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 1, &data[1]);
    check(holds(other, 0, &b), "staging texture with initial data");
    ID3D11DeviceContext_CopySubresourceRegion(ctx, (ID3D11Resource *)staging, 0, box.left, box.top, 0, (ID3D11Resource *)other, 0, &box);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)t, (ID3D11Resource *)staging);
    check(holds(t, 0, &mixed), "copy of a part between staging textures");
    ID3D11Texture2D_Release(staging); ID3D11Texture2D_Release(other); ID3D11Texture2D_Release(list);

    other = texture(D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE, D3D11_CPU_ACCESS_WRITE, 1, &data[1]);
    check(draws(other, &b, FALSE), "dynamic texture with initial data");
    must(ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)other, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map(WRITE_DISCARD)");
    fill(m.pData, m.RowPitch, 1);
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)other, 0);
    check(draws(other, &a, FALSE) && holds(other, 0, &a), "Map of a dynamic texture");
    must(ID3D11Device_CreateDeferredContext(dev, 0, &deferred), "CreateDeferredContext");
    must(ID3D11DeviceContext_Map(deferred, (ID3D11Resource *)other, 0, D3D11_MAP_WRITE_DISCARD, 0, &m), "Map(deferred)");
    fill(m.pData, m.RowPitch, 2);
    ID3D11DeviceContext_Unmap(deferred, (ID3D11Resource *)other, 0);
    must(ID3D11DeviceContext_FinishCommandList(deferred, FALSE, &commands), "FinishCommandList");
    ID3D11DeviceContext_ExecuteCommandList(ctx, commands, FALSE);
    check(draws(other, &b, FALSE), "Map of a dynamic texture on a deferred context");
    ID3D11CommandList_Release(commands); ID3D11DeviceContext_Release(deferred);
    ID3D11Texture2D_Release(other); ID3D11Texture2D_Release(t);

    clears();
    computes();
    refuses();
}

int main(void)
{
    static const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    name = "setup";
    must(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, &level, 1, D3D11_SDK_VERSION, &dev, NULL, &ctx), "D3D11CreateDevice");
    for (wide = 0; wide < 2; wide++) all();
    ID3D11DeviceContext_Release(ctx);
    ID3D11Device_Release(dev);
    printf("%s\n", failures ? "SOME CHECKS FAILED" : "all checks passed");
    return failures != 0;
}
