// Decodes the files of make-samples.sh the way games do, and checks the colors and the tone that come out.
// Usage: probe.exe reader|gpu|engine|dshow|wm FILE...
//   reader  IMFSourceReader to RGB32, NV12 and PCM in memory
//   gpu     IMFSourceReader with a D3D11 device manager
//   engine  IMFMediaEngine into a D3D11 texture
//   dshow   DirectShow graph with sample grabbers
//   wm      Windows Media synchronous reader
#define COBJMACROS
#define INITGUID
#include <windows.h>
#include <initguid.h>
#include <d3d11.h>
#include <d3d10.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <mfreadwrite.h>
#include <mfmediaengine.h>
#include <dshow.h>
#include <qedit.h>
#include <wmsdk.h>
#include <nserror.h>
#include <math.h>
#include <stdio.h>

enum { WIDTH = 640, HEIGHT = 360, SECONDS = 3 };

DEFINE_GUID(NullRendererClass, 0xc1f400a4, 0x3f08, 0x11d3, 0x9f, 0x0b, 0x00, 0x60, 0x08, 0x03, 0x9e, 0x37);
DEFINE_GUID(SampleGrabberClass, 0xc1f400a0, 0x3f08, 0x11d3, 0x9f, 0x0b, 0x00, 0x60, 0x08, 0x03, 0x9e, 0x37);

static int failures;
static struct { int frames, good, seconds[SECONDS]; double start; } video;
static struct { double frames, energy; int rate, crossings, last; } audio;

static void fail(const char *what, HRESULT hr)
{
    failures++;
    printf("  FAILED: %s (%#lx)\n", what, (unsigned long)hr);
}

#define TRY(call) do { HRESULT hr_ = (call); if (FAILED(hr_)) { fail(#call, hr_); goto done; } } while (0)

static int near_color(const BYTE *bgr, DWORD rgb)
{
    int r = bgr[2] - (int)(rgb >> 16), g = bgr[1] - (int)(rgb >> 8 & 0xff), b = bgr[0] - (int)(rgb & 0xff);
    return abs(r) < 40 && abs(g) < 40 && abs(b) < 40;
}

static void rgb_from_nv12(const BYTE *data, int stride, int height, int x, int y, BYTE *bgr)
{
    const BYTE *uv = data + stride * height + y / 2 * stride + x / 2 * 2;
    double l = 1.164 * (data[y * stride + x] - 16), u = uv[0] - 128, v = uv[1] - 128;
    double c[3] = { l + 2.018 * u, l - 0.391 * u - 0.813 * v, l + 1.596 * v };
    int i;
    for (i = 0; i < 3; i++) bgr[i] = c[i] < 0 ? 0 : c[i] > 255 ? 255 : (BYTE)c[i];
}

// `height` is 0 for RGB32 and the height of the luma plane for NV12. `data` points to the top line.
static void check_frame(const BYTE *data, int stride, int height, double time)
{
    static const DWORD colors[SECONDS][2] = { { 0xff0000, 0x0000ff }, { 0x00ff00, 0xff0000 }, { 0x0000ff, 0x00ff00 } };
    static const int points[3][2] = { { 320, 16 }, { 160, 200 }, { 480, 200 } };
    int second, good = 1, i;
    BYTE bgr[3][3];

    // The clock of an MPEG program stream runs for half a second before its first frame.
    if (!video.frames) video.start = time > 0.2 ? time : 0;
    time -= video.start;
    second = (int)(time + 0.001);
    // Some formats round the times, or start one frame late, so the frames next to a change can have either color.
    if (fabs(time - round(time)) < 0.05 && time > 0.5) return;
    if (second < 0) second = 0;
    if (second >= SECONDS) second = SECONDS - 1;
    for (i = 0; i < 3; i++)
    {
        if (height) rgb_from_nv12(data, stride, height, points[i][0], points[i][1], bgr[i]);
        else memcpy(bgr[i], data + points[i][1] * stride + points[i][0] * 4, 3);
        if (!near_color(bgr[i], i ? colors[second][i - 1] : 0xffffff)) good = 0;
    }
    if (!good && video.frames - video.good < 2)
        printf("  wrong frame at %.3f s: top %02x%02x%02x left %02x%02x%02x right %02x%02x%02x\n", time,
               bgr[0][2], bgr[0][1], bgr[0][0], bgr[1][2], bgr[1][1], bgr[1][0], bgr[2][2], bgr[2][1], bgr[2][0]);
    video.frames++;
    video.good += good;
    video.seconds[second] += good;
}

