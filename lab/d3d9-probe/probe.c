/* Test of the Direct3D 9 path. Draws to offscreen targets, so a covered window does not change the results.
   probe.exe check            compares what each feature draws with the color that Direct3D 9 defines for it
   probe.exe draws [N] [F]    CPU time of F frames with N draw calls each and state changes between them
   probe.exe shaders [N]      time that the first draw with each of N new pixel shaders holds the game
   probe.exe present [F]      draws and presents F frames with vsync, and prints how long Present blocks
   Exits with 0 if everything is right. */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d9.h>
#include <d3dx9.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIZE 64
#define RED 0xffff0000
#define GREEN 0xff00ff00
#define BLUE 0xff0000ff
#define WHITE 0xffffffff
#define BLACK 0xff000000

static IDirect3D9 *d3d;
static IDirect3DDevice9 *dev;
static IDirect3DSurface9 *target, *readback, *backbuffer, *depth;
static int failures, checks;

#define MUST(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) { printf("FAILED %s: 0x%08lx\n", #call, (unsigned long)hr_); exit(1); } } while (0)

struct vertex { float x, y, z, rhw; DWORD color; float u, v; };
#define FVF_2D (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1)
struct vertex3d { float x, y, z; float nx, ny, nz; DWORD color; float u, v; };
#define FVF_3D (D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX1)

static DWORD read_from(IDirect3DSurface9 *surface, int x, int y)
{
    D3DLOCKED_RECT lr;
    HRESULT hr = IDirect3DDevice9_GetRenderTargetData(dev, surface, readback);
    if (FAILED(hr)) return 0xdead0001;
    if (FAILED(IDirect3DSurface9_LockRect(readback, &lr, NULL, D3DLOCK_READONLY))) return 0xdead0002;
    DWORD pixel = ((DWORD *)((char *)lr.pBits + y * lr.Pitch))[x];
    IDirect3DSurface9_UnlockRect(readback);
    return pixel;
}

static void expect_at(const char *name, int x, int y, DWORD want, int tolerance)
{
    DWORD got = read_from(target, x, y);
    int ok = 1;
    for (int shift = 0; shift < 32; shift += 8)
        if (abs((int)(got >> shift & 0xff) - (int)(want >> shift & 0xff)) > tolerance) ok = 0;
    checks++;
    if (!ok) { failures++; printf("  WRONG %-34s at %d,%d: got %08lx, expected %08lx\n", name, x, y, got, want); }
}
#define expect(name, want) expect_at(name, SIZE / 2, SIZE / 2, want, 2)

/* Float states travel as the bits of a DWORD. */
static DWORD float_bits(float f) { DWORD d; memcpy(&d, &f, sizeof(d)); return d; }
static void rs(D3DRENDERSTATETYPE state, DWORD value) { IDirect3DDevice9_SetRenderState(dev, state, value); }
static void tss(DWORD stage, D3DTEXTURESTAGESTATETYPE state, DWORD value) { IDirect3DDevice9_SetTextureStageState(dev, stage, state, value); }
static void samp(DWORD sampler, D3DSAMPLERSTATETYPE state, DWORD value) { IDirect3DDevice9_SetSamplerState(dev, sampler, state, value); }

/* Known state before each check, so that they do not depend on each other. */
static IDirect3DStateBlock9 *defaults;
static void begin(DWORD clear)
{
    IDirect3DStateBlock9_Apply(defaults);
    IDirect3DDevice9_SetRenderTarget(dev, 0, target);
    IDirect3DDevice9_SetDepthStencilSurface(dev, depth);
    IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, clear, 1.0f, 0);
    IDirect3DDevice9_BeginScene(dev);
}
static void end(void) { IDirect3DDevice9_EndScene(dev); }

static void quad_uv(float x0, float y0, float x1, float y1, float z, DWORD color, float u0, float v0, float u1, float v1)
{
    /* Direct3D 9 puts pixel centers on integers, so a quad that covers whole pixels starts half a pixel before. */
    struct vertex q[] = {
        {x0 - 0.5f, y0 - 0.5f, z, 1, color, u0, v0}, {x1 - 0.5f, y0 - 0.5f, z, 1, color, u1, v0},
        {x0 - 0.5f, y1 - 0.5f, z, 1, color, u0, v1}, {x1 - 0.5f, y1 - 0.5f, z, 1, color, u1, v1},
    };
    IDirect3DDevice9_SetFVF(dev, FVF_2D);
    IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(q[0]));
}
static void quad(DWORD color, float z) { quad_uv(0, 0, SIZE, SIZE, z, color, 0, 0, 1, 1); }

static void *assemble(const char *source)
{
    ID3DXBuffer *code = NULL, *errors = NULL;
    HRESULT hr = D3DXAssembleShader(source, strlen(source), NULL, NULL, 0, &code, &errors);
    if (FAILED(hr)) { printf("FAILED to assemble (0x%08lx): %s\n%s\n", (unsigned long)hr, errors ? (char *)ID3DXBuffer_GetBufferPointer(errors) : "", source); exit(1); }
    return ID3DXBuffer_GetBufferPointer(code);
}
static IDirect3DPixelShader9 *pixel_shader(const char *source)
{
    IDirect3DPixelShader9 *ps = NULL;
    MUST(IDirect3DDevice9_CreatePixelShader(dev, assemble(source), &ps));
    return ps;
}
static IDirect3DVertexShader9 *vertex_shader(const char *source)
{
    IDirect3DVertexShader9 *vs = NULL;
    MUST(IDirect3DDevice9_CreateVertexShader(dev, assemble(source), &vs));
    return vs;
}

static IDirect3DTexture9 *texture(D3DFORMAT format, int w, int h, const void *data, int row, int rows)
{
    IDirect3DTexture9 *tex;
    D3DLOCKED_RECT lr;
    MUST(IDirect3DDevice9_CreateTexture(dev, w, h, 1, 0, format, D3DPOOL_MANAGED, &tex, NULL));
    MUST(IDirect3DTexture9_LockRect(tex, 0, &lr, NULL, 0));
    for (int i = 0; i < rows; i++) memcpy((char *)lr.pBits + i * lr.Pitch, (const char *)data + i * row, row);
    IDirect3DTexture9_UnlockRect(tex, 0);
    return tex;
}
static void use_texture(int stage, void *tex) { IDirect3DDevice9_SetTexture(dev, stage, tex); }

