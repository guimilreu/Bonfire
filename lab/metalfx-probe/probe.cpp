// Calls NGX as a game with DLSS does, on a moving scene whose exact image is known, and compares the result with a
// native render: in quality (PSNR and SSIM against 64 samples per pixel) and in time per frame.
//
//   probe.exe quality 11|12              every convention that a game can use, each against the plain case
//   probe.exe speed 11|12 W H COST       ms per frame: native and each DLSS mode (COST: shadow rays per pixel)
//   probe.exe cost 11|12 W H COST MODE   ms of one upscale on a busy GPU, from frames with 0 to 4 of them
//   probe.exe images 11|12 W H FOLDER    BMP files of the same frame
#include "gpu.h"
#include <algorithm>
#include <functional>

static const Format kHdr = {DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT};
static const Format kHdrTypeless = {DXGI_FORMAT_R16G16B16A16_TYPELESS, DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT};
static const Format kPacked = {DXGI_FORMAT_R11G11B10_FLOAT, DXGI_FORMAT_R11G11B10_FLOAT, DXGI_FORMAT_R11G11B10_FLOAT};
static const Format kLdr = {DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_R10G10B10A2_UNORM};
static const Format kLdrTypeless = {DXGI_FORMAT_R10G10B10A2_TYPELESS, DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_R10G10B10A2_UNORM};
static const Format kScreen = {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM};
static const Format kMotion16 = {DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R16G16_FLOAT};
static const Format kMotionTypeless = {DXGI_FORMAT_R16G16_TYPELESS, DXGI_FORMAT_R16G16_FLOAT, DXGI_FORMAT_R16G16_FLOAT};
static const Format kMotion32 = {DXGI_FORMAT_R32G32_FLOAT, DXGI_FORMAT_R32G32_FLOAT, DXGI_FORMAT_R32G32_FLOAT};
static const Format kDepth32 = {DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_D32_FLOAT, DXGI_FORMAT_R32_FLOAT};
static const Format kDepth24 = {DXGI_FORMAT_R24G8_TYPELESS, DXGI_FORMAT_D24_UNORM_S8_UINT, DXGI_FORMAT_R24_UNORM_X8_TYPELESS};
static const Format kOne = {DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32_FLOAT};
static const Format kMask = {DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8_UNORM};

static float halton(int i, int base)
{
    float f = 1, r = 0;
    for (; i; i /= base) { f /= base; r += f * (i % base); }
    return r - .5f;
}

struct Move { float speed = 1; float start = 0; }; // the camera at a time

static void camera(float t, const Move &move, float out[4])
{
    t = t * move.speed + move.start;
    out[0] = 1.2f * sinf(t * 0.9f); out[1] = 1.5f + 0.1f * sinf(t * 1.9f); out[2] = 0.6f * t - 0.6f * floorf(t / 4) * 4; out[3] = 0.25f * sinf(t * 0.7f);
}

static Frame frame_at(int index, int width, int height, float aspect, const Move &move, float step = 1 / 60.f)
{
    Frame f = {};
    f.time = index * step; f.last_time = (index - 1) * step;
    camera(f.time, move, f.camera);
    camera(f.last_time, move, f.last_camera);
    f.size[0] = width; f.size[1] = height;
    f.lens[1] = 0.55f; f.lens[0] = 0.55f * aspect;
    f.samples = 1; f.cost = 4; f.exposure = 1; f.motion_unit = 1; f.reversed = 1;
    return f;
}

struct Case {
    const char *name;
    Format colour = kHdr, depth = kDepth32, motion = kMotion16, output = kHdr;
    int flags = NGX_MV_LOW_RES | NGX_DEPTH_INVERTED | NGX_HDR | NGX_AUTO_EXPOSURE;
    float exposure = 1, pre_exposure = 1; // the image is multiplied by the second and by the inverse of the first
    bool exposure_texture = false;
    float motion_unit = 1;                // 0: motion in units of the view, forwards instead of backwards
    int margin = 0;                       // the inputs are that much larger than the view, which starts there
    int output_margin = 0;
    bool dynamic = false;                 // the render size changes on every frame
    bool second = false;                  // another view with its own feature on every frame
    bool mask = false;
    bool encoded = false;
    Move move = {};
};