static void check_pcm(const short *data, int bytes, int channels, int rate)
{
    int i, count = bytes / (2 * channels);
    audio.rate = rate;
    for (i = 0; i < count; i++)
    {
        int value = data[i * channels];
        audio.energy += (double)value * value;
        // MP3 starts with silence that is not exactly zero.
        if (abs(value) < 500) continue;
        if ((value ^ audio.last) < 0) audio.crossings++;
        audio.last = value;
    }
    audio.frames += count;
}

static void reset(void)
{
    memset(&video, 0, sizeof(video));
    memset(&audio, 0, sizeof(audio));
}

static void report_video(const char *name, int least)
{
    int ok = video.frames >= least && video.good >= video.frames * 95 / 100 &&
             video.seconds[0] && video.seconds[1] && video.seconds[2];
    if (!ok) failures++;
    printf("  %-14s %s  %d frames, %d with the right colors\n", name, ok ? "ok    " : "FAILED", video.frames, video.good);
}

static void report_audio(const char *name)
{
    double seconds = audio.rate ? audio.frames / audio.rate : 0;
    double hertz = seconds ? audio.crossings / 2 / seconds : 0, level = audio.frames ? sqrt(audio.energy / audio.frames) : 0;
    int ok = seconds > 2.7 && seconds < 3.4 && fabs(hertz - 440) < 25 && level > 1000;
    if (!ok) failures++;
    printf("  %-14s %s  %.2f s at %d Hz, tone of %.0f Hz, level %.0f\n", name, ok ? "ok    " : "FAILED",
           seconds, audio.rate, hertz, level);
}

static int has_video(const WCHAR *path) { return !wcsstr(path, L"tone"); }

static HRESULT create_device(ID3D11Device **device, IMFDXGIDeviceManager **manager)
{
    ID3D10Multithread *threads;
    UINT token;
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL,
                                   D3D11_CREATE_DEVICE_VIDEO_SUPPORT | D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                   NULL, 0, D3D11_SDK_VERSION, device, NULL, NULL);
    if (FAILED(hr)) return hr;
    if (SUCCEEDED(ID3D11Device_QueryInterface(*device, &IID_ID3D10Multithread, (void **)&threads)))
    {
        ID3D10Multithread_SetMultithreadProtected(threads, TRUE);
        ID3D10Multithread_Release(threads);
    }
    if (FAILED(hr = MFCreateDXGIDeviceManager(&token, manager))) return hr;
    return IMFDXGIDeviceManager_ResetDevice(*manager, (IUnknown *)*device, token);
}