/* Draws a full target quad of the texture alone. */
static void show(void *tex)
{
    use_texture(0, tex);
    tss(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    tss(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    tss(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    tss(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    quad(WHITE, 0);
}

static void check_fixed_function(void)
{
    begin(RED);
    end();
    expect("clear", RED);

    begin(RED);
    quad_uv(8, 8, 24, 24, 0, GREEN, 0, 0, 1, 1);
    end();
    expect_at("raster first pixel", 8, 8, GREEN, 0);
    expect_at("raster last pixel", 23, 23, GREEN, 0);
    expect_at("raster before", 7, 8, RED, 0);
    expect_at("raster after", 24, 23, RED, 0);

    /* Direct3D 9 colors the flat triangle with the first vertex. */
    struct vertex flat[] = {{-1, -1, 0, 1, GREEN}, {200, -1, 0, 1, RED}, {-1, 200, 0, 1, BLUE}};
    begin(BLACK);
    rs(D3DRS_SHADEMODE, D3DSHADE_FLAT);
    IDirect3DDevice9_SetFVF(dev, FVF_2D);
    IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, flat, sizeof(flat[0]));
    end();
    expect("flat shading", GREEN);

    struct vertex fan[] = {{-1, -1, 0, 1, GREEN}, {80, -1, 0, 1, GREEN}, {80, 80, 0, 1, GREEN}, {-1, 80, 0, 1, GREEN}};
    begin(BLACK);
    IDirect3DDevice9_SetFVF(dev, FVF_2D);
    IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLEFAN, 2, fan, sizeof(fan[0]));
    end();
    expect_at("triangle fan 1", 48, 16, GREEN, 0);
    expect_at("triangle fan 2", 16, 48, GREEN, 0);

    struct vertex point = {32, 32, 0, 1, GREEN};
    float point_size = 9;
    begin(BLACK);
    rs(D3DRS_POINTSIZE, float_bits(point_size));
    IDirect3DDevice9_SetFVF(dev, FVF_2D);
    IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_POINTLIST, 1, &point, sizeof(point));
    end();
    expect("point size", GREEN);
    expect_at("point size edge", 29, 29, GREEN, 0);
    expect_at("point size outside", 40, 32, BLACK, 0);

    begin(BLACK);
    rs(D3DRS_FILLMODE, D3DFILL_WIREFRAME);
    quad_uv(-10, -10, 100, 100, 0, GREEN, 0, 0, 1, 1);
    end();
    expect_at("wireframe interior", 20, 40, BLACK, 0);

    /* Transform and light: a white light straight at the quad, material diffuse (0.5, 0.25, 1). */
    D3DMATRIX id = {{{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}}};
    D3DLIGHT9 light = {.Type = D3DLIGHT_DIRECTIONAL, .Diffuse = {1, 1, 1, 1}, .Direction = {0, 0, 1}};
    D3DMATERIAL9 material = {.Diffuse = {0.5f, 0.25f, 1, 1}, .Ambient = {1, 1, 1, 1}};
    struct vertex3d lit[] = {{-1, 1, 0.5f, 0, 0, -1, WHITE, 0, 0}, {1, 1, 0.5f, 0, 0, -1, WHITE, 1, 0},
                             {-1, -1, 0.5f, 0, 0, -1, WHITE, 0, 1}, {1, -1, 0.5f, 0, 0, -1, WHITE, 1, 1}};
    begin(BLACK);
    IDirect3DDevice9_SetTransform(dev, D3DTS_WORLD, &id);
    IDirect3DDevice9_SetTransform(dev, D3DTS_VIEW, &id);
    IDirect3DDevice9_SetTransform(dev, D3DTS_PROJECTION, &id);
    IDirect3DDevice9_SetLight(dev, 0, &light);
    IDirect3DDevice9_LightEnable(dev, 0, TRUE);
    IDirect3DDevice9_SetMaterial(dev, &material);
    rs(D3DRS_LIGHTING, TRUE);
    rs(D3DRS_AMBIENT, 0xff330000);
    rs(D3DRS_DIFFUSEMATERIALSOURCE, D3DMCS_MATERIAL);
    IDirect3DDevice9_SetFVF(dev, FVF_3D);
    IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, lit, sizeof(lit[0]));
    end();
    expect("lighting", 0xffb340ff);

    /* Linear fog from 0 to 1 at z = 0.5: half of the fog color. */
    float fog_start = 0, fog_end = 1;
    for (int table = 0; table < 2; table++)
    {
        begin(BLACK);
        IDirect3DDevice9_SetTransform(dev, D3DTS_WORLD, &id);
        IDirect3DDevice9_SetTransform(dev, D3DTS_VIEW, &id);
        IDirect3DDevice9_SetTransform(dev, D3DTS_PROJECTION, &id);
        rs(D3DRS_FOGENABLE, TRUE);
        rs(D3DRS_FOGCOLOR, RED);
        rs(table ? D3DRS_FOGTABLEMODE : D3DRS_FOGVERTEXMODE, D3DFOG_LINEAR);
        rs(D3DRS_FOGSTART, float_bits(fog_start));
        rs(D3DRS_FOGEND, float_bits(fog_end));
        IDirect3DDevice9_SetFVF(dev, FVF_3D);
        IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, lit, sizeof(lit[0]));
        end();
        expect(table ? "table fog" : "vertex fog", 0xffff8080);
    }

    float plane[4] = {1, 0, 0, 0};
    begin(BLACK);
    IDirect3DDevice9_SetTransform(dev, D3DTS_WORLD, &id);
    IDirect3DDevice9_SetTransform(dev, D3DTS_VIEW, &id);
    IDirect3DDevice9_SetTransform(dev, D3DTS_PROJECTION, &id);
    IDirect3DDevice9_SetClipPlane(dev, 0, plane);
    rs(D3DRS_CLIPPLANEENABLE, 1);
    IDirect3DDevice9_SetFVF(dev, FVF_3D);
    IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, lit, sizeof(lit[0]));
    end();
    expect_at("clip plane, clipped half", 16, 32, BLACK, 0);
    expect_at("clip plane, visible half", 48, 32, WHITE, 0);

    begin(BLACK);
    quad(0x80ff0000, 0);
    rs(D3DRS_ALPHABLENDENABLE, TRUE);
    rs(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    rs(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    quad(0x8000ff00, 0);
    end();
    expect("alpha blending", 0x807f8000);

    begin(BLACK);
    rs(D3DRS_ALPHATESTENABLE, TRUE);
    rs(D3DRS_ALPHAFUNC, D3DCMP_GREATER);
    rs(D3DRS_ALPHAREF, 0x80);
    quad(0x81ff0000, 0);
    quad(0x8000ff00, 0);
    end();
    expect("alpha test", 0x81ff0000);

    begin(BLACK);
    rs(D3DRS_ZENABLE, D3DZB_TRUE);
    quad(GREEN, 0.4f);
    quad(RED, 0.6f);
    end();
    expect("depth test", GREEN);

    begin(BLACK);
    rs(D3DRS_STENCILENABLE, TRUE);
    rs(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
    rs(D3DRS_STENCILREF, 1);
    quad_uv(0, 0, 32, SIZE, 0, BLUE, 0, 0, 1, 1);
    rs(D3DRS_STENCILFUNC, D3DCMP_EQUAL);
    rs(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
    quad(GREEN, 0);
    end();
    expect_at("stencil inside", 16, 32, GREEN, 0);
    expect_at("stencil outside", 48, 32, BLACK, 0);

    RECT scissor = {16, 16, 48, 48};
    begin(BLACK);
    rs(D3DRS_SCISSORTESTENABLE, TRUE);
    rs(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN);
    IDirect3DDevice9_SetScissorRect(dev, &scissor);
    quad(WHITE, 0);
    end();
    expect("color write mask", 0xffffff00);
    expect_at("scissor", 15, 32, BLACK, 0);

    begin(BLACK);
    rs(D3DRS_SRGBWRITEENABLE, TRUE);
    quad(0xff808080, 0);
    end();
    expect("sRGB write", 0xffbcbcbc);
}

static void check_textures(void)
{
    static const DWORD four[4] = {RED, GREEN, BLUE, WHITE};
    static const WORD r5g6b5[16] = {0xf800, 0xf800, 0xf800, 0xf800, 0xf800, 0xf800, 0xf800, 0xf800, 0xf800, 0xf800, 0xf800, 0xf800, 0xf800, 0xf800, 0xf800, 0xf800};
    static const BYTE l8[4] = {0x60, 0x60, 0x60, 0x60};
    static const WORD dxt1[4] = {0x07e0, 0x07e0, 0, 0};
    static const WORD dxt5[8] = {0x4040, 0, 0, 0, 0x001f, 0x001f, 0, 0};

    IDirect3DTexture9 *argb = texture(D3DFMT_A8R8G8B8, 2, 2, four, 8, 2);
    begin(BLACK);
    show(argb);
    end();
    expect_at("texture 0,0", 16, 16, RED, 0);
    expect_at("texture 1,0", 48, 16, GREEN, 0);
    expect_at("texture 0,1", 16, 48, BLUE, 0);

    begin(BLACK); show(texture(D3DFMT_R5G6B5, 4, 4, r5g6b5, 8, 4)); end();
    expect("R5G6B5", RED);
    begin(BLACK); show(texture(D3DFMT_L8, 2, 2, l8, 2, 2)); end();
    expect("L8", 0xff606060);
    begin(BLACK); show(texture(D3DFMT_A8, 2, 2, l8, 2, 2)); end();
    expect("A8", 0x60000000);
    begin(BLACK); show(texture(D3DFMT_DXT1, 4, 4, dxt1, 8, 1)); end();
    expect("DXT1", GREEN);
    begin(BLACK); show(texture(D3DFMT_DXT5, 4, 4, dxt5, 16, 1)); end();
    expect("DXT5", 0x400000ff);

    /* Border and wrap: the right three quarters of the quad are outside the texture. */
    begin(BLACK);
    samp(0, D3DSAMP_ADDRESSU, D3DTADDRESS_BORDER);
    samp(0, D3DSAMP_ADDRESSV, D3DTADDRESS_BORDER);
    samp(0, D3DSAMP_BORDERCOLOR, 0xff804020);
    use_texture(0, argb);
    tss(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    tss(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    quad_uv(0, 0, SIZE, SIZE, 0, WHITE, 0, 0, 4, 4);
    end();
    expect_at("border inside", 4, 4, RED, 0);
    expect("border color", 0xff804020);
    begin(BLACK);
    samp(0, D3DSAMP_ADDRESSU, D3DTADDRESS_BORDER);
    samp(0, D3DSAMP_ADDRESSV, D3DTADDRESS_BORDER);
    samp(0, D3DSAMP_BORDERCOLOR, WHITE);
    use_texture(0, argb);
    tss(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    tss(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    quad_uv(0, 0, SIZE, SIZE, 0, WHITE, 0, 0, 4, 4);
    end();
    expect("white border", WHITE);

    /* An unbound texture gives opaque black to a pixel shader. */
    IDirect3DPixelShader9 *sample = pixel_shader("ps_2_0\ndcl t0.xy\ndcl_2d s0\ntexld r0, t0, s0\nmov oC0, r0\n");
    begin(GREEN);
    IDirect3DDevice9_SetPixelShader(dev, sample);
    quad(WHITE, 0);
    end();
    expect("unbound texture", BLACK);

    /* Mip levels: level 1 forced with the bias, then with the maximum level. */
    IDirect3DTexture9 *mips;
    D3DLOCKED_RECT lr;
    MUST(IDirect3DDevice9_CreateTexture(dev, 2 * SIZE, 2 * SIZE, 3, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &mips, NULL));
    for (int level = 0; level < 3; level++)
    {
        MUST(IDirect3DTexture9_LockRect(mips, level, &lr, NULL, 0));
        for (int y = 0; y < 2 * SIZE >> level; y++)
            for (int x = 0; x < 2 * SIZE >> level; x++) ((DWORD *)((char *)lr.pBits + y * lr.Pitch))[x] = four[level];
        IDirect3DTexture9_UnlockRect(mips, level);
    }
    begin(BLACK);
    samp(0, D3DSAMP_MIPFILTER, D3DTEXF_POINT);
    show(mips);
    end();
    expect("mip level 1", GREEN);
    float bias = 1;
    begin(BLACK);
    samp(0, D3DSAMP_MIPFILTER, D3DTEXF_POINT);
    samp(0, D3DSAMP_MIPMAPLODBIAS, float_bits(bias));
    show(mips);
    end();
    expect("mip bias", BLUE);
    begin(BLACK);
    samp(0, D3DSAMP_MIPFILTER, D3DTEXF_POINT);
    samp(0, D3DSAMP_MAXMIPLEVEL, 2);
    show(mips);
    end();
    expect("maximum mip level", BLUE);

    /* Texture stages: diffuse * texture + specular-like constant from the texture factor. */
    begin(BLACK);
    use_texture(0, argb);
    rs(D3DRS_TEXTUREFACTOR, 0xff0000ff);
    tss(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    tss(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    tss(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    tss(1, D3DTSS_COLOROP, D3DTOP_ADD);
    tss(1, D3DTSS_COLORARG1, D3DTA_CURRENT);
    tss(1, D3DTSS_COLORARG2, D3DTA_TFACTOR);
    quad(0xff808080, 0);
    end();
    expect_at("texture stages", 16, 16, 0xff8000ff, 2);

    IDirect3DCubeTexture9 *cube;
    MUST(IDirect3DDevice9_CreateCubeTexture(dev, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &cube, NULL));
    for (int face = 0; face < 6; face++)
    {
        MUST(IDirect3DCubeTexture9_LockRect(cube, face, 0, &lr, NULL, 0));
        *(DWORD *)lr.pBits = face == D3DCUBEMAP_FACE_NEGATIVE_Y ? GREEN : RED;
        IDirect3DCubeTexture9_UnlockRect(cube, face, 0);
    }
    begin(BLACK);
    use_texture(0, cube);
    IDirect3DDevice9_SetPixelShader(dev, pixel_shader("ps_2_0\ndef c0, 0.1, -1, 0.1, 0\ndcl_cube s0\nmov r0, c0\ntexld r0, r0, s0\nmov oC0, r0\n"));
    quad(WHITE, 0);
    end();
    expect("cube texture", GREEN);

    IDirect3DVolumeTexture9 *volume;
    D3DLOCKED_BOX lb;
    MUST(IDirect3DDevice9_CreateVolumeTexture(dev, 1, 1, 2, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &volume, NULL));
    MUST(IDirect3DVolumeTexture9_LockBox(volume, 0, &lb, NULL, 0));
    *(DWORD *)lb.pBits = RED;
    *(DWORD *)((char *)lb.pBits + lb.SlicePitch) = GREEN;
    IDirect3DVolumeTexture9_UnlockBox(volume, 0);
    begin(BLACK);
    use_texture(0, volume);
    IDirect3DDevice9_SetPixelShader(dev, pixel_shader("ps_2_0\ndef c0, 0.5, 0.5, 0.75, 0\ndcl_volume s0\nmov r0, c0\ntexld r0, r0, s0\nmov oC0, r0\n"));
    quad(WHITE, 0);
    end();
    expect("volume texture", GREEN);

    /* The same slot with one type of texture after another: Metal does not let views of different types share a slot. */
    begin(BLACK);
    use_texture(0, cube);
    IDirect3DDevice9_SetPixelShader(dev, sample);
    quad(WHITE, 0);
    end();
    begin(BLACK);
    use_texture(0, argb);
    IDirect3DDevice9_SetPixelShader(dev, sample);
    quad(WHITE, 0);
    end();
    expect_at("2D after a mismatched cube", 16, 16, RED, 0);
}

static void check_shaders(void)
{
    static const float color[4] = {0.25f, 0.5f, 0.75f, 1};
    IDirect3DVertexDeclaration9 *decl;
    static const D3DVERTEXELEMENT9 elements[] = {
        {0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0},
        {0, 24, D3DDECLTYPE_D3DCOLOR, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0},
        {1, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 1},
        D3DDECL_END()};
    MUST(IDirect3DDevice9_CreateVertexDeclaration(dev, elements, &decl));
    struct vertex3d full[] = {{-1, 1, 0, 0, 0, -1, WHITE, 0, 0}, {1, 1, 0, 0, 0, -1, WHITE, 1, 0},
                              {-1, -1, 0, 0, 0, -1, WHITE, 0, 1}, {1, -1, 0, 0, 0, -1, WHITE, 1, 1}};

    begin(BLACK);
    IDirect3DDevice9_SetFVF(dev, FVF_3D);
    IDirect3DDevice9_SetVertexShader(dev, vertex_shader("vs_2_0\ndcl_position v0\nmov oPos, v0\nmov oD0, c0\n"));
    IDirect3DDevice9_SetPixelShader(dev, pixel_shader("ps_2_0\ndcl v0\nmov oC0, v0\n"));
    IDirect3DDevice9_SetVertexShaderConstantF(dev, 0, color, 1);
    IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, full, sizeof(full[0]));
    end();
    expect("shaders 2.0", 0xff4080bf);

    /* vs_1_1 and ps_1_4, as in the first Direct3D 8 and 9 games. */
    begin(BLACK);
    IDirect3DDevice9_SetFVF(dev, FVF_3D);
    IDirect3DDevice9_SetVertexShader(dev, vertex_shader("vs_1_1\ndcl_position v0\nmov oPos, v0\nmov oD0, c0\n"));
    IDirect3DDevice9_SetPixelShader(dev, pixel_shader("ps_1_4\nadd r0, v0, c1\n"));
    static const float quarter[4] = {0.25f, 0, 0, 0};
    IDirect3DDevice9_SetVertexShaderConstantF(dev, 0, color, 1);
    IDirect3DDevice9_SetPixelShaderConstantF(dev, 1, quarter, 1);
    IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, full, sizeof(full[0]));
    end();
    expect("shaders 1.x", 0xff8080bf);

    /* Shader model 3: a loop, a dynamic branch, and relative constant addressing. */
    IDirect3DVertexShader9 *vs3 = vertex_shader(
        "vs_3_0\ndef c10, 1, 0, 0, 0\ndcl_position v0\ndcl_position o0\ndcl_texcoord0 o1\ndcl_texcoord1 o2\n"
        "mov o0, v0\nmov o2, v0\nmova a0.x, c10.x\nmov o1, c0[a0.x]\n");
    IDirect3DPixelShader9 *ps3 = pixel_shader(
        "ps_3_0\ndef c0, 0, 0, 0.125, 1\ndefi i0, 4, 0, 1, 0\ndcl_texcoord0 v0\ndcl_texcoord1 v1\n"
        "mov r0, v0\nif_lt v1.x, c0.x\nrep i0\nadd r0.x, r0.x, c0.z\nendrep\nelse\nmov r0.xyz, c0.yyyy\nendif\nmov oC0, r0\n");
    begin(BLACK);
    IDirect3DDevice9_SetFVF(dev, FVF_3D);
    IDirect3DDevice9_SetVertexShader(dev, vs3);
    IDirect3DDevice9_SetPixelShader(dev, ps3);
    IDirect3DDevice9_SetVertexShaderConstantF(dev, 1, color, 1);
    IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, full, sizeof(full[0]));
    end();
    expect_at("shaders 3.0, branch taken", 16, 32, 0xffbf80bf, 2);
    expect_at("shaders 3.0, other branch", 48, 32, BLACK, 2);

    /* Two instances from a second stream, one for each half. */
    IDirect3DVertexBuffer9 *geometry, *instances;
    IDirect3DIndexBuffer9 *indices;
    void *data;
    static const float offsets[8] = {-0.5f, 0, 0, 1, 0.5f, 1, 0, 1};
    static const WORD order[6] = {0, 1, 2, 2, 1, 3};
    MUST(IDirect3DDevice9_CreateVertexBuffer(dev, sizeof(full), D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &geometry, NULL));
    MUST(IDirect3DVertexBuffer9_Lock(geometry, 0, 0, &data, 0)); memcpy(data, full, sizeof(full)); IDirect3DVertexBuffer9_Unlock(geometry);
    MUST(IDirect3DDevice9_CreateVertexBuffer(dev, sizeof(offsets), D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &instances, NULL));
    MUST(IDirect3DVertexBuffer9_Lock(instances, 0, 0, &data, 0)); memcpy(data, offsets, sizeof(offsets)); IDirect3DVertexBuffer9_Unlock(instances);
    MUST(IDirect3DDevice9_CreateIndexBuffer(dev, sizeof(order), D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_DEFAULT, &indices, NULL));
    MUST(IDirect3DIndexBuffer9_Lock(indices, 0, 0, &data, 0)); memcpy(data, order, sizeof(order)); IDirect3DIndexBuffer9_Unlock(indices);
    begin(BLACK);
    IDirect3DDevice9_SetVertexDeclaration(dev, decl);
    IDirect3DDevice9_SetVertexShader(dev, vertex_shader(
        "vs_3_0\ndef c10, 0.5, 1, 1, 1\ndcl_position v0\ndcl_texcoord1 v1\ndcl_position o0\ndcl_texcoord0 o1\n"
        "mul r0, v0, c10\nadd r0.x, r0.x, v1.x\nmov o0, r0\nmov o1, v1.zyzw\n"));
    IDirect3DDevice9_SetPixelShader(dev, pixel_shader("ps_3_0\ndcl_texcoord0 v0\nmov oC0, v0\n"));
    IDirect3DDevice9_SetStreamSource(dev, 0, geometry, 0, sizeof(full[0]));
    IDirect3DDevice9_SetStreamSource(dev, 1, instances, 0, 16);
    IDirect3DDevice9_SetStreamSourceFreq(dev, 0, D3DSTREAMSOURCE_INDEXEDDATA | 2);
    IDirect3DDevice9_SetStreamSourceFreq(dev, 1, D3DSTREAMSOURCE_INSTANCEDATA | 1);
    IDirect3DDevice9_SetIndices(dev, indices);
    IDirect3DDevice9_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, 0, 0, 4, 0, 2);
    IDirect3DDevice9_SetStreamSourceFreq(dev, 0, 1);
    IDirect3DDevice9_SetStreamSourceFreq(dev, 1, 1);
    end();
    expect_at("instance 0", 16, 32, BLACK, 0);
    expect_at("instance 1", 48, 32, GREEN, 0);

    /* A dynamic buffer written between draws has to keep what each draw saw. */
    IDirect3DVertexBuffer9 *dynamic;
    MUST(IDirect3DDevice9_CreateVertexBuffer(dev, 3 * 4 * sizeof(struct vertex), D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, 0, D3DPOOL_DEFAULT, &dynamic, NULL));
    begin(BLACK);
    IDirect3DDevice9_SetFVF(dev, FVF_2D);
    IDirect3DDevice9_SetStreamSource(dev, 0, dynamic, 0, sizeof(struct vertex));
    for (int i = 0; i < 4; i++)
    {
        float x = i * 16 - 0.5f;
        struct vertex q[4] = {{x, 0, 0, 1, 0xff000000 | (i + 1) * 0x30}, {x + 16, 0, 0, 1, 0xff000000 | (i + 1) * 0x30},
                              {x, SIZE, 0, 1, 0xff000000 | (i + 1) * 0x30}, {x + 16, SIZE, 0, 1, 0xff000000 | (i + 1) * 0x30}};
        MUST(IDirect3DVertexBuffer9_Lock(dynamic, 0, sizeof(q), &data, D3DLOCK_DISCARD));
        memcpy(data, q, sizeof(q));
        IDirect3DVertexBuffer9_Unlock(dynamic);
        IDirect3DDevice9_DrawPrimitive(dev, D3DPT_TRIANGLESTRIP, 0, 2);
    }
    end();
    for (int i = 0; i < 4; i++) expect_at("dynamic buffer", i * 16 + 8, 32, 0xff000000 | (i + 1) * 0x30, 0);
}

static void check_targets(void)
{
    IDirect3DTexture9 *tex, *second;
    IDirect3DSurface9 *surface, *surface2, *msaa;
    static const D3DFORMAT formats[] = {D3DFMT_A8R8G8B8, D3DFMT_A16B16G16R16F, D3DFMT_A32B32G32R32F, D3DFMT_X8R8G8B8};
    static const char *const names[] = {"target A8R8G8B8", "target A16B16G16R16F", "target A32B32G32R32F", "target X8R8G8B8"};
    for (int i = 0; i < 4; i++)
    {
        MUST(IDirect3DDevice9_CreateTexture(dev, SIZE, SIZE, 1, D3DUSAGE_RENDERTARGET, formats[i], D3DPOOL_DEFAULT, &tex, NULL));
        IDirect3DTexture9_GetSurfaceLevel(tex, 0, &surface);
        begin(BLACK);
        IDirect3DDevice9_SetRenderTarget(dev, 0, surface);
        IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, RED, 1, 0);
        quad_uv(0, 0, 32, 32, 0, 0x40408020, 0, 0, 1, 1);
        IDirect3DDevice9_SetRenderTarget(dev, 0, target);
        show(tex);
        end();
        expect_at(names[i], 16, 16, i == 3 ? 0xff408020 : 0x40408020, 1);
        expect_at(names[i], 48, 48, RED, 1);
        IDirect3DSurface9_Release(surface);
    }

    MUST(IDirect3DDevice9_CreateTexture(dev, SIZE, SIZE, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &second, NULL));
    IDirect3DTexture9_GetSurfaceLevel(second, 0, &surface2);
    begin(BLACK);
    IDirect3DDevice9_SetRenderTarget(dev, 1, surface2);
    IDirect3DDevice9_SetPixelShader(dev, pixel_shader("ps_2_0\ndef c0, 1, 0, 0, 1\ndef c1, 0, 1, 0, 1\nmov oC0, c0\nmov oC1, c1\n"));
    quad(WHITE, 0);
    IDirect3DDevice9_SetRenderTarget(dev, 1, NULL);
    end();
    expect("first of two targets", RED);
    begin(BLACK);
    show(second);
    end();
    expect("second of two targets", GREEN);

    /* Scaled copy, and the resolve of a multisampled target. */
    RECT half = {0, 0, 32, 64};
    begin(BLACK);
    IDirect3DDevice9_SetRenderTarget(dev, 0, surface2);
    quad_uv(0, 0, 32, SIZE, 0, BLUE, 0, 0, 1, 1);
    IDirect3DDevice9_SetRenderTarget(dev, 0, target);
    end();
    MUST(IDirect3DDevice9_StretchRect(dev, surface2, &half, target, NULL, D3DTEXF_POINT));
    expect_at("scaled StretchRect", 60, 32, BLUE, 0);

    if (SUCCEEDED(IDirect3D9_CheckDeviceMultiSampleType(d3d, 0, D3DDEVTYPE_HAL, D3DFMT_A8R8G8B8, TRUE, D3DMULTISAMPLE_4_SAMPLES, NULL)))
    {
        struct vertex edge[] = {{-1, -1, 0, 1, WHITE}, {63, -1, 0, 1, WHITE}, {-1, 63, 0, 1, WHITE}};
        MUST(IDirect3DDevice9_CreateRenderTarget(dev, SIZE, SIZE, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_4_SAMPLES, 0, FALSE, &msaa, NULL));
        begin(BLACK);
        IDirect3DDevice9_SetDepthStencilSurface(dev, NULL);
        IDirect3DDevice9_SetRenderTarget(dev, 0, msaa);
        IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, BLACK, 1, 0);
        rs(D3DRS_ZENABLE, FALSE);
        IDirect3DDevice9_SetFVF(dev, FVF_2D);
        IDirect3DDevice9_DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, edge, sizeof(edge[0]));
        end();
        MUST(IDirect3DDevice9_StretchRect(dev, msaa, NULL, target, NULL, D3DTEXF_NONE));
        IDirect3DDevice9_SetRenderTarget(dev, 0, target);
        expect_at("MSAA inside", 8, 8, WHITE, 0);
        int gray = 0;
        for (int x = 28; x < 36; x++) { DWORD p = read_from(target, x, 31) & 0xff; gray |= p > 0x10 && p < 0xf0; }
        checks++;
        if (!gray) { failures++; printf("  WRONG MSAA edge: no intermediate value\n"); }
    }
    else printf("  no 4x MSAA\n");

    /* Shadow map: a depth texture compares, so the shader gets 0 or 1. */
    IDirect3DTexture9 *shadow;
    if (SUCCEEDED(IDirect3DDevice9_CreateTexture(dev, SIZE, SIZE, 1, D3DUSAGE_DEPTHSTENCIL, D3DFMT_D24S8, D3DPOOL_DEFAULT, &shadow, NULL)))
    {
        IDirect3DTexture9_GetSurfaceLevel(shadow, 0, &surface);
        begin(BLACK);
        IDirect3DDevice9_SetDepthStencilSurface(dev, surface);
        IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_ZBUFFER, 0, 1.0f, 0);
        rs(D3DRS_ZENABLE, D3DZB_TRUE);
        rs(D3DRS_COLORWRITEENABLE, 0);
        quad_uv(0, 0, 32, SIZE, 0.25f, WHITE, 0, 0, 1, 1);
        IDirect3DDevice9_SetDepthStencilSurface(dev, depth);
        rs(D3DRS_ZENABLE, D3DZB_FALSE);
        rs(D3DRS_COLORWRITEENABLE, 0xf);
        use_texture(0, shadow);
        IDirect3DDevice9_SetPixelShader(dev, pixel_shader(
            "ps_2_0\ndef c0, 1, 1, 0, 0.5\ndcl t0.xy\ndcl_2d s0\nmov r0, c0.zzww\nmov r0.xy, t0\ntexldp r0, r0, s0\nmov oC0, r0\n"));
        /* The texldp divides by w = 0.5, so the coordinates are halved here. */
        quad_uv(0, 0, SIZE, SIZE, 0, WHITE, 0, 0, 0.5f, 0.5f);
        end();
        expect_at("shadow map, lit", 48, 32, WHITE, 2);
        /* Cards disagree about the alpha of a comparison. */
        checks++;
        if (read_from(target, 16, 32) & 0xffffff) { failures++; printf("  WRONG shadow map, in shadow: got %08lx\n", read_from(target, 16, 32)); }
        IDirect3DSurface9_Release(surface);
    }
    else printf("  no depth textures\n");

    IDirect3DQuery9 *query;
    DWORD pixels = 0;
    MUST(IDirect3DDevice9_CreateQuery(dev, D3DQUERYTYPE_OCCLUSION, &query));
    begin(BLACK);
    IDirect3DQuery9_Issue(query, D3DISSUE_BEGIN);
    quad_uv(0, 0, 16, 16, 0, WHITE, 0, 0, 1, 1);
    IDirect3DQuery9_Issue(query, D3DISSUE_END);
    end();
    HRESULT hr;
    DWORD start = GetTickCount();
    while ((hr = IDirect3DQuery9_GetData(query, &pixels, sizeof(pixels), D3DGETDATA_FLUSH)) == S_FALSE && GetTickCount() - start < 3000) Sleep(0);
    checks++;
    if (hr != S_OK || pixels != 256) { failures++; printf("  WRONG occlusion query: 0x%08lx, %lu pixels, expected 256\n", (unsigned long)hr, pixels); }
}

static double now_ms(void)
{
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return t.QuadPart * 1000.0 / f.QuadPart;
}

static double cpu_ms(void)
{
    FILETIME created, exited, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
    return ((((ULONGLONG)kernel.dwHighDateTime << 32) + kernel.dwLowDateTime) + (((ULONGLONG)user.dwHighDateTime << 32) + user.dwLowDateTime)) / 10000.0;
}

static int compare(const void *a, const void *b) { double d = *(const double *)a - *(const double *)b; return d < 0 ? -1 : d > 0; }

static void wait_gpu(IDirect3DQuery9 *query)
{
    while (IDirect3DQuery9_GetData(query, NULL, 0, D3DGETDATA_FLUSH) == S_FALSE) SwitchToThread();
}

/* A frame like those of the time: many small meshes, each with its constants, a texture, and now and then new blend state. */
static void measure_draws(int draws, int frames)
{
    enum { WARMUP = 30, TEXTURES = 16 };
    IDirect3DTexture9 *tex[TEXTURES];
    for (int i = 0; i < TEXTURES; i++) { DWORD c[4]; for (int j = 0; j < 4; j++) c[j] = 0xff000000 | (i * 16) << (8 * (j % 3)); tex[i] = texture(D3DFMT_A8R8G8B8, 2, 2, c, 8, 2); }
    IDirect3DVertexShader9 *vs = vertex_shader("vs_2_0\ndcl_position v0\ndcl_texcoord0 v1\nmul r0, v0, c0.zzww\nadd r0.xy, r0, c0\nmov oPos, r0\nmov oT0, v1\nmov oD0, c1\n");
    IDirect3DPixelShader9 *ps[2] = {
        pixel_shader("ps_2_0\ndcl t0.xy\ndcl v0\ndcl_2d s0\ntexld r0, t0, s0\nmul r0, r0, v0\nmov oC0, r0\n"),
        pixel_shader("ps_2_0\ndcl t0.xy\ndcl v0\ndcl_2d s0\ntexld r0, t0, s0\nadd r0, r0, v0\nmul r0, r0, c0\nmov oC0, r0\n")};
    struct vertex3d mesh[] = {{-1, 1, 0, 0, 0, -1, WHITE, 0, 0}, {1, 1, 0, 0, 0, -1, WHITE, 1, 0}, {-1, -1, 0, 0, 0, -1, WHITE, 0, 1}, {1, -1, 0, 0, 0, -1, WHITE, 1, 1}};
    static const WORD order[6] = {0, 1, 2, 2, 1, 3};
    IDirect3DVertexBuffer9 *vb;
    IDirect3DIndexBuffer9 *ib;
    void *data;
    MUST(IDirect3DDevice9_CreateVertexBuffer(dev, sizeof(mesh), D3DUSAGE_WRITEONLY, FVF_3D, D3DPOOL_MANAGED, &vb, NULL));
    MUST(IDirect3DVertexBuffer9_Lock(vb, 0, 0, &data, 0)); memcpy(data, mesh, sizeof(mesh)); IDirect3DVertexBuffer9_Unlock(vb);
    MUST(IDirect3DDevice9_CreateIndexBuffer(dev, sizeof(order), D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &ib, NULL));
    MUST(IDirect3DIndexBuffer9_Lock(ib, 0, 0, &data, 0)); memcpy(data, order, sizeof(order)); IDirect3DIndexBuffer9_Unlock(ib);
    IDirect3DQuery9 *done[2];
    for (int i = 0; i < 2; i++) MUST(IDirect3DDevice9_CreateQuery(dev, D3DQUERYTYPE_EVENT, &done[i]));

    double *times = calloc(frames, sizeof(double)), *submit = calloc(frames, sizeof(double));
    double cpu = 0, start = 0;
    for (int frame = -WARMUP; frame < frames; frame++)
    {
        if (frame == 0) { cpu = cpu_ms(); start = now_ms(); }
        double t0 = now_ms();
        begin(BLACK);
        IDirect3DDevice9_SetVertexShader(dev, vs);
        IDirect3DDevice9_SetFVF(dev, FVF_3D);
        IDirect3DDevice9_SetStreamSource(dev, 0, vb, 0, sizeof(mesh[0]));
        IDirect3DDevice9_SetIndices(dev, ib);
        for (int i = 0; i < draws; i++)
        {
            const float c[8] = {(i % 32) / 16.0f - 0.97f, (i / 32 % 32) / 16.0f - 0.97f, 0.03f, 1, 0.5f, (i % 7) / 7.0f, 1, 0.5f};
            IDirect3DDevice9_SetVertexShaderConstantF(dev, 0, c, 2);
            use_texture(0, tex[i % TEXTURES]);
            if (i % 8 == 0) IDirect3DDevice9_SetPixelShader(dev, ps[i / 8 % 2]);
            if (i % 8 == 0) IDirect3DDevice9_SetPixelShaderConstantF(dev, 0, c + 4, 1);
            if (i % 32 == 0) { rs(D3DRS_ALPHABLENDENABLE, i / 32 % 2); rs(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA); rs(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA); }
            IDirect3DDevice9_DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, 0, 0, 4, 0, 2);
        }
        end();
        IDirect3DQuery9_Issue(done[frame & 1], D3DISSUE_END);
        IDirect3DQuery9_GetData(done[frame & 1], NULL, 0, D3DGETDATA_FLUSH);
        double t1 = now_ms();
        /* One frame in the queue, like the engine's lowest latency setting. */
        if (frame > -WARMUP) wait_gpu(done[(frame + 1) & 1]);
        if (frame >= 0) { submit[frame] = t1 - t0; times[frame] = now_ms() - t0; }
    }
    wait_gpu(done[(frames - 1) & 1]);
    double wall = now_ms() - start, cpu_total = cpu_ms() - cpu;
    qsort(times, frames, sizeof(double), compare);
    qsort(submit, frames, sizeof(double), compare);
    printf("draws=%d frames=%d fps=%.1f frame_median_ms=%.3f frame_p99_ms=%.3f game_thread_us_per_draw=%.3f process_cpu_us_per_draw=%.3f\n",
           draws, frames, frames * 1000 / wall, times[frames / 2], times[frames * 99 / 100], submit[frames / 2] * 1000 / draws, cpu_total * 1000 / draws / frames);
}

/* The first draw with a new shader is where the driver compiles it, and where a game stutters. */
static void measure_shaders(int count)
{
    double *times = calloc(count, sizeof(double)), total = 0;
    IDirect3DQuery9 *done;
    MUST(IDirect3DDevice9_CreateQuery(dev, D3DQUERYTYPE_EVENT, &done));
    int seed = GetTickCount() & 0xffff, wrong = 0;
    for (int i = 0; i < count; i++)
    {
        char source[1024];
        int n = sprintf(source, "ps_2_0\ndef c1, 0.%05d, 0.%05d, 0.5, 1\ndcl t0.xy\ndcl v0\ndcl_2d s0\ntexld r0, t0, s0\nmov r1, v0\n", seed, i + 1);
        for (int j = 0; j < 12; j++) n += sprintf(source + n, "mad r1, r1, c1, %s\nmul r1.%c, r1, r0\n", i >> j & 1 ? "r0" : "v0", "xyzw"[(i + j) & 3]);
        /* Ends in a known color, so that a skipped draw is noticed. */
        sprintf(source + n, "mov_sat r1, r1\nmul r1, r1, c2\nadd r1, r1, c3\nmov oC0, r1\n");
        static const float zero_green[8] = {0, 0, 0, 0, 0, 1, 0, 1};
        double t0 = now_ms();
        begin(BLACK);
        IDirect3DDevice9_SetPixelShader(dev, pixel_shader(source));
        IDirect3DDevice9_SetPixelShaderConstantF(dev, 2, zero_green, 2);
        quad(WHITE, 0);
        end();
        IDirect3DQuery9_Issue(done, D3DISSUE_END);
        wait_gpu(done);
        times[i] = now_ms() - t0;
        total += times[i];
        if (read_from(target, SIZE / 2, SIZE / 2) != GREEN) wrong++;
    }
    qsort(times, count, sizeof(double), compare);
    printf("new_shaders=%d median_ms=%.2f p95_ms=%.2f max_ms=%.2f total_ms=%.0f first_frame_missing=%d\n",
           count, times[count / 2], times[count * 95 / 100], times[count - 1], total, wrong);
    failures += wrong;
}

static void measure_present(int frames)
{
    double *times = calloc(frames, sizeof(double)), *block = calloc(frames, sizeof(double)), last = now_ms();
    for (int i = 0; i < frames; i++)
    {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&msg);
        begin(BLACK);
        IDirect3DDevice9_SetRenderTarget(dev, 0, backbuffer);
        IDirect3DDevice9_Clear(dev, 0, NULL, D3DCLEAR_TARGET, i & 1 ? 0xff202020 : 0xff404040, 1, 0);
        end();
        double t0 = now_ms();
        MUST(IDirect3DDevice9_Present(dev, NULL, NULL, NULL, NULL));
        double t1 = now_ms();
        block[i] = t1 - t0;
        times[i] = t1 - last;
        last = t1;
    }
    qsort(times, frames, sizeof(double), compare);
    qsort(block, frames, sizeof(double), compare);
    printf("present frames=%d interval_median_ms=%.2f interval_p99_ms=%.2f blocked_median_ms=%.2f\n",
           frames, times[frames / 2], times[frames * 99 / 100], block[frames / 2]);
}

