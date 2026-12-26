// Shows the controllers that a game sees, and when each button press arrives.
// Usage: probe.exe [SECONDS]
#include <windows.h>
#include <xinput.h>
#include <mmsystem.h>
#include <stdio.h>
#include <stdlib.h>

static LONGLONG now(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}

int main(int argc, char **argv)
{
    LONGLONG end = now() + (argc > 1 ? atoi(argv[1]) : 10) * 10000000ll;
    int connected = 0, rumbled = 0, pressed = 0, slot = 0;
    XINPUT_STATE state;

    setvbuf(stdout, NULL, _IONBF, 0);
    timeBeginPeriod(1);
    while (now() < end)
    {
        if (!connected)
        {
            for (slot = 0; slot < 4 && XInputGetState(slot, &state); slot++) {}
            if (slot == 4) { Sleep(50); continue; }
            connected = 1;
            printf("connected %d\n", slot);
        }
        if (XInputGetState(slot, &state)) { connected = 0; printf("disconnected\n"); continue; }
        if (!rumbled)
        {
            XINPUT_VIBRATION on = { 0x8000, 0x4000 };
            XINPUT_CAPABILITIES caps = { 0 };
            JOYINFOEX joy = { sizeof(joy), JOY_RETURNALL };
            JOYCAPSA name = { 0 };
            DWORD legacy;

            Sleep(200);
            XInputGetState(slot, &state);
            printf("stick %d %d\n", state.Gamepad.sThumbLX, state.Gamepad.sThumbLY);
            printf("capabilities type %d subtype %d buttons %#x\n", caps.Type, caps.SubType,
                   XInputGetCapabilities(slot, 0, &caps) ? 0 : caps.Gamepad.wButtons);
            printf("rumble %lu\n", XInputSetState(slot, &on));
            legacy = joyGetPosEx(0, &joy);
            joyGetDevCapsA(0, &name, sizeof(name));
            printf("winmm %lu buttons %u axes %u\n", legacy, name.wNumButtons, name.wNumAxes);
            rumbled = 1;
        }
        if (!pressed && (state.Gamepad.wButtons & XINPUT_GAMEPAD_A)) printf("press %lld trigger %d\n", now(), state.Gamepad.bRightTrigger);
        pressed = state.Gamepad.wButtons & XINPUT_GAMEPAD_A;
        // Spins, so that the time that it prints does not include a wait of its own.
        SwitchToThread();
    }
    return 0;
}