static void read_stream(const WCHAR *path, DWORD stream, const GUID *major, const GUID *subtype, IMFDXGIDeviceManager *manager)
{
    IMFAttributes *attributes = NULL;
    IMFSourceReader *reader = NULL;
    IMFMediaType *type = NULL;
    UINT32 stride = 0, rate = 0, channels = 0, width = 0, height = 0;
    UINT64 size = 0;

    TRY(MFCreateAttributes(&attributes, 2));
    if (manager)
    {
        IMFAttributes_SetUnknown(attributes, &MF_SOURCE_READER_D3D_MANAGER, (IUnknown *)manager);
        IMFAttributes_SetUINT32(attributes, &MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
    }
    else IMFAttributes_SetUINT32(attributes, &MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    TRY(MFCreateSourceReaderFromURL(path, attributes, &reader));
    TRY(IMFSourceReader_SetStreamSelection(reader, MF_SOURCE_READER_ALL_STREAMS, FALSE));
    TRY(IMFSourceReader_SetStreamSelection(reader, stream, TRUE));
    TRY(MFCreateMediaType(&type));
    IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, major);
    IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, subtype);
    if (IsEqualGUID(subtype, &MFAudioFormat_PCM)) IMFMediaType_SetUINT32(type, &MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    TRY(IMFSourceReader_SetCurrentMediaType(reader, stream, NULL, type));
    IMFMediaType_Release(type);
    type = NULL;
    TRY(IMFSourceReader_GetCurrentMediaType(reader, stream, &type));
    IMFMediaType_GetUINT32(type, &MF_MT_DEFAULT_STRIDE, &stride);
    IMFMediaType_GetUINT32(type, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
    IMFMediaType_GetUINT32(type, &MF_MT_AUDIO_NUM_CHANNELS, &channels);
    IMFMediaType_GetUINT64(type, &MF_MT_FRAME_SIZE, &size);
    width = size >> 32;
    height = (UINT32)size;

    for (;;)
    {
        IMFSample *sample = NULL;
        IMFMediaBuffer *buffer = NULL;
        IMF2DBuffer *plane = NULL;
        LONGLONG time;
        DWORD flags, length;
        LONG pitch;
        BYTE *data;

        TRY(IMFSourceReader_ReadSample(reader, stream, 0, NULL, &flags, &time, &sample));
        if (flags & MF_SOURCE_READERF_ERROR) { fail("ReadSample reports an error", 0); break; }
        if (sample)
        {
            if (IsEqualGUID(major, &MFMediaType_Audio))
            {
                IMFSample_ConvertToContiguousBuffer(sample, &buffer);
                IMFMediaBuffer_Lock(buffer, &data, NULL, &length);
                check_pcm((short *)data, length, channels, rate);
                IMFMediaBuffer_Unlock(buffer);
            }
            else
            {
                int nv12 = IsEqualGUID(subtype, &MFVideoFormat_NV12);
                IMFSample_GetBufferByIndex(sample, 0, &buffer);
                if (manager && !video.frames)
                {
                    IMFDXGIBuffer *texture;
                    HRESULT hr = IMFMediaBuffer_QueryInterface(buffer, &IID_IMFDXGIBuffer, (void **)&texture);
                    printf("  frames are %s\n", SUCCEEDED(hr) ? "D3D11 textures" : "in system memory");
                    if (SUCCEEDED(hr)) IMFDXGIBuffer_Release(texture);
                }
                if (SUCCEEDED(IMFMediaBuffer_QueryInterface(buffer, &IID_IMF2DBuffer, (void **)&plane)) &&
                    SUCCEEDED(IMF2DBuffer_Lock2D(plane, &data, &pitch)))
                {
                    // The luma plane can be padded; only its total length says by how much.
                    DWORD total = 0;
                    IMF2DBuffer_GetContiguousLength(plane, &total);
                    check_frame(data, pitch, nv12 ? (int)height : 0, time / 1e7);
                    IMF2DBuffer_Unlock2D(plane);
                }
                else
                {
                    pitch = stride ? (LONG)stride : (LONG)(nv12 ? width : width * 4);
                    IMFMediaBuffer_Lock(buffer, &data, NULL, &length);
                    if (pitch < 0) data -= (LONGLONG)pitch * (height - 1);
                    check_frame(data, pitch, nv12 ? (int)height : 0, time / 1e7);
                    IMFMediaBuffer_Unlock(buffer);
                }
                if (plane) IMF2DBuffer_Release(plane);
            }
            IMFMediaBuffer_Release(buffer);
            IMFSample_Release(sample);
        }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
    }
done:
    if (type) IMFMediaType_Release(type);
    if (reader) IMFSourceReader_Release(reader);
    if (attributes) IMFAttributes_Release(attributes);
}

static void test_reader(const WCHAR *path, int gpu)
{
    ID3D11Device *device = NULL;
    IMFDXGIDeviceManager *manager = NULL;

    if (gpu) TRY(create_device(&device, &manager));
    if (has_video(path))
    {
        reset();
        read_stream(path, MF_SOURCE_READER_FIRST_VIDEO_STREAM, &MFMediaType_Video, &MFVideoFormat_RGB32, manager);
        report_video("video RGB32", 80);
        reset();
        read_stream(path, MF_SOURCE_READER_FIRST_VIDEO_STREAM, &MFMediaType_Video, &MFVideoFormat_NV12, manager);
        report_video("video NV12", 80);
    }
    reset();
    read_stream(path, MF_SOURCE_READER_FIRST_AUDIO_STREAM, &MFMediaType_Audio, &MFAudioFormat_PCM, NULL);
    report_audio("sound PCM");
done:
    if (manager) IMFDXGIDeviceManager_Release(manager);
    if (device) ID3D11Device_Release(device);
}

static HANDLE engine_event;
static volatile LONG engine_ended, engine_error, engine_ready;

static HRESULT WINAPI notify_query(IMFMediaEngineNotify *iface, REFIID iid, void **out)
{
    *out = iface;
    return S_OK;
}
static ULONG WINAPI notify_ref(IMFMediaEngineNotify *iface) { return 1; }
static HRESULT WINAPI notify_event(IMFMediaEngineNotify *iface, DWORD event, DWORD_PTR p1, DWORD p2)
{
    if (event == MF_MEDIA_ENGINE_EVENT_ENDED) engine_ended = 1;
    if (event == MF_MEDIA_ENGINE_EVENT_ERROR) { engine_error = 1; printf("  media engine error %d %#lx\n", (int)p1, (unsigned long)p2); }
    if (event == MF_MEDIA_ENGINE_EVENT_CANPLAY) engine_ready = 1;
    SetEvent(engine_event);
    return S_OK;
}
static IMFMediaEngineNotifyVtbl notify_vtbl = { notify_query, notify_ref, notify_ref, notify_event };
static IMFMediaEngineNotify notify = { &notify_vtbl };

static void test_engine(const WCHAR *path)
{
    D3D11_TEXTURE2D_DESC desc = { WIDTH, HEIGHT, 1, 1, DXGI_FORMAT_B8G8R8A8_UNORM, { 1, 0 }, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET };
    IMFMediaEngineClassFactory *factory = NULL;
    IMFDXGIDeviceManager *manager = NULL;
    IMFAttributes *attributes = NULL;
    ID3D11Texture2D *target = NULL, *staging = NULL;
    ID3D11DeviceContext *context = NULL;
    ID3D11Device *device = NULL;
    IMFMediaEngine *engine = NULL;
    DWORD begin;
    BSTR url = SysAllocString(path);

    reset();
    engine_ended = engine_error = engine_ready = 0;
    engine_event = CreateEventA(NULL, FALSE, FALSE, NULL);
    TRY(create_device(&device, &manager));
    ID3D11Device_GetImmediateContext(device, &context);
    TRY(ID3D11Device_CreateTexture2D(device, &desc, NULL, &target));
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    TRY(ID3D11Device_CreateTexture2D(device, &desc, NULL, &staging));
    TRY(CoCreateInstance(&CLSID_MFMediaEngineClassFactory, NULL, CLSCTX_ALL, &IID_IMFMediaEngineClassFactory, (void **)&factory));
    TRY(MFCreateAttributes(&attributes, 3));
    IMFAttributes_SetUnknown(attributes, &MF_MEDIA_ENGINE_DXGI_MANAGER, (IUnknown *)manager);
    IMFAttributes_SetUnknown(attributes, &MF_MEDIA_ENGINE_CALLBACK, (IUnknown *)&notify);
    IMFAttributes_SetUINT32(attributes, &MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM);
    TRY(IMFMediaEngineClassFactory_CreateInstance(factory, 0, attributes, &engine));
    IMFMediaEngine_SetMuted(engine, TRUE);
    TRY(IMFMediaEngine_SetSource(engine, url));
    TRY(IMFMediaEngine_Play(engine));
    for (begin = GetTickCount(); !engine_ended && !engine_error && GetTickCount() - begin < 10000; Sleep(2))
    {
        MFVideoNormalizedRect whole = { 0, 0, 1, 1 };
        MFARGB black = { 0, 0, 0, 255 };
        RECT rect = { 0, 0, WIDTH, HEIGHT };
        D3D11_MAPPED_SUBRESOURCE map;
        LONGLONG time;

        if (IMFMediaEngine_OnVideoStreamTick(engine, &time) != S_OK) continue;
        TRY(IMFMediaEngine_TransferVideoFrame(engine, (IUnknown *)target, &whole, &rect, &black));
        ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *)staging, (ID3D11Resource *)target);
        TRY(ID3D11DeviceContext_Map(context, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &map));
        check_frame(map.pData, map.RowPitch, 0, time / 1e7);
        ID3D11DeviceContext_Unmap(context, (ID3D11Resource *)staging, 0);
    }
    if (!engine_ended) fail("the media engine did not reach the end", 0);
    // It plays in real time and may skip frames, so fewer are enough.
    report_video("video texture", 45);
done:
    if (engine) { IMFMediaEngine_Shutdown(engine); IMFMediaEngine_Release(engine); }
    if (factory) IMFMediaEngineClassFactory_Release(factory);
    if (attributes) IMFAttributes_Release(attributes);
    if (staging) ID3D11Texture2D_Release(staging);
    if (target) ID3D11Texture2D_Release(target);
    if (context) ID3D11DeviceContext_Release(context);
    if (manager) IMFDXGIDeviceManager_Release(manager);
    if (device) ID3D11Device_Release(device);
    SysFreeString(url);
}

