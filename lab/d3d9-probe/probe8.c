/* Test of the Direct3D 8 path: fixed function, textures, and shaders 1.x, compared with the expected colors.
   mingw has no import library for d3d8, so it is loaded by name. Exits with 0 if everything is right. */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d8.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIZE 64
#define RED 0xffff0000
#define GREEN 0xff00ff00
#define BLUE 0xff0000ff
#define BLACK 0xff000000

#define MUST(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) { printf("FAILED %s: 0x%08lx\n", #call, (unsigned long)hr_); return 1; } } while (0)

struct vertex { float x, y, z, rhw; DWORD color; float u, v; };
#define FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1)

static IDirect3DDevice8 *dev;
static IDirect3DSurface8 *target, *readback;
static int failures, checks;

static void expect_at(const char *name, int x, int y, DWORD want)
{
    POINT origin = {0, 0};
    RECT all = {0, 0, SIZE, SIZE};
    D3DLOCKED_RECT lr;
    DWORD got = 0xdead0001;
    if (SUCCEEDED(IDirect3DDevice8_CopyRects(dev, target, &all, 1, readback, &origin)) && SUCCEEDED(IDirect3DSurface8_LockRect(readback, &lr, NULL, D3DLOCK_READONLY)))
    {
        got = ((DWORD *)((char *)lr.pBits + y * lr.Pitch))[x];
        IDirect3DSurface8_UnlockRect(readback);
    }
    int ok = 1;
    for (int shift = 0; shift < 32; shift += 8)
        if (abs((int)(got >> shift & 0xff) - (int)(want >> shift & 0xff)) > 2) ok = 0;
    checks++;
    if (!ok) { failures++; printf("  WRONG %-24s at %d,%d: got %08lx, expected %08lx\n", name, x, y, got, want); }
}

static void quad(DWORD color, float z, float size)
{
    struct vertex q[] = {{-0.5f, -0.5f, z, 1, color, 0, 0}, {size - 0.5f, -0.5f, z, 1, color, 1, 0},
                         {-0.5f, size - 0.5f, z, 1, color, 0, 1}, {size - 0.5f, size - 0.5f, z, 1, color, 1, 1}};
    IDirect3DDevice8_SetVertexShader(dev, FVF);
    IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(q[0]));
}

static void clear(DWORD color) { IDirect3DDevice8_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, color, 1.0f, 0); }

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    WNDCLASSA wc = {.lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "BonfireD3D8Probe"};
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowA(wc.lpszClassName, "Bonfire D3D8 probe", WS_POPUP | WS_VISIBLE, 80, 80, 320, 240, NULL, NULL, wc.hInstance, NULL);

    HMODULE lib = LoadLibraryA("d3d8.dll");
    IDirect3D8 *(WINAPI *create)(UINT) = lib ? (void *)GetProcAddress(lib, "Direct3DCreate8") : NULL;
    IDirect3D8 *d3d = create ? create(D3D_SDK_VERSION) : NULL;
    if (!d3d) { printf("FAILED Direct3DCreate8\n"); return 1; }
    D3DADAPTER_IDENTIFIER8 adapter;
    char module[MAX_PATH];
    IDirect3D8_GetAdapterIdentifier(d3d, 0, 0, &adapter);
    GetModuleFileNameA(lib, module, sizeof(module));
    printf("%d-bit, %s, driver %s, %s\n", (int)sizeof(void *) * 8, adapter.Description, adapter.Driver, module);

    D3DDISPLAYMODE mode;
    MUST(IDirect3D8_GetAdapterDisplayMode(d3d, 0, &mode));
    D3DPRESENT_PARAMETERS pp = {.BackBufferWidth = 320, .BackBufferHeight = 240, .BackBufferFormat = mode.Format, .BackBufferCount = 1,
                                .SwapEffect = D3DSWAPEFFECT_DISCARD, .hDeviceWindow = hwnd, .Windowed = TRUE};
    MUST(IDirect3D8_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev));
    IDirect3DSurface8 *depth;
    MUST(IDirect3DDevice8_CreateRenderTarget(dev, SIZE, SIZE, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, FALSE, &target));
    MUST(IDirect3DDevice8_CreateDepthStencilSurface(dev, SIZE, SIZE, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, &depth));
    MUST(IDirect3DDevice8_CreateImageSurface(dev, SIZE, SIZE, D3DFMT_A8R8G8B8, &readback));
    MUST(IDirect3DDevice8_SetRenderTarget(dev, target, depth));
    IDirect3DDevice8_SetRenderState(dev, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice8_SetRenderState(dev, D3DRS_ZENABLE, D3DZB_TRUE);
    IDirect3DDevice8_BeginScene(dev);

    clear(RED);
    expect_at("clear", 32, 32, RED);
    quad(GREEN, 0.4f, SIZE);
    quad(BLUE, 0.6f, SIZE);
    expect_at("fixed function and depth", 32, 32, GREEN);

    static const DWORD four[4] = {RED, GREEN, BLUE, 0xffffffff};
    IDirect3DTexture8 *tex;
    D3DLOCKED_RECT lr;
    MUST(IDirect3DDevice8_CreateTexture(dev, 2, 2, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex));
    MUST(IDirect3DTexture8_LockRect(tex, 0, &lr, NULL, 0));
    memcpy(lr.pBits, four, 8);
    memcpy((char *)lr.pBits + lr.Pitch, four + 2, 8);
    IDirect3DTexture8_UnlockRect(tex, 0);
    clear(BLACK);
    IDirect3DDevice8_SetTexture(dev, 0, (IDirect3DBaseTexture8 *)tex);
    quad(0xff808080, 0.5f, SIZE);
    expect_at("texture modulated", 16, 16, 0xff800000);
    expect_at("texture modulated", 16, 48, 0xff000080);

    /* mov oPos, v0 / mov oD0, c0, and mov r0, 1 - v0: the token streams of version 1.1. */
    static const DWORD declaration[] = {D3DVSD_STREAM(0), D3DVSD_REG(0, D3DVSDT_FLOAT4), D3DVSD_END()};
    static const DWORD vs_code[] = {D3DVS_VERSION(1, 1), 0x00000001, 0xc00f0000, 0x90e40000, 0x00000001, 0xd00f0000, 0xa0e40000, 0x0000ffff};
    static const DWORD ps_code[] = {D3DPS_VERSION(1, 1), 0x00000001, 0x800f0000, 0x96e40000, 0x0000ffff};
    static const float positions[4][4] = {{-1, 1, 0, 1}, {1, 1, 0, 1}, {-1, -1, 0, 1}, {1, -1, 0, 1}};
    static const float color[4] = {1, 0.25f, 0.5f, 0};
    DWORD vs, ps;
    MUST(IDirect3DDevice8_CreateVertexShader(dev, declaration, vs_code, &vs, 0));
    MUST(IDirect3DDevice8_CreatePixelShader(dev, ps_code, &ps));
    clear(BLACK);
    IDirect3DDevice8_SetVertexShader(dev, vs);
    IDirect3DDevice8_SetPixelShader(dev, ps);
    IDirect3DDevice8_SetVertexShaderConstant(dev, 0, color, 1);
    IDirect3DDevice8_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, positions, sizeof(positions[0]));
    expect_at("shaders 1.1", 32, 32, 0xff00bf80);

    IDirect3DDevice8_EndScene(dev);
    MUST(IDirect3DDevice8_Present(dev, NULL, NULL, NULL, NULL));
    printf("%s: %d of %d checks right\n", failures ? "FAILED" : "OK", checks - failures, checks);
    return failures != 0;
}
