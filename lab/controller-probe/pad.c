// A virtual controller inside SDL, to test the way to the game with no device connected.
// Load it into Wine with DYLD_INSERT_LIBRARIES: it plugs the pad into the process that runs winebus.
// It presses A and the right trigger for 20 ms ten times per second, then unplugs and plugs the pad again, and writes
// every press and every rumble request to the file in PAD_LOG.
#include <SDL3/SDL.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void *sdl;
static FILE *out;

static void note(const char *what, int a, int b)
{
    mach_timebase_info_data_t base;
    mach_timebase_info(&base);
    fprintf(out, "%s %d %d %llu\n", what, a, b, mach_continuous_time() * base.numer / base.denom / 100);
    fflush(out);
}

static bool rumble(void *data, Uint16 low, Uint16 high)
{
    note("rumble", low, high);
    return true;
}

#define CALL(name) ((typeof(name) *)dlsym(sdl, #name))

static void *run(void *unused)
{
    SDL_VirtualJoystickDesc desc;

    while (!CALL(SDL_WasInit)(SDL_INIT_GAMEPAD)) usleep(10000);
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.vendor_id = atoi(getenv("PAD_VENDOR") ?: "1118");    // Microsoft
    desc.product_id = atoi(getenv("PAD_PRODUCT") ?: "2835");  // Xbox Series over Bluetooth
    desc.name = "virtual pad";
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.Rumble = rumble;
    for (;;)
    {
        SDL_JoystickID id = CALL(SDL_AttachVirtualJoystick)(&desc);
        SDL_Joystick *pad = CALL(SDL_OpenJoystick)(id);
        note("plugged", id != 0, pad != NULL);
        CALL(SDL_SetJoystickVirtualAxis)(pad, SDL_GAMEPAD_AXIS_LEFTX, 16000);
        CALL(SDL_SetJoystickVirtualAxis)(pad, SDL_GAMEPAD_AXIS_LEFTY, -16000);
        CALL(SDL_SetJoystickVirtualAxis)(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
        for (int i = 0; i < 100; i++)
        {
            CALL(SDL_SetJoystickVirtualAxis)(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 32767);
            CALL(SDL_SetJoystickVirtualButton)(pad, SDL_GAMEPAD_BUTTON_SOUTH, true);
            note("press", i, 0);
            usleep(20000);
            CALL(SDL_SetJoystickVirtualAxis)(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
            CALL(SDL_SetJoystickVirtualButton)(pad, SDL_GAMEPAD_BUTTON_SOUTH, false);
            usleep(70000 + rand() % 10000);
        }
        CALL(SDL_CloseJoystick)(pad);
        CALL(SDL_DetachVirtualJoystick)(id);
        note("unplugged", 0, 0);
        sleep(2);
    }
    return NULL;
}

static void image_added(const struct mach_header *header, intptr_t slide)
{
    pthread_t thread;
    Dl_info info;

    if (sdl || !dladdr(header, &info) || !strstr(info.dli_fname, "libSDL3")) return;
    sdl = dlopen(info.dli_fname, RTLD_LAZY | RTLD_NOLOAD);
    pthread_create(&thread, NULL, run, NULL);
}

__attribute__((constructor)) static void start(void)
{
    if (!getenv("PAD_LOG") || !(out = fopen(getenv("PAD_LOG"), "a"))) return;
    _dyld_register_func_for_add_image(image_added);
}