// What a game keeps for one view.
struct View {
    Gpu &gpu;
    const Case &c;
    int width, height, out_width, out_height;
    Target *colour, *depth, *motion, *output, *exposure = nullptr, *mask = nullptr;
    // Motion at the output size is drawn on its own, and each pass also writes something that is not needed.
    Target *spare = nullptr, *spare_motion = nullptr, *spare_depth = nullptr;
    NgxParameters *parameters = nullptr;
    NgxHandle *handle = nullptr;
    float last_jitter[2] = {};
    Frame last = {};

    View(Gpu &gpu, const Case &c, int w, int h, int ow, int oh) : gpu(gpu), c(c), width(w), height(h), out_width(ow), out_height(oh)
    {
        int m = c.margin * 2;
        bool low = c.flags & NGX_MV_LOW_RES;
        // With dynamic resolution games allocate the largest size.
        int tw = c.dynamic ? ow : w, th = c.dynamic ? oh : h;
        colour = gpu.target(tw + m, th + m, c.colour);
        depth = gpu.target(tw + m, th + m, c.depth);
        motion = gpu.target((low ? tw : ow) + m, (low ? th : oh) + m, c.motion);
        output = gpu.target(ow + c.output_margin * 2, oh + c.output_margin * 2, c.output, true);
        if (!low) { spare = gpu.target(motion->width, motion->height, c.colour); spare_motion = gpu.target(tw + m, th + m, c.motion); spare_depth = gpu.target(motion->width, motion->height, c.depth); }
        if (c.exposure_texture) exposure = gpu.target(1, 1, kOne);
        if (c.mask) mask = gpu.target(tw + m, th + m, kMask);

        if (gpu.ngx_allocate(&parameters) != NGX_OK) { printf("AllocateParameters failed\n"); ExitProcess(2); }
        parameters->Set("CreationNodeMask", 1u);
        parameters->Set("VisibilityNodeMask", 1u);
        parameters->Set("Width", (unsigned)w);
        parameters->Set("Height", (unsigned)h);
        parameters->Set("OutWidth", (unsigned)ow);
        parameters->Set("OutHeight", (unsigned)oh);
        parameters->Set("PerfQualityValue", 0);
        parameters->Set("DLSS.Feature.Create.Flags", c.flags);
        parameters->Set("DLSS.Enable.Output.Subrects", c.output_margin ? 1 : 0);
        unsigned result = gpu.ngx_create(parameters, &handle);
        if (result != NGX_OK || !handle) { printf("  %s: CreateFeature returned 0x%x\n", c.name, result); handle = nullptr; }
    }
    ~View()
    {
        gpu.finish();
        if (handle) gpu.ngx_release(handle);
        gpu.ngx_destroy(parameters);
        for (auto t : {colour, depth, motion, output, exposure, mask, spare, spare_motion, spare_depth})
            if (t) gpu.release(t);
    }