struct grabber { ISampleGrabberCB iface; int is_video, stride, channels, rate; };

static HRESULT WINAPI grab_query(ISampleGrabberCB *iface, REFIID iid, void **out)
{
    *out = iface;
    return S_OK;
}
static ULONG WINAPI grab_ref(ISampleGrabberCB *iface) { return 1; }
static HRESULT WINAPI grab_sample(ISampleGrabberCB *iface, double time, IMediaSample *sample) { return E_NOTIMPL; }
static HRESULT WINAPI grab_buffer(ISampleGrabberCB *iface, double time, BYTE *data, LONG length)
{
    struct grabber *g = CONTAINING_RECORD(iface, struct grabber, iface);
    if (!g->is_video) check_pcm((short *)data, length, g->channels, g->rate);
    else if (g->stride < 0) check_frame(data - (LONGLONG)g->stride * (HEIGHT - 1), g->stride, 0, time);
    else check_frame(data, g->stride, 0, time);
    return S_OK;
}
static ISampleGrabberCBVtbl grab_vtbl = { grab_query, grab_ref, grab_ref, grab_sample, grab_buffer };

static HRESULT add_grabber(IGraphBuilder *graph, int is_video, ISampleGrabber **out)
{
    AM_MEDIA_TYPE type = { is_video ? MEDIATYPE_Video : MEDIATYPE_Audio, is_video ? MEDIASUBTYPE_RGB32 : MEDIASUBTYPE_PCM };
    IBaseFilter *filter;
    HRESULT hr;

    if (FAILED(hr = CoCreateInstance(&SampleGrabberClass, NULL, CLSCTX_INPROC_SERVER, &IID_IBaseFilter, (void **)&filter))) return hr;
    IBaseFilter_QueryInterface(filter, &IID_ISampleGrabber, (void **)out);
    ISampleGrabber_SetMediaType(*out, &type);
    return IGraphBuilder_AddFilter(graph, filter, is_video ? L"video grabber" : L"audio grabber");
}

