// The part of the NGX interface that a game with DLSS uses, declared from NVIDIA's public documentation (DLSS
// Programming Guide). Nothing here comes from NVIDIA's files, and the probe does not need them.
#pragma once
#include <d3d11.h>
#include <d3d12.h>

enum { NGX_OK = 1 };
enum { NGX_FEATURE_DLSS = 1 };
enum { NGX_HDR = 1, NGX_MV_LOW_RES = 2, NGX_MV_JITTERED = 4, NGX_DEPTH_INVERTED = 8, NGX_AUTO_EXPOSURE = 64 };

// Visual C++, which games are built with, puts overloads in the vtable in the reverse order of their declaration.
struct NgxParameters {
    virtual void Set(const char *, void *) = 0;
    virtual void Set(const char *, ID3D12Resource *) = 0;
    virtual void Set(const char *, ID3D11Resource *) = 0;
    virtual void Set(const char *, int) = 0;
    virtual void Set(const char *, unsigned) = 0;
    virtual void Set(const char *, double) = 0;
    virtual void Set(const char *, float) = 0;
    virtual void Set(const char *, unsigned long long) = 0;
    virtual unsigned Get(const char *, void **) const = 0;
    virtual unsigned Get(const char *, ID3D12Resource **) const = 0;
    virtual unsigned Get(const char *, ID3D11Resource **) const = 0;
    virtual unsigned Get(const char *, int *) const = 0;
    virtual unsigned Get(const char *, unsigned *) const = 0;
    virtual unsigned Get(const char *, double *) const = 0;
    virtual unsigned Get(const char *, float *) const = 0;
    virtual unsigned Get(const char *, unsigned long long *) const = 0;
    virtual void Reset() = 0;
};

struct NgxHandle { unsigned id; };

template <typename Device, typename Context> struct NgxApi {
    unsigned (*Init_ProjectID)(const char *project, int engine, const char *version, const wchar_t *path, Device *, unsigned sdk, const void *);
    unsigned (*GetCapabilityParameters)(NgxParameters **);
    unsigned (*AllocateParameters)(NgxParameters **);
    unsigned (*DestroyParameters)(NgxParameters *);
    unsigned (*CreateFeature)(Context *, unsigned feature, NgxParameters *, NgxHandle **);
    unsigned (*EvaluateFeature)(Context *, const NgxHandle *, NgxParameters *, void *);
    unsigned (*ReleaseFeature)(NgxHandle *);
    unsigned (*Shutdown1)(Device *);

    bool load(HMODULE module, const char *api)
    {
        bool found = true;
        auto get = [&](auto &function, const char *name) {
            char full[96];
            snprintf(full, sizeof(full), "NVSDK_NGX_%s_%s", api, name);
            function = (std::remove_reference_t<decltype(function)>)(void *)GetProcAddress(module, full);
            if (!function) { printf("  export %s is missing\n", full); found = false; }
        };
        get(Init_ProjectID, "Init_ProjectID");
        get(GetCapabilityParameters, "GetCapabilityParameters");
        get(AllocateParameters, "AllocateParameters");
        get(DestroyParameters, "DestroyParameters");
        get(CreateFeature, "CreateFeature");
        get(EvaluateFeature, "EvaluateFeature");
        get(ReleaseFeature, "ReleaseFeature");
        get(Shutdown1, "Shutdown1");
        return found;
    }
};

// Where the loader inside a game looks for NGX: the folder in the registry, first under the newer name.
inline HMODULE ngx_module()
{
    wchar_t folder[MAX_PATH] = {}, path[MAX_PATH + 16];
    DWORD size = sizeof(folder);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\NVIDIA Corporation\\Global\\NGXCore", L"FullPath", RRF_RT_REG_SZ, nullptr, folder, &size))
        return nullptr;
    for (auto name : {L"_nvngx.dll", L"nvngx.dll"}) {
        swprintf(path, MAX_PATH + 16, L"%ls\\%ls", folder, name);
        if (HMODULE module = LoadLibraryW(path)) return module;
    }
    return nullptr;
}