    unsigned draw(int index, int phase, int cost, bool reset, const Move &move, int upscales = 1)
    {
        int w = width, h = height;
        if (c.dynamic) { float s = 0.55f + 0.2f * sinf(index * 0.4f); w = (int)(out_width * s) & ~1; h = (int)(out_height * s) & ~1; }
        Frame f = frame_at(index, w, h, (float)out_width / out_height, move);
        f.cost = cost;
        f.jitter[0] = halton(phase % 32 + 1, 2); f.jitter[1] = halton(phase % 32 + 1, 3);
        f.last_jitter[0] = last_jitter[0]; f.last_jitter[1] = last_jitter[1];
        f.origin[0] = f.origin[1] = c.margin;
        f.exposure = c.pre_exposure / c.exposure;
        f.reversed = !!(c.flags & NGX_DEPTH_INVERTED);
        f.jittered_motion = !!(c.flags & NGX_MV_JITTERED);
        f.encoded = c.encoded;
        f.motion_unit = c.motion_unit ? c.motion_unit : -1.f / w;
        bool low = c.flags & NGX_MV_LOW_RES;
        const float grey[4] = {0.5f, 0.1f, 0.5f, 0};
        if (c.margin) gpu.clear(colour, grey);
        if (low) gpu.scene(colour, motion, depth, f);
        else {
            gpu.scene(colour, spare_motion, depth, f);
            Frame m = f;
            m.size[0] = out_width; m.size[1] = out_height; m.cost = 0;
            for (auto jitter : {m.jitter, m.last_jitter}) { jitter[0] *= (float)out_width / w; jitter[1] *= (float)out_height / h; }
            m.motion_unit = c.motion_unit ? c.motion_unit : -1.f / out_width;
            gpu.scene(spare, motion, spare_depth, m);
        }
        if (exposure) { const float v[4] = {c.exposure}; gpu.clear(exposure, v); }
        if (mask) { const float v[4] = {}; gpu.clear(mask, v); }

        auto &p = *parameters;
        colour->set(&p, "Color");
        output->set(&p, "Output");
        depth->set(&p, "Depth");
        motion->set(&p, "MotionVectors");
        if (exposure) exposure->set(&p, "ExposureTexture"); else p.Set("ExposureTexture", (void *)nullptr);
        if (mask) mask->set(&p, "DLSS.Input.Bias.Current.Color.Mask");
        p.Set("Jitter.Offset.X", f.jitter[0]);
        p.Set("Jitter.Offset.Y", f.jitter[1]);
        p.Set("Sharpness", 0.f);
        p.Set("Reset", reset ? 1 : 0);
        p.Set("MV.Scale.X", c.motion_unit ? 1.f / c.motion_unit : -(float)(low ? w : out_width));
        p.Set("MV.Scale.Y", c.motion_unit ? 1.f / c.motion_unit : -(float)(low ? w : out_width));
        for (auto name : {"DLSS.Input.Color.Subrect.Base.X", "DLSS.Input.Color.Subrect.Base.Y", "DLSS.Input.Depth.Subrect.Base.X", "DLSS.Input.Depth.Subrect.Base.Y",
                          "DLSS.Input.MV.Subrect.Base.X", "DLSS.Input.MV.Subrect.Base.Y", "DLSS.Input.Bias.Current.Color.Subrect.Base.X", "DLSS.Input.Bias.Current.Color.Subrect.Base.Y"})
            p.Set(name, (unsigned)c.margin);
        p.Set("DLSS.Output.Subrect.Base.X", (unsigned)c.output_margin);
        p.Set("DLSS.Output.Subrect.Base.Y", (unsigned)c.output_margin);
        p.Set("DLSS.Render.Subrect.Dimensions.Width", (unsigned)w);
        p.Set("DLSS.Render.Subrect.Dimensions.Height", (unsigned)h);
        p.Set("DLSS.Pre.Exposure", c.pre_exposure);
        p.Set("DLSS.Exposure.Scale", 1.f);
        unsigned result = 0;
        for (int i = 0; i < upscales && handle; i++) result = gpu.ngx_evaluate(handle, parameters);
        last_jitter[0] = f.jitter[0]; last_jitter[1] = f.jitter[1];
        last = f;
        return result;
    }
};

struct Score { double psnr = 0, ssim = 0; };

static std::vector<float> encoded(const Image &image, float gain, bool already, int margin)
{
    int w = image.width - margin * 2, h = image.height - margin * 2;
    std::vector<float> out(w * h * 3);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w * 3; x++) {
            float v = std::clamp(image.rgb[((y + margin) * image.width + margin) * 3 + x] * gain, 0.f, 1.f);
            out[y * w * 3 + x] = already ? v : powf(v, 1 / 2.2f);
        }
    return out;
}

