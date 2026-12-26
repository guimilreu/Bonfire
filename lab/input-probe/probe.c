// Receives mouse and raw mouse and keyboard input in a small window and writes down when each one arrives.
// Usage: probe.exe wait|frame SECONDS [focus]
//   wait   sleeps in GetMessage, as launchers and some games do
//   focus  takes the keyboard focus: macOS gives keys to no other window
//   frame  empties the queue once per frame of 8.3 ms, as most games do
// Lines: kind value time_in_100ns. measure.py compares them with the ones that inject.c sent.
#include <windows.h>
#include <windowsx.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX = 200000 };
static struct { char kind; int value; LONGLONG time; } events[MAX];
static int count;

static LONGLONG now(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

static void note(char kind, int value)
{
    if (count == MAX) return;
    events[count].kind = kind;
    events[count].value = value;
    events[count++].time = now();
}

static LRESULT CALLBACK handle(HWND window, UINT message, WPARAM w, LPARAM l)
{
    switch (message)
    {
    case WM_MOUSEMOVE: note('M', GET_X_LPARAM(l)); return 0;
    case WM_INPUT:
    {
        RAWINPUT raw;
        UINT size = sizeof(raw);
        GetRawInputData((HRAWINPUT)l, RID_INPUT, &raw, &size, sizeof(raw.header));
        if (raw.header.dwType == RIM_TYPEMOUSE && (raw.data.mouse.lLastX || raw.data.mouse.lLastY))
            note('R', raw.data.mouse.lLastX);
        if (raw.header.dwType == RIM_TYPEKEYBOARD && !(raw.data.keyboard.Flags & RI_KEY_BREAK)) note('K', raw.data.keyboard.VKey);
        break;
    }
    }
    return DefWindowProcA(window, message, w, l);
}

int main(int argc, char **argv)
{
    int by_frame = argc > 1 && !strcmp(argv[1], "frame"), i;
    LONGLONG end = now() + (argc > 2 ? atoi(argv[2]) : 5) * 10000000ll;
    WNDCLASSA class = { 0, handle, 0, 0, GetModuleHandleA(NULL), NULL, NULL, NULL, NULL, "input-probe" };
    RAWINPUTDEVICE devices[2] = { { 1, 2, RIDEV_INPUTSINK }, { 1, 6, RIDEV_INPUTSINK } };
    HANDLE frame = CreateWaitableTimerExW(NULL, NULL, 2 /* high resolution */, TIMER_ALL_ACCESS);
    HWND window;
    MSG message;

    RegisterClassA(&class);
    window = CreateWindowExA(argc > 3 ? WS_EX_TOPMOST : WS_EX_NOACTIVATE, "input-probe", "input-probe", WS_POPUP, 100, 100, 320, 120,
                             NULL, NULL, class.hInstance, NULL);
    // The capture and the raw input of a background window work without the focus, which stays where the user has it.
    ShowWindow(window, argc > 3 ? SW_SHOW : SW_SHOWNOACTIVATE);
    if (argc > 3) SetForegroundWindow(window);
    SetCapture(window);
    devices[0].hwndTarget = devices[1].hwndTarget = window;
    RegisterRawInputDevices(devices, 2, sizeof(*devices));
    SetTimer(window, 1, 100, NULL);
    puts("ready");
    fflush(stdout);
    while (now() < end)
    {
        if (by_frame)
        {
            LARGE_INTEGER due;
            due.QuadPart = -83333;
            SetWaitableTimer(frame, &due, 0, NULL, NULL, FALSE);
            WaitForSingleObject(frame, INFINITE);
            while (PeekMessageA(&message, NULL, 0, 0, PM_REMOVE)) DispatchMessageA(&message);
        }
        else
        {
            GetMessageA(&message, NULL, 0, 0);
            DispatchMessageA(&message);
        }
    }
    for (i = 0; i < count; i++) printf("%c %d %lld\n", events[i].kind, events[i].value, events[i].time);
    return 0;
}
