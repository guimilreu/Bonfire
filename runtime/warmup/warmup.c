/* What a game would wait for at its start, done before it.

   DXMT and winemac.drv keep the compiled shaders of each program in a folder named after its executable, so Bonfire runs
   a copy of this one with the name of the game. Creating the device makes DXMT build the pipelines in the file at
   DXMT_PIPELINE_CACHE_PATH, on threads of its own; it says so in its log when it is done, and Bonfire ends this program.

   With "engine" as argument it only loads each translator once and leaves, which makes Rosetta translate them. */
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <d3d11.h>
#include <string.h>

int main(int argc, char **argv)
{
    ID3D11Device *device;
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &device, NULL, NULL);
    if (argc > 1 && !strcmp(argv[1], "engine"))
    {
        IDirect3D9 *d3d9 = Direct3DCreate9(D3D_SDK_VERSION);
        if (d3d9) IDirect3D9_Release(d3d9);
        return FAILED(hr);
    }
    if (FAILED(hr)) return 1;
    Sleep(INFINITE);
    return 0;
}
