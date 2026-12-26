// Starts OpenGL through DirectDraw many times in one 32-bit process. Each start makes thousands of calls from
// 32-bit to 64-bit code, which is where Rosetta used to crash one run in seven. Run it 20 times or more.
#include <windows.h>
#include <ddraw.h>
#include <stdio.h>

int main(void)
{
    static const GUID iid = { 0x15e65ec0, 0x3b9c, 0x11d2, { 0xb9, 0x2f, 0x00, 0x60, 0x97, 0x97, 0xea, 0x5b } };
    int i;

    for (i = 0; i < 10; i++)
    {
        IDirectDraw7 *ddraw = NULL;
        HRESULT hr = DirectDrawCreateEx(NULL, (void **)&ddraw, &iid, NULL);
        if (FAILED(hr)) { printf("FAILED %#lx\n", hr); return 1; }
        IDirectDraw7_Release(ddraw);
    }
    printf("OK\n");
    return 0;
}