static Score compare(const std::vector<float> &a, const std::vector<float> &b, int width)
{
    Score s;
    double error = 0;
    for (size_t i = 0; i < a.size(); i++) error += (a[i] - b[i]) * (a[i] - b[i]);
    s.psnr = -10 * log10(error / a.size() + 1e-12);
    int height = a.size() / 3 / width, windows = 0;
    auto luma = [&](const std::vector<float> &v, int x, int y) { const float *p = &v[(y * width + x) * 3]; return p[0] * .299 + p[1] * .587 + p[2] * .114; };
    for (int y = 0; y + 8 <= height; y += 4)
        for (int x = 0; x + 8 <= width; x += 4) {
            double ma = 0, mb = 0, aa = 0, bb = 0, ab = 0;
            for (int j = 0; j < 64; j++) { double p = luma(a, x + j % 8, y + j / 8), q = luma(b, x + j % 8, y + j / 8); ma += p; mb += q; aa += p * p; bb += q * q; ab += p * q; }
            ma /= 64; mb /= 64; aa = aa / 64 - ma * ma; bb = bb / 64 - mb * mb; ab = ab / 64 - ma * mb;
            s.ssim += (2 * ma * mb + 1e-4) * (2 * ab + 9e-4) / ((ma * ma + mb * mb + 1e-4) * (aa + bb + 9e-4));
            windows++;
        }
    s.ssim /= windows;
    return s;
}

static Image reference(Gpu &gpu, int index, int w, int h, int samples, const Move &move, int cost = 4)
{
    static Target *t = nullptr;
    if (!t || t->width != w || t->height != h) t = gpu.target(w, h, kHdr);
    static Target *m = nullptr;
    if (!m || m->width != w || m->height != h) m = gpu.target(w, h, kMotion16);
    static Target *d = nullptr;
    if (!d || d->width != w || d->height != h) d = gpu.target(w, h, kDepth32);
    Frame f = frame_at(index, w, h, (float)w / h, move);
    f.samples = samples; f.cost = cost;
    gpu.scene(t, m, d, f);
    return gpu.read(t);
}

static Image stretched(Gpu &gpu, int index, int w, int h, int ow, int oh, const Move &move)
{
    Target *low = gpu.target(w, h, kHdr), *m = gpu.target(w, h, kMotion16), *d = gpu.target(w, h, kDepth32), *out = gpu.target(ow, oh, kScreen);
    Frame f = frame_at(index, w, h, (float)ow / oh, move);
    gpu.scene(low, m, d, f);
    Frame s = {};
    s.size[0] = ow; s.size[1] = oh; s.lens[0] = s.lens[1] = 1;
    gpu.show(low, out, s);
    return gpu.read(out);
}

static bool start_ngx(Gpu &gpu)
{
    HMODULE module = ngx_module();
    if (!module) { printf("NGX not found: this process does not have DLSS\n"); return false; }
    char path[MAX_PATH];
    GetModuleFileNameA(module, path, MAX_PATH);
    if (!gpu.load_ngx(module)) return false;
    unsigned result = gpu.ngx_init();
    if (result != NGX_OK) { printf("Init returned 0x%x\n", result); return false; }
    NgxParameters *capabilities = nullptr;
    int available = 0, driver = 1, denied = 0;
    if (gpu.ngx_capabilities(&capabilities) != NGX_OK) { printf("GetCapabilityParameters failed\n"); return false; }
    capabilities->Get("SuperSampling.Available", &available);
    capabilities->Get("SuperSampling.NeedsUpdatedDriver", &driver);
    capabilities->Get("SuperSampling.FeatureInitResult", &denied);
    printf("%s: %s, available %d, needs driver %d, init result %d\n", gpu.name(), path, available, driver, denied);
    gpu.ngx_destroy(capabilities);
    return available && !driver && denied == 1;
}

struct Mode { const char *name; int value; int width, height, min_width, min_height, max_width, max_height; };