// Puts a null renderer in the place of the one that the graph chose, which would open a window or play the sound.
static HRESULT mute(IGraphBuilder *graph, const WCHAR *grabber)
{
    IBaseFilter *from, *null;
    IPin *pin, *out = NULL, *renderer = NULL, *in = NULL;
    PIN_DIRECTION direction;
    PIN_INFO info;
    IEnumPins *pins;
    HRESULT hr;

    if (FAILED(hr = CoCreateInstance(&NullRendererClass, NULL, CLSCTX_INPROC_SERVER, &IID_IBaseFilter, (void **)&null))) return hr;
    if (FAILED(hr = IGraphBuilder_FindFilterByName(graph, grabber, &from))) return hr;
    IBaseFilter_EnumPins(from, &pins);
    while (IEnumPins_Next(pins, 1, &pin, NULL) == S_OK)
        if (SUCCEEDED(IPin_QueryDirection(pin, &direction)) && direction == PINDIR_OUTPUT) out = pin;
    if (FAILED(hr = IPin_ConnectedTo(out, &renderer))) return hr;
    IPin_QueryPinInfo(renderer, &info);
    IGraphBuilder_RemoveFilter(graph, info.pFilter);
    IGraphBuilder_AddFilter(graph, null, NULL);
    IBaseFilter_EnumPins(null, &pins);
    IEnumPins_Next(pins, 1, &in, NULL);
    return IGraphBuilder_ConnectDirect(graph, out, in, NULL);
}

