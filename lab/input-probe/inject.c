// Sends mouse and keyboard events to one process, and prints when each one was sent.
// They go only to that process: the real cursor and the other apps do not see them.
// Usage: inject PID mouse|key COUNT HERTZ
#include <ApplicationServices/ApplicationServices.h>
#include <mach/mach_time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc < 5 || !CGPreflightPostEventAccess()) { fprintf(stderr, "no permission to send events\n"); return 1; }
    pid_t pid = atoi(argv[1]);
    int mouse = !strcmp(argv[2], "mouse"), count = atoi(argv[3]), x = 0;
    mach_timebase_info_data_t base;
    mach_timebase_info(&base);
    uint64_t period = 1000000000ull / atoi(argv[4]) * base.denom / base.numer, next = mach_absolute_time();
    // Its own thread policy, or the injector itself would be late.
    thread_time_constraint_policy_data_t policy = { (uint32_t)period, (uint32_t)(period / 4), (uint32_t)(period / 2), 1 };
    thread_policy_set(mach_thread_self(), THREAD_TIME_CONSTRAINT_POLICY, (thread_policy_t)&policy, THREAD_TIME_CONSTRAINT_POLICY_COUNT);

    for (int i = 0; i < count; i++)
    {
        CGEventRef event;
        int step = 1 + i % 3;
        next += period;
        mach_wait_until(next);
        if (mouse)
        {
            x = (x + step) % 300;
            event = CGEventCreateMouseEvent(NULL, kCGEventMouseMoved, CGPointMake(105 + x, 150), kCGMouseButtonLeft);
            CGEventSetIntegerValueField(event, kCGMouseEventDeltaX, step);
        }
        else event = CGEventCreateKeyboardEvent(NULL, 0, i % 2 == 0);
        CGEventSetTimestamp(event, clock_gettime_nsec_np(CLOCK_UPTIME_RAW));
        uint64_t sent = mach_continuous_time() * base.numer / base.denom / 100;
        CGEventPostToPid(pid, event);
        CFRelease(event);
        printf("%c %d %llu\n", mouse ? 'M' : i % 2 ? 'k' : 'K', mouse ? x + 5 : 'A', sent);
    }
    return 0;
}
