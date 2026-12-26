// Measures how late short waits end, which is what paces the frames and the input threads of a game.
// Usage: probe.exe [milliseconds per test]
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 2
#endif

static LARGE_INTEGER frequency;
static HANDLE event, timer, precise;
static int failures;

static double now_us(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart * 1e6 / frequency.QuadPart;
}

static int compare(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void by_sleep(double us) { Sleep((DWORD)(us / 1000)); }
static void by_event(double us) { WaitForSingleObject(event, (DWORD)(us / 1000)); }

static void by_handle(HANDLE handle, double us)
{
    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)(us * 10);
    SetWaitableTimer(handle, &due, 0, NULL, NULL, FALSE);
    WaitForSingleObject(handle, INFINITE);
}

static void by_timer(double us) { by_handle(timer, us); }
static void by_precise(double us) { by_handle(precise, us); }

static void measure(const char *name, void (*wait)(double), double us, double budget_us)
{
    enum { MAX = 4096 };
    static double late[MAX];
    int count = 0;
    double begin = now_us();

    while (count < MAX && now_us() - begin < budget_us)
    {
        double t = now_us();
        wait(us);
        late[count++] = now_us() - t - us;
    }
    qsort(late, count, sizeof(*late), compare);
    // Windows never ends a wait early by more than its clock interval, and a game that polls would spin.
    if (late[0] < -us / 2) { failures++; printf("FAILED: %s ends early\n", name); }
    printf("%-26s %6.1f ms  late: median %7.1f  p95 %7.1f  p99 %7.1f  max %8.1f us  (%d)\n", name, us / 1000,
           late[count / 2], late[count * 95 / 100], late[count * 99 / 100], late[count - 1], count);
}

int main(int argc, char **argv)
{
    static const double periods[] = { 1000, 2000, 5000, 16000 };
    double budget = (argc > 1 ? atoi(argv[1]) : 500) * 1000.0;
    int i;

    QueryPerformanceFrequency(&frequency);
    timeBeginPeriod(1);
    event = CreateEventA(NULL, FALSE, FALSE, NULL);
    timer = CreateWaitableTimerA(NULL, FALSE, NULL);
    precise = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);

    for (i = 0; i < 4; i++)
    {
        measure("Sleep", by_sleep, periods[i], budget);
        measure("WaitForSingleObject", by_event, periods[i], budget);
        measure("waitable timer", by_timer, periods[i], budget);
        if (precise) measure("high resolution timer", by_precise, periods[i], budget);
    }
    if (precise) measure("high resolution timer", by_precise, 500, budget);
    return failures != 0;
}
