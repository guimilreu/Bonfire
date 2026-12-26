// D3D12 feature tests. Each one draws or computes something, reads it back and compares it with the expected values.
//   tests.exe              runs all of them, each in its own process, so that a crash costs one test and not the run
//   tests.exe NAME...      runs only these, in this process
//   tests.exe -caps        prints what the device answers to CheckFeatureSupport
//   tests.exe -bench [pipelines | clock | pacing LOAD [LOG]]   measures, see bench.inc
#include "harness.h"

struct Test { const char *name; void (*run)(Gpu &); bool gap; };
static std::vector<Test> &all() { static std::vector<Test> list; return list; }
struct Register { Register(const char *name, void (*run)(Gpu &), bool gap) { all().push_back({name, run, gap}); } };
#define TEST(name) static void name(Gpu &gpu); static Register register_##name(#name, name, false); static void name(Gpu &gpu)
// Something the engine is known not to do. It is expected to fail, and it is counted apart so that it stays visible.
#define GAP(name) static void name(Gpu &gpu); static Register register_##name(#name, name, true); static void name(Gpu &gpu)

static float as_float(UINT bits) { float value; memcpy(&value, &bits, 4); return value; }
static UINT as_uint(float value) { UINT bits; memcpy(&bits, &value, 4); return bits; }

#include "shaders.inc"
#include "graphics.inc"
#include "api.inc"
#include "bench.inc"

static int run_one(const Test &test)
{
    try {
        Gpu gpu;
        test.run(gpu);
        printf("PASS %s\n", test.name);
        fflush(stdout);
        return 0;
    } catch (const Failure &failure) {
        printf("FAIL %s: %s\n", test.name, failure.text.c_str());
        fflush(stdout);
        return 1;
    }
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "-caps")) { Gpu gpu; print_caps(gpu); return 0; }
    if (argc > 1 && !strcmp(argv[1], "-bench")) { int code = bench(argc, argv); fflush(stdout); TerminateProcess(GetCurrentProcess(), code); }
    if (argc > 1) {
        int failed = 0;
        for (int i = 1; i < argc; i++)
            for (const Test &test : all())
                if (!strcmp(test.name, argv[i])) failed += run_one(test);
        fflush(stdout);
        // Leaving through ExitProcess would wait for driver threads that a failed test can leave busy.
        TerminateProcess(GetCurrentProcess(), failed ? 1 : 0);
    }
    int passed = 0, expected = 0, gaps = 0;
    for (const Test &test : all()) {
        char path[MAX_PATH], command[MAX_PATH + 64];
        GetModuleFileNameA(nullptr, path, sizeof(path));
        snprintf(command, sizeof(command), "\"%s\" %s", path, test.name);
        STARTUPINFOA startup = {sizeof(startup)};
        PROCESS_INFORMATION process = {};
        DWORD code = 99;
        fflush(stdout);
        if (CreateProcessA(nullptr, command, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &process)) {
            if (WaitForSingleObject(process.hProcess, 60000) == WAIT_TIMEOUT) {
                TerminateProcess(process.hProcess, 98);
                WaitForSingleObject(process.hProcess, 5000);
            }
            GetExitCodeProcess(process.hProcess, &code);
        }
        if (test.gap) {
            if (code) gaps++;
            printf("     %s is a known gap%s\n", test.name, code ? "" : " that is now closed: make it a TEST");
            continue;
        }
        expected++;
        if (code > 1) printf("FAIL %s: %s (exit code %lu)\n", test.name, code == 98 ? "no answer in 60 s" : "crashed", code);
        passed += code == 0;
    }
    printf("%d of %d passed, %d known gaps\n", passed, expected, gaps);
    return passed == expected ? 0 : 1;
}