static void test_dshow(const WCHAR *path)
{
    struct grabber sinks[2] = { { { &grab_vtbl }, 1 }, { { &grab_vtbl }, 0 } };
    ISampleGrabber *grabbers[2] = { NULL, NULL };
    IGraphBuilder *graph = NULL;
    IMediaControl *control = NULL;
    IMediaFilter *clock = NULL;
    IMediaEvent *events = NULL;
    AM_MEDIA_TYPE type;
    long code = 0;
    int i, first = has_video(path) ? 0 : 1;

    reset();
    TRY(CoCreateInstance(&CLSID_FilterGraph, NULL, CLSCTX_INPROC_SERVER, &IID_IGraphBuilder, (void **)&graph));
    for (i = first; i < 2; i++) TRY(add_grabber(graph, !i, &grabbers[i]));
    TRY(IGraphBuilder_RenderFile(graph, path, NULL));
    for (i = first; i < 2; i++)
    {
        memset(&type, 0, sizeof(type));
        TRY(ISampleGrabber_GetConnectedMediaType(grabbers[i], &type));
        if (!i)
        {
            VIDEOINFOHEADER *info = (VIDEOINFOHEADER *)type.pbFormat;
            // Windows describes a picture that starts at the bottom with a positive height.
            sinks[i].stride = info->bmiHeader.biHeight > 0 ? -WIDTH * 4 : WIDTH * 4;
        }
        else
        {
            WAVEFORMATEX *info = (WAVEFORMATEX *)type.pbFormat;
            sinks[i].channels = info->nChannels;
            sinks[i].rate = info->nSamplesPerSec;
            if (info->wBitsPerSample != 16) fail("the sound is not 16-bit", 0);
        }
        TRY(mute(graph, i ? L"audio grabber" : L"video grabber"));
        ISampleGrabber_SetCallback(grabbers[i], &sinks[i].iface, 1);
    }
    // Without a clock the graph runs as fast as it decodes.
    IGraphBuilder_QueryInterface(graph, &IID_IMediaFilter, (void **)&clock);
    IMediaFilter_SetSyncSource(clock, NULL);
    IGraphBuilder_QueryInterface(graph, &IID_IMediaControl, (void **)&control);
    IGraphBuilder_QueryInterface(graph, &IID_IMediaEvent, (void **)&events);
    TRY(IMediaControl_Run(control));
    if (FAILED(IMediaEvent_WaitForCompletion(events, 20000, &code)) || code != EC_COMPLETE) fail("the graph did not reach the end", code);
    IMediaControl_Stop(control);
    if (!first) report_video("video RGB32", 80);
    report_audio("sound PCM");
done:
    if (graph) IGraphBuilder_Release(graph);
}