static std::vector<Mode> modes(Gpu &gpu, int width, int height)
{
    std::vector<Mode> out = {{"DLAA", 5}, {"quality", 2}, {"balanced", 1}, {"performance", 0}, {"ultra performance", 3}};
    NgxParameters *p = nullptr;
    gpu.ngx_capabilities(&p);
    void *callback = nullptr;
    if (p->Get("DLSSOptimalSettingsCallback", &callback) != NGX_OK || !callback) { printf("no optimal settings\n"); return {}; }
    for (auto &m : out) {
        p->Set("Width", (unsigned)width); p->Set("Height", (unsigned)height); p->Set("PerfQualityValue", m.value); p->Set("RTXValue", 0);
        ((unsigned (*)(NgxParameters *))callback)(p);
        unsigned v[6] = {};
        p->Get("OutWidth", &v[0]); p->Get("OutHeight", &v[1]);
        p->Get("DLSS.Get.Dynamic.Min.Render.Width", &v[2]); p->Get("DLSS.Get.Dynamic.Min.Render.Height", &v[3]);
        p->Get("DLSS.Get.Dynamic.Max.Render.Width", &v[4]); p->Get("DLSS.Get.Dynamic.Max.Render.Height", &v[5]);
        m.width = v[0]; m.height = v[1]; m.min_width = v[2]; m.min_height = v[3]; m.max_width = v[4]; m.max_height = v[5];
    }
    gpu.ngx_destroy(p);
    return out;
}

static const int kWidth = 1280, kHeight = 720, kWarm = 40;

static Score run(Gpu &gpu, const Case &c, int width, int height, const std::vector<std::vector<float>> &truth, int frames, bool cut = false)
{
    View view(gpu, c, width, height, kWidth, kHeight);
    Case other = c;
    other.move = {-1.5f, 20};
    View *second = c.second ? new View(gpu, other, width, height, kWidth, kHeight) : nullptr;
    Score sum;
    unsigned result = NGX_OK;
    if (!view.handle) return sum;
    for (int i = 0; i < kWarm + frames; i++) {
        bool cutting = cut && i == kWarm;
        if (cut && i < kWarm) view.draw(i, i, 4, i == 0, other.move);
        else result = view.draw(i, i, 4, i == 0 || cutting, c.move);
        if (second) second->draw(i, i + 7, 4, i == 0, other.move);
        gpu.submit();
        if (i >= kWarm) {
            Image image = gpu.read(view.output);
            Score s = compare(encoded(image, c.exposure / c.pre_exposure, c.encoded, c.output_margin), truth[i - kWarm], kWidth);
            sum.psnr += s.psnr / frames; sum.ssim += s.ssim / frames;
        }
    }
    if (result != NGX_OK) printf("  EvaluateFeature returned 0x%x\n", result);
    delete second;
    return sum;
}