int main(int argc, char **argv)
{
    const char *mode = argc > 1 ? argv[1] : "check";
    setvbuf(stdout, NULL, _IONBF, 0);
    WNDCLASSA wc = {.lpfnWndProc = DefWindowProcA, .hInstance = GetModuleHandleA(NULL), .lpszClassName = "BonfireD3D9Probe"};
    RegisterClassA(&wc);
    HWND hwnd = CreateWindowA(wc.lpszClassName, "Bonfire D3D9 probe", WS_POPUP | WS_VISIBLE, 80, 80, 320, 240, NULL, NULL, wc.hInstance, NULL);

    if (!(d3d = Direct3DCreate9(D3D_SDK_VERSION))) { printf("FAILED Direct3DCreate9\n"); return 1; }
    D3DADAPTER_IDENTIFIER9 adapter;
    char module[MAX_PATH];
    IDirect3D9_GetAdapterIdentifier(d3d, 0, 0, &adapter);
    GetModuleFileNameA(GetModuleHandleA("d3d9.dll"), module, sizeof(module));
    printf("%d-bit, %s, driver %s, %s\n", (int)sizeof(void *) * 8, adapter.Description, adapter.Driver, module);

    D3DPRESENT_PARAMETERS pp = {.BackBufferWidth = 320, .BackBufferHeight = 240, .BackBufferFormat = D3DFMT_X8R8G8B8, .BackBufferCount = 1,
                                .SwapEffect = D3DSWAPEFFECT_DISCARD, .hDeviceWindow = hwnd, .Windowed = TRUE, .PresentationInterval = D3DPRESENT_INTERVAL_ONE};
    /* Without FPU_PRESERVE, Direct3D 9 leaves a 32-bit program with 24-bit floats, too short for the clock. */
    MUST(IDirect3D9_CreateDevice(d3d, 0, D3DDEVTYPE_HAL, hwnd, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &dev));
    MUST(IDirect3DDevice9_CreateRenderTarget(dev, SIZE, SIZE, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &target, NULL));
    MUST(IDirect3DDevice9_CreateDepthStencilSurface(dev, SIZE, SIZE, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE, &depth, NULL));
    MUST(IDirect3DDevice9_CreateOffscreenPlainSurface(dev, SIZE, SIZE, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &readback, NULL));
    MUST(IDirect3DDevice9_GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &backbuffer));
    IDirect3DDevice9_SetRenderTarget(dev, 0, target);
    IDirect3DDevice9_SetDepthStencilSurface(dev, depth);
    rs(D3DRS_LIGHTING, FALSE);
    rs(D3DRS_CULLMODE, D3DCULL_NONE);
    rs(D3DRS_ZENABLE, D3DZB_FALSE);
    MUST(IDirect3DDevice9_CreateStateBlock(dev, D3DSBT_ALL, &defaults));

    if (!strcmp(mode, "draws")) measure_draws(argc > 2 ? atoi(argv[2]) : 2000, argc > 3 ? atoi(argv[3]) : 300);
    else if (!strcmp(mode, "shaders")) measure_shaders(argc > 2 ? atoi(argv[2]) : 100);
    else if (!strcmp(mode, "present")) measure_present(argc > 2 ? atoi(argv[2]) : 300);
    else
    {
        check_fixed_function();
        check_textures();
        check_shaders();
        check_targets();
        printf("%s: %d of %d checks right\n", failures ? "FAILED" : "OK", checks - failures, checks);
    }
    return failures != 0;
}
