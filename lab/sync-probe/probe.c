// Measures how long the synchronization objects of Windows take, and checks that they behave as documented.
// Usage: probe.exe [milliseconds per test]
#include <windows.h>
#include <process.h>
#include <stdio.h>
#include <stdlib.h>

static LARGE_INTEGER frequency;
static volatile LONG running;
static int failures;

static double now_us(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart * 1e6 / frequency.QuadPart;
}

static void check(int ok, const char *what)
{
    if (ok) return;
    failures++;
    printf("FAILED: %s\n", what);
}

static int compare(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static HANDLE start(unsigned (__stdcall *function)(void *), void *argument)
{
    return (HANDLE)_beginthreadex(NULL, 0, function, argument, 0, NULL);
}

static void join(HANDLE thread)
{
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
}

// Two threads that wake each other in turns, as a game thread and its render thread do.
struct pair { HANDLE ping, pong, quit; int many; };

static DWORD wait_pair(struct pair *p, HANDLE handle)
{
    HANDLE both[2] = { p->quit, handle };
    return p->many ? WaitForMultipleObjects(2, both, FALSE, INFINITE) : WaitForSingleObject(handle, INFINITE);
}

static unsigned __stdcall answer(void *argument)
{
    struct pair *p = argument;
    while (wait_pair(p, p->ping) == (DWORD)(p->many ? WAIT_OBJECT_0 + 1 : WAIT_OBJECT_0) && running) SetEvent(p->pong);
    return 0;
}

static void round_trip(const char *name, int many, DWORD ms)
{
    enum { MAX = 1 << 20 };
    double *samples = malloc(MAX * sizeof(double));
    struct pair p = { CreateEventA(0, 0, 0, 0), CreateEventA(0, 0, 0, 0), CreateEventA(0, 1, 0, 0), many };
    int count = 0;
    HANDLE thread;
    double begin = now_us();

    running = 1;
    thread = start(answer, &p);
    while (count < MAX && now_us() - begin < ms * 1000.0)
    {
        double t = now_us();
        SetEvent(p.ping);
        wait_pair(&p, p.pong);
        samples[count++] = now_us() - t;
    }
    running = 0;
    SetEvent(p.quit);
    SetEvent(p.ping);
    join(thread);
    qsort(samples, count, sizeof(double), compare);
    printf("%-34s %9d/s   median %8.2f us   p99 %8.2f us\n", name, (int)(count * 1000.0 / ms),
           samples[count / 2], samples[(int)(count * 0.99)]);
    free(samples);
    CloseHandle(p.ping); CloseHandle(p.pong); CloseHandle(p.quit);
}

// Several threads after the same lock, or handing work through a semaphore.
struct shared { HANDLE lock; HANDLE items; volatile LONG value; volatile LONG taken; };

static unsigned __stdcall contend(void *argument)
{
    struct shared *s = argument;
    while (running)
    {
        LONG value;
        WaitForSingleObject(s->lock, INFINITE);
        value = s->value;
        YieldProcessor();
        s->value = value + 1;   // loses updates if two threads are inside
        InterlockedIncrement(&s->taken);
        ReleaseMutex(s->lock);
    }
    return 0;
}

static unsigned __stdcall consume(void *argument)
{
    struct shared *s = argument;
    while (WaitForSingleObject(s->items, 2000) == WAIT_OBJECT_0)
    {
        if (!running && InterlockedDecrement(&s->value) < 0) break;
        if (running) InterlockedDecrement(&s->value);
        InterlockedIncrement(&s->taken);
    }
    return 0;
}

static void contention(int threads, DWORD ms)
{
    struct shared s = { CreateMutexA(0, 0, 0) };
    HANDLE handles[16];
    int i;
    running = 1;
    for (i = 0; i < threads; i++) handles[i] = start(contend, &s);
    Sleep(ms);
    running = 0;
    for (i = 0; i < threads; i++) join(handles[i]);
    printf("%-34s %9d/s\n", "mutex, 4 threads", (int)(s.taken * 1000.0 / ms));
    check(s.value == s.taken, "only one thread at a time inside the mutex");
    CloseHandle(s.lock);
}

static void semaphore(int threads, DWORD ms)
{
    struct shared s = { 0 };
    HANDLE handles[16];
    LONG made = 0;
    double begin;
    int i;
    s.items = CreateSemaphoreA(0, 0, 0x7fffffff, 0);
    running = 1;
    for (i = 0; i < threads; i++) handles[i] = start(consume, &s);
    for (begin = now_us(); now_us() - begin < ms * 1000.0; made += 4)
    {
        InterlockedExchangeAdd(&s.value, 4);
        ReleaseSemaphore(s.items, 4, NULL);
        while (s.value > 64) YieldProcessor();
    }
    while (s.taken < made && now_us() - begin < ms * 1000.0 + 5e6) Sleep(1);
    check(s.taken == made, "every released item taken exactly once");
    running = 0;
    s.value = 0;
    ReleaseSemaphore(s.items, threads, NULL);
    for (i = 0; i < threads; i++) join(handles[i]);
    printf("%-34s %9d/s\n", "semaphore, 4 consumers", (int)(made * 1000.0 / ms));
    CloseHandle(s.items);
}

static volatile LONG apcs;
static void CALLBACK on_apc(ULONG_PTR value) { apcs += (LONG)value; }

static unsigned __stdcall alertable(void *argument)
{
    HANDLE never = argument;
    return WaitForSingleObjectEx(never, 5000, TRUE);
}

static unsigned __stdcall abandon(void *argument)
{
    WaitForSingleObject(argument, INFINITE);
    return 0;
}

static unsigned __stdcall set_both(void *argument)
{
    HANDLE *handles = argument;
    Sleep(20); SetEvent(handles[0]);
    Sleep(20); ReleaseSemaphore(handles[1], 1, NULL);
    return 0;
}

static void behaviour(void)
{
    HANDLE automatic = CreateEventA(0, 0, 1, 0), manual = CreateEventA(0, 1, 1, 0), never = CreateEventA(0, 1, 0, 0);
    HANDLE mutex = CreateMutexA(0, 0, 0), sem = CreateSemaphoreA(0, 0, 1, 0), thread, both[2], timer;
    LARGE_INTEGER due;
    DWORD code;
    double t;
    int i;

    check(WaitForSingleObject(automatic, 0) == WAIT_OBJECT_0, "automatic event starts signaled");
    check(WaitForSingleObject(automatic, 0) == WAIT_TIMEOUT, "automatic event resets itself");
    check(WaitForSingleObject(manual, 0) == WAIT_OBJECT_0 && WaitForSingleObject(manual, 0) == WAIT_OBJECT_0, "manual event stays signaled");
    check(!ReleaseSemaphore(sem, 2, NULL) && GetLastError() == ERROR_TOO_MANY_POSTS, "semaphore respects its limit");
    check(!ReleaseMutex(mutex) && GetLastError() == ERROR_NOT_OWNER, "only the owner releases a mutex");

    t = now_us();
    check(WaitForSingleObject(never, 100) == WAIT_TIMEOUT, "wait times out");
    t = now_us() - t;
    check(t >= 99000 && t < 400000, "timeout takes about the requested time");

    join(start(abandon, mutex));
    check(WaitForSingleObject(mutex, 1000) == WAIT_ABANDONED, "mutex of a finished thread is abandoned");
    ReleaseMutex(mutex);

    thread = start(alertable, never);
    Sleep(50);
    QueueUserAPC(on_apc, thread, 7);
    WaitForSingleObject(thread, 5000);
    GetExitCodeThread(thread, &code);
    check(code == WAIT_IO_COMPLETION && apcs == 7, "an APC interrupts an alertable wait");
    CloseHandle(thread);

    both[0] = automatic; both[1] = sem;
    thread = start(set_both, both);
    check(WaitForMultipleObjects(2, both, TRUE, 3000) == WAIT_OBJECT_0, "waiting for all objects");
    check(WaitForSingleObject(automatic, 0) == WAIT_TIMEOUT && WaitForSingleObject(sem, 0) == WAIT_TIMEOUT, "waiting for all takes all");
    join(thread);

    timer = CreateWaitableTimerA(0, 0, 0);
    due.QuadPart = -500000;
    SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE);
    check(WaitForSingleObject(timer, 3000) == WAIT_OBJECT_0, "waitable timer fires");

    // Many threads that come and go: each one gives back what it opened.
    for (i = 0; i < 2000; i++)
    {
        thread = start(abandon, manual);
        if (!thread) { check(0, "creating many threads"); break; }
        join(thread);
    }
    CloseHandle(automatic); CloseHandle(manual); CloseHandle(never); CloseHandle(mutex); CloseHandle(sem); CloseHandle(timer);
}

int main(int argc, char **argv)
{
    DWORD ms = argc > 1 ? atoi(argv[1]) : 2000;
    QueryPerformanceFrequency(&frequency);
    round_trip("event, two threads", 0, ms);
    round_trip("event, waiting for one of two", 1, ms);
    contention(4, ms);
    semaphore(4, ms);
    behaviour();
    printf(failures ? "%d FAILED\n" : "OK\n", failures);
    return failures != 0;
}