static int quality(Gpu &gpu)
{
    if (!start_ngx(gpu)) return 1;
    int failed = 0;
    for (auto &m : modes(gpu, kWidth, kHeight)) {
        bool good = m.min_width * 3 >= kWidth && m.min_height * 3 >= kHeight && m.max_width <= kWidth && m.width >= m.min_width && m.width <= m.max_width;
        printf("%-18s %dx%d, dynamic %dx%d to %dx%d%s\n", m.name, m.width, m.height, m.min_width, m.min_height, m.max_width, m.max_height, good ? "" : "  WRONG");
        failed += !good;
    }
    for (int width = 1200; width < 2600; width += 7)
        for (auto &m : modes(gpu, width, width * 10 / 16))
            if (m.min_width * 3 < width || m.width * 3 < width) { printf("%d: %s is below a third\n", width, m.name); failed++; width = 9999; break; }

    const int w = kWidth / 2, h = kHeight / 2, frames = 4;
    Case plain = {"plain"};
    std::vector<std::vector<float>> truth;
    Score native, linear;
    for (int i = 0; i < frames; i++) {
        truth.push_back(encoded(reference(gpu, kWarm + i, kWidth, kHeight, 8, plain.move), 1, false, 0));
        Score s = compare(encoded(reference(gpu, kWarm + i, kWidth, kHeight, 1, plain.move), 1, false, 0), truth[i], kWidth);
        native.psnr += s.psnr / frames; native.ssim += s.ssim / frames;
        s = compare(encoded(stretched(gpu, kWarm + i, w, h, kWidth, kHeight, plain.move), 1, true, 0), truth[i], kWidth);
        linear.psnr += s.psnr / frames; linear.ssim += s.ssim / frames;
    }
    printf("%dx%d to %dx%d, against 64 samples per pixel, PSNR / SSIM\n", w, h, kWidth, kHeight);
    printf("  %-34s %6.2f %6.3f\n", "native, 1 sample", native.psnr, native.ssim);
    printf("  %-34s %6.2f %6.3f\n", "stretched", linear.psnr, linear.ssim);

    Score base = run(gpu, plain, w, h, truth, frames);
    printf("  %-34s %6.2f %6.3f\n", plain.name, base.psnr, base.ssim);
    if (base.psnr < linear.psnr) failed++;

    std::vector<Case> cases;
    auto add = [&](const char *name, std::function<void(Case &)> change) { Case c = plain; c.name = name; change(c); cases.push_back(c); };
    const int kFixed = NGX_MV_LOW_RES | NGX_DEPTH_INVERTED | NGX_HDR;
    add("depth not inverted", [](Case &c) { c.flags &= ~NGX_DEPTH_INVERTED; });
    add("depth D24S8", [](Case &c) { c.depth = kDepth24; });
    add("motion RG32F", [](Case &c) { c.motion = kMotion32; });
    add("motion typeless", [](Case &c) { c.motion = kMotionTypeless; });
    add("motion in view units, forwards", [](Case &c) { c.motion_unit = 0; });
    add("motion with jitter", [](Case &c) { c.flags |= NGX_MV_JITTERED; });
    add("motion at output size", [](Case &c) { c.flags &= ~NGX_MV_LOW_RES; });
    add("motion at output size, view units", [](Case &c) { c.flags &= ~NGX_MV_LOW_RES; c.motion_unit = 0; });
    add("motion at output size, with jitter", [](Case &c) { c.flags = (c.flags & ~NGX_MV_LOW_RES) | NGX_MV_JITTERED; });
    add("colour typeless", [](Case &c) { c.colour = c.output = kHdrTypeless; });
    add("colour R11G11B10", [](Case &c) { c.colour = kPacked; });
    add("output R11G11B10", [](Case &c) { c.output = kPacked; });
    add("no exposure given", [=](Case &c) { c.flags = kFixed; });
    add("exposure texture 100", [=](Case &c) { c.flags = kFixed; c.exposure = 100; c.exposure_texture = true; });
    add("dark, automatic exposure", [=](Case &c) { c.exposure = 100; });
    add("pre-exposure 8", [=](Case &c) { c.flags = kFixed; c.pre_exposure = 8; });
    add("LDR", [=](Case &c) { c.flags = NGX_MV_LOW_RES | NGX_DEPTH_INVERTED; c.colour = c.output = kLdr; c.encoded = true; });
    add("LDR typeless", [=](Case &c) { c.flags = NGX_MV_LOW_RES | NGX_DEPTH_INVERTED; c.colour = c.output = kLdrTypeless; c.encoded = true; });
    add("inputs with an offset", [](Case &c) { c.margin = 40; });
    add("output with an offset", [](Case &c) { c.output_margin = 24; });
    add("all with an offset, large motion", [](Case &c) { c.margin = 40; c.output_margin = 24; c.flags &= ~NGX_MV_LOW_RES; });
    add("dynamic resolution", [](Case &c) { c.dynamic = true; });
    add("dynamic resolution, large motion", [](Case &c) { c.dynamic = true; c.flags &= ~NGX_MV_LOW_RES; });
    add("two views", [](Case &c) { c.second = true; });
    add("empty reactive mask", [](Case &c) { c.mask = true; });
    for (auto &c : cases) {
        Score s = run(gpu, c, w, h, truth, frames);
        // Dynamic resolution renders fewer pixels on some frames.
        bool good = s.psnr > base.psnr - (c.dynamic ? 1.5 : 0.7);
        printf("  %-34s %6.2f %6.3f%s\n", c.name, s.psnr, s.ssim, good ? "" : "  WRONG");
        fflush(stdout);
        failed += !good;
    }
    // Right after a cut nothing of the old scene may be left: as good as the first frame of a new feature.
    Score cut = run(gpu, plain, w, h, truth, 1, true);
    bool good = cut.psnr > linear.psnr - 1;
    printf("  %-34s %6.2f %6.3f%s\n", "first frame after a cut", cut.psnr, cut.ssim, good ? "" : "  WRONG");
    failed += !good;
    // MetalFX cannot do it, and the game still needs an image.
    Score tiny = run(gpu, plain, w / 2, h / 2, truth, frames);
    Score expected = compare(encoded(stretched(gpu, kWarm, w / 2, h / 2, kWidth, kHeight, plain.move), 1, true, 0), truth[0], kWidth);
    good = tiny.psnr > expected.psnr - 1;
    printf("  %-34s %6.2f %6.3f%s\n", "less than a third, only stretched", tiny.psnr, tiny.ssim, good ? "" : "  WRONG");
    failed += !good;
    printf(failed ? "%d WRONG\n" : "all right\n", failed);
    return failed ? 1 : 0;
}