static void test_wm(const WCHAR *path)
{
    static HRESULT (WINAPI *create)(IUnknown *, DWORD, IWMSyncReader **);
    IWMSyncReader *reader = NULL;
    INSSBuffer *sample;
    DWORD outputs = 0, i;
    int stride = 0, channels = 0, rate = 0, video_output = -1;

    reset();
    create = (void *)GetProcAddress(LoadLibraryA("wmvcore.dll"), "WMCreateSyncReader");
    TRY(create(NULL, 0, &reader));
    TRY(IWMSyncReader_Open(reader, path));
    TRY(IWMSyncReader_GetOutputCount(reader, &outputs));
    for (i = 0; i < outputs; i++)
    {
        DWORD count = 0, j;
        TRY(IWMSyncReader_GetOutputFormatCount(reader, i, &count));
        for (j = 0; j < count; j++)
        {
            IWMOutputMediaProps *props;
            char buffer[1024];
            WM_MEDIA_TYPE *type = (WM_MEDIA_TYPE *)buffer;
            DWORD size = sizeof(buffer);

            TRY(IWMSyncReader_GetOutputFormat(reader, i, j, &props));
            IWMOutputMediaProps_GetMediaType(props, type, &size);
            if (IsEqualGUID(&type->subtype, &MEDIASUBTYPE_RGB32))
            {
                TRY(IWMSyncReader_SetOutputProps(reader, i, props));
                stride = ((VIDEOINFOHEADER *)type->pbFormat)->bmiHeader.biHeight > 0 ? -WIDTH * 4 : WIDTH * 4;
                video_output = i;
                break;
            }
            if (IsEqualGUID(&type->majortype, &MEDIATYPE_Audio) && ((WAVEFORMATEX *)type->pbFormat)->wBitsPerSample == 16)
            {
                TRY(IWMSyncReader_SetOutputProps(reader, i, props));
                channels = ((WAVEFORMATEX *)type->pbFormat)->nChannels;
                rate = ((WAVEFORMATEX *)type->pbFormat)->nSamplesPerSec;
                break;
            }
        }
    }
    for (;;)
    {
        QWORD time, duration;
        DWORD flags, output, length;
        WORD stream;
        BYTE *data;
        HRESULT hr = IWMSyncReader_GetNextSample(reader, 0, &sample, &time, &duration, &flags, &output, &stream);

        if (hr == NS_E_NO_MORE_SAMPLES) break;
        TRY(hr);
        INSSBuffer_GetBufferAndLength(sample, &data, &length);
        if ((int)output != video_output) check_pcm((short *)data, length, channels, rate);
        else check_frame(stride < 0 ? data - (LONGLONG)stride * (HEIGHT - 1) : data, stride, 0, time / 1e7);
        INSSBuffer_Release(sample);
    }
    if (has_video(path)) report_video("video RGB32", 80);
    report_audio("sound PCM");
done:
    if (reader) IWMSyncReader_Release(reader);
}

int wmain(int argc, WCHAR **argv)
{
    int i;

    setvbuf(stdout, NULL, _IONBF, 0);
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_FULL);
    for (i = 2; i < argc; i++)
    {
        WCHAR path[MAX_PATH];
        const WCHAR *name;
        DWORD begin = GetTickCount();

        GetFullPathNameW(argv[i], MAX_PATH, path, NULL);
        name = wcsrchr(path, '\\') + 1;
        printf("%ls %ls\n", argv[1], name);
        if (!wcscmp(argv[1], L"reader")) test_reader(path, 0);
        else if (!wcscmp(argv[1], L"gpu")) test_reader(path, 1);
        else if (!wcscmp(argv[1], L"engine")) test_engine(path);
        else if (!wcscmp(argv[1], L"dshow")) test_dshow(path);
        else if (!wcscmp(argv[1], L"wm")) test_wm(path);
        printf("  %lu ms\n", GetTickCount() - begin);
    }
    printf(failures ? "%d FAILURES\n" : "ALL OK\n", failures);
    return failures != 0;
}