// Without upscales the small image is only stretched.
static double milliseconds(Gpu &gpu, const Case *c, const Mode &m, int width, int height, int cost, int frames, int upscales = 1)
{
    static Target *screen = nullptr, *image = nullptr, *motion = nullptr, *depth = nullptr;
    if (!screen) { screen = gpu.target(width, height, kScreen); image = gpu.target(width, height, kHdr); motion = gpu.target(width, height, kMotion16); depth = gpu.target(width, height, kDepth32); }
    View *view = c ? new View(gpu, *c, m.width, m.height, width, height) : nullptr;
    Frame s = {};
    s.size[0] = width; s.size[1] = height; s.lens[0] = s.lens[1] = 1;
    LARGE_INTEGER from, to, frequency;
    QueryPerformanceFrequency(&frequency);
    for (int i = 0; i < 30 + frames; i++) {
        if (i == 30) { gpu.finish(); QueryPerformanceCounter(&from); }
        if (view) view->draw(i, i, cost, i == 0, {}, upscales);
        else { Frame f = frame_at(i, width, height, (float)width / height, {}); f.cost = cost; gpu.scene(image, motion, depth, f); }
        gpu.show(!view ? image : upscales ? view->output : view->colour, screen, s);
        gpu.submit();
    }
    gpu.finish();
    QueryPerformanceCounter(&to);
    delete view;
    return (to.QuadPart - from.QuadPart) * 1000.0 / frequency.QuadPart / frames;
}

static int speed(Gpu &gpu, int width, int height, int cost)
{
    if (!start_ngx(gpu)) return 1;
    Case plain = {"plain"};
    auto list = modes(gpu, width, height);
    list.insert(list.begin(), Mode{"native", -1, width, height});
    std::vector<std::vector<double>> times(list.size());
    const int rounds = 4, frames = 60;
    for (int r = 0; r < rounds; r++)
        for (size_t i = 0; i < list.size(); i++) {
            size_t k = r % 2 ? list.size() - 1 - i : i;
            times[k].push_back(milliseconds(gpu, list[k].value < 0 ? nullptr : &plain, list[k], width, height, cost, frames));
        }
    printf("%dx%d, cost %d, ms per frame without a window: median (lowest to highest)\n", width, height, cost);
    double base = 0;
    for (size_t k = 0; k < list.size(); k++) {
        auto &t = times[k];
        std::sort(t.begin(), t.end());
        double median = (t[rounds / 2 - 1] + t[rounds / 2]) / 2;
        if (!k) base = median;
        printf("  %-18s %4dx%-4d %7.2f (%.2f to %.2f)  %+.0f%% fps\n", list[k].name, list[k].width, list[k].height, median, t.front(), t.back(), (base / median - 1) * 100);
    }
    return 0;
}

// What one upscale costs while the GPU is busy: the slope over several in one frame.
static int upscale_cost(Gpu &gpu, int width, int height, int cost, const std::string &mode)
{
    if (!start_ngx(gpu)) return 1;
    Case plain = {"plain"};
    const int counts[] = {0, 1, 2, 4};
    printf("%dx%d, cost %d, ms per frame with 0, 1, 2 and 4 upscales: median of 4\n", width, height, cost);
    for (auto &m : modes(gpu, width, height)) {
        if (mode != m.name) continue;
        std::vector<double> times[4];
        for (int round = 0; round < 4; round++)
            for (int i = 0; i < 4; i++) {
                int k = round % 2 ? 3 - i : i;
                times[k].push_back(milliseconds(gpu, &plain, m, width, height, cost, 40, counts[k]));
            }
        double median[4], x = 7 / 4., y = 0, xy = 0, xx = 0;
        for (int k = 0; k < 4; k++) { std::sort(times[k].begin(), times[k].end()); median[k] = (times[k][1] + times[k][2]) / 2; y += median[k] / 4; }
        for (int k = 0; k < 4; k++) { xy += (counts[k] - x) * (median[k] - y); xx += (counts[k] - x) * (counts[k] - x); }
        printf("  %-18s %4dx%-4d %7.2f %7.2f %7.2f %7.2f   one upscale %.2f ms\n", m.name, m.width, m.height, median[0], median[1], median[2], median[3], xy / xx);
    }
    return 0;
}

static void write_bmp(const std::string &path, const std::vector<float> &rgb, int width)
{
    int height = rgb.size() / 3 / width;
    std::vector<uint8_t> data(width * height * 4);
    for (int i = 0; i < width * height; i++)
        for (int c = 0; c < 3; c++) data[i * 4 + 2 - c] = (uint8_t)(rgb[i * 3 + c] * 255 + .5f);
    BITMAPFILEHEADER file = {0x4d42, (DWORD)(54 + data.size()), 0, 0, 54};
    BITMAPINFOHEADER info = {40, width, -height, 1, 32};
    FILE *f = fopen(path.c_str(), "wb");
    if (!f) { printf("cannot write %s\n", path.c_str()); return; }
    fwrite(&file, 14, 1, f); fwrite(&info, 40, 1, f); fwrite(data.data(), 1, data.size(), f);
    fclose(f);
}

static int images(Gpu &gpu, int width, int height, const std::string &folder)
{
    if (!start_ngx(gpu)) return 1;
    Case plain = {"plain"};
    auto exact = encoded(reference(gpu, kWarm, width, height, 8, plain.move), 1, false, 0);
    write_bmp(folder + "\\exact.bmp", exact, width);
    auto native = encoded(reference(gpu, kWarm, width, height, 1, plain.move), 1, false, 0);
    Score s = compare(native, exact, width);
    printf("  %-18s %6.2f %6.3f\n", "native", s.psnr, s.ssim);
    write_bmp(folder + "\\native.bmp", native, width);
    for (auto &m : modes(gpu, width, height)) {
        View view(gpu, plain, m.width, m.height, width, height);
        for (int i = 0; i <= kWarm; i++) { view.draw(i, i, 4, i == 0, plain.move); gpu.submit(); }
        auto image = encoded(gpu.read(view.output), 1, false, 0);
        s = compare(image, exact, width);
        auto low = encoded(stretched(gpu, kWarm, m.width, m.height, width, height, plain.move), 1, true, 0);
        Score l = compare(low, exact, width);
        printf("  %-18s %6.2f %6.3f   stretched %6.2f %6.3f\n", m.name, s.psnr, s.ssim, l.psnr, l.ssim);
        write_bmp(folder + "\\" + m.name + ".bmp", image, width);
        write_bmp(folder + "\\" + m.name + " stretched.bmp", low, width);
    }
    return 0;
}

int main(int argc, char **argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    std::string what = argc > 2 ? argv[1] : "";
    Gpu *gpu = argc > 2 && atoi(argv[2]) == 12 ? (Gpu *)new Gpu12 : new Gpu11;
    if (what == "quality") return quality(*gpu);
    if (what == "speed" && argc > 5) return speed(*gpu, atoi(argv[3]), atoi(argv[4]), atoi(argv[5]));
    if (what == "cost" && argc > 6) return upscale_cost(*gpu, atoi(argv[3]), atoi(argv[4]), atoi(argv[5]), argv[6]);
    if (what == "images" && argc > 5) return images(*gpu, atoi(argv[3]), atoi(argv[4]), argv[5]);
    printf("usage: see the top of probe.cpp\n");
    return 2;
}
