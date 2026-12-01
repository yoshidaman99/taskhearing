#include "audio/wasapi_capture.h"

#include <windows.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <avrt.h>
#include <initguid.h>  // defines PKEY_Device_FriendlyName in this file
#include <propkeydef.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmdeviceapi.h>
#include <psapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "audio/resampler.h"
#include "audio/vad.h"

using Microsoft::WRL::ComPtr;

namespace th::audio {
namespace {

constexpr REFERENCE_TIME kBufferHns = 2'000'000;  // 200 ms shared-mode buffer
constexpr int kAppLoopbackRate = 48000;           // process loopback has no mix format; we pick one

struct ComInit {
    HRESULT hr;
    ComInit() : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~ComInit() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};

std::string hr_text(const char* what, HRESULT hr) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%s failed (HRESULT 0x%08lX)", what, static_cast<unsigned long>(hr));
    return buf;
}

std::wstring friendly_name(IMMDevice* dev) {
    ComPtr<IPropertyStore> props;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &props))) return L"?";
    PROPVARIANT v;
    PropVariantInit(&v);
    std::wstring name = L"?";
    if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &v)) && v.vt == VT_LPWSTR) name = v.pwszVal;
    PropVariantClear(&v);
    return name;
}

std::vector<DeviceInfo> list_devices(EDataFlow flow) {
    ComInit com;
    std::vector<DeviceInfo> out;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en)))) return out;
    std::wstring default_id;
    ComPtr<IMMDevice> def;
    if (SUCCEEDED(en->GetDefaultAudioEndpoint(flow, eConsole, &def))) {
        LPWSTR id = nullptr;
        if (SUCCEEDED(def->GetId(&id))) {
            default_id = id;
            CoTaskMemFree(id);
        }
    }
    ComPtr<IMMDeviceCollection> coll;
    if (FAILED(en->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &coll))) return out;
    UINT n = 0;
    coll->GetCount(&n);
    for (UINT i = 0; i < n; ++i) {
        ComPtr<IMMDevice> dev;
        if (FAILED(coll->Item(i, &dev))) continue;
        LPWSTR id = nullptr;
        if (FAILED(dev->GetId(&id))) continue;
        DeviceInfo d{id, friendly_name(dev.Get()), default_id == id};
        CoTaskMemFree(id);
        out.push_back(std::move(d));
    }
    return out;
}

std::wstring exe_name_of(DWORD pid) {
    std::wstring name;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return name;
    wchar_t buf[MAX_PATH];
    DWORD len = MAX_PATH;
    if (QueryFullProcessImageNameW(h, 0, buf, &len)) {
        name.assign(buf, len);
        const auto slash = name.find_last_of(L"\\/");
        if (slash != std::wstring::npos) name.erase(0, slash + 1);
    }
    CloseHandle(h);
    return name;
}

// Completion handler for ActivateAudioInterfaceAsync. FtmBase makes it agile, as the API requires.
class ActivateHandler
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          Microsoft::WRL::FtmBase, IActivateAudioInterfaceCompletionHandler> {
public:
    ActivateHandler() { done_ = CreateEventW(nullptr, TRUE, FALSE, nullptr); }
    ~ActivateHandler() override {
        if (done_) CloseHandle(done_);
    }
    STDMETHOD(ActivateCompleted)(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT activate_hr = E_FAIL;
        ComPtr<IUnknown> unk;
        result_ = op->GetActivateResult(&activate_hr, &unk);
        if (SUCCEEDED(result_)) result_ = activate_hr;
        if (SUCCEEDED(result_)) result_ = unk.As(&client_);
        SetEvent(done_);
        return S_OK;
    }
    HANDLE done_ = nullptr;
    HRESULT result_ = E_PENDING;
    ComPtr<IAudioClient> client_;
};

// Converts one interleaved packet of any common shared-mode format to mono float.
void to_mono(const BYTE* data, UINT32 frames, const WAVEFORMATEX* wf, bool is_float, float* out) {
    const int ch = wf->nChannels;
    const int bits = wf->wBitsPerSample;
    const float inv = 1.0f / ch;
    for (UINT32 i = 0; i < frames; ++i) {
        float acc = 0.0f;
        for (int c = 0; c < ch; ++c) {
            const std::size_t s = static_cast<std::size_t>(i) * ch + c;
            if (is_float && bits == 32) {
                float v;
                std::memcpy(&v, data + s * 4, 4);
                acc += v;
            } else if (bits == 16) {
                std::int16_t v;
                std::memcpy(&v, data + s * 2, 2);
                acc += v / 32768.0f;
            } else if (bits == 32) {
                std::int32_t v;
                std::memcpy(&v, data + s * 4, 4);
                acc += static_cast<float>(v / 2147483648.0);
            } else if (bits == 24) {
                const BYTE* p = data + s * 3;
                const std::int32_t v = (static_cast<std::int32_t>(p[2]) << 24 | p[1] << 16 | p[0] << 8) >> 8;
                acc += v / 8388608.0f;
            }
        }
        out[i] = acc * inv;
    }
}

}  // namespace

std::string to_utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::vector<DeviceInfo> list_capture_devices() { return list_devices(eCapture); }
std::vector<DeviceInfo> list_render_devices() { return list_devices(eRender); }

static std::wstring default_id(EDataFlow flow) {
    ComInit com;
    ComPtr<IMMDeviceEnumerator> en;
    ComPtr<IMMDevice> dev;
    LPWSTR id = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) ||
        FAILED(en->GetDefaultAudioEndpoint(flow, eConsole, &dev)) || FAILED(dev->GetId(&id)))
        return {};
    std::wstring s = id;
    CoTaskMemFree(id);
    return s;
}

std::wstring default_capture_id() { return default_id(eCapture); }
std::wstring default_render_id() { return default_id(eRender); }

std::vector<AudioAppInfo> list_audio_apps() {
    ComInit com;
    std::vector<AudioAppInfo> out;
    ComPtr<IMMDeviceEnumerator> en;
    ComPtr<IMMDevice> dev;
    ComPtr<IAudioSessionManager2> mgr;
    ComPtr<IAudioSessionEnumerator> sessions;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) ||
        FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) ||
        FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &mgr)) ||
        FAILED(mgr->GetSessionEnumerator(&sessions)))
        return out;
    int n = 0;
    sessions->GetCount(&n);
    for (int i = 0; i < n; ++i) {
        ComPtr<IAudioSessionControl> ctl;
        ComPtr<IAudioSessionControl2> ctl2;
        if (FAILED(sessions->GetSession(i, &ctl)) || FAILED(ctl.As(&ctl2))) continue;
        DWORD pid = 0;
        if (FAILED(ctl2->GetProcessId(&pid)) || pid == 0) continue;  // 0 = system sounds
        AudioSessionState st{};
        ctl->GetState(&st);
        out.push_back({pid, exe_name_of(pid), st == AudioSessionStateActive});
    }
    return out;
}

WasapiCapture::WasapiCapture(CaptureConfig cfg)
    : cfg_(std::move(cfg)), ring_(static_cast<std::size_t>(cfg_.ring_seconds * kSampleRate)) {}

WasapiCapture::~WasapiCapture() { stop(); }

std::string WasapiCapture::failure() const {
    std::lock_guard lock(failure_mutex_);
    return failure_;
}

bool WasapiCapture::start(std::string& error) {
    if (thread_.joinable()) return true;
    stop_ = false;
    failed_ = false;
    std::promise<std::string> opened;
    auto fut = opened.get_future();
    thread_ = std::thread(&WasapiCapture::run, this, std::move(opened));
    error = fut.get();
    if (!error.empty()) {
        thread_.join();
        return false;
    }
    return true;
}

void WasapiCapture::stop() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
}

void WasapiCapture::run(std::promise<std::string> opened) {
    ComInit com;
    bool reported = false;
    auto fail = [&](std::string msg) {
        if (!reported) {
            opened.set_value(msg);
            reported = true;
        } else {
            std::lock_guard lock(failure_mutex_);
            failure_ = std::move(msg);
            failed_ = true;
        }
    };
    if (FAILED(com.hr)) return fail(hr_text("CoInitializeEx", com.hr));

    // ---- Open the audio client
    ComPtr<IAudioClient> client;
    WAVEFORMATEX* mix = nullptr;
    WAVEFORMATEX app_fmt{};
    const WAVEFORMATEX* fmt = nullptr;
    DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
    HRESULT hr = S_OK;

    if (cfg_.kind == SourceKind::AppLoopback) {
        AUDIOCLIENT_ACTIVATION_PARAMS ap{};
        ap.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
        ap.ProcessLoopbackParams.TargetProcessId = cfg_.app_pid;
        ap.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
        PROPVARIANT pv{};
        pv.vt = VT_BLOB;
        pv.blob.cbSize = sizeof(ap);
        pv.blob.pBlobData = reinterpret_cast<BYTE*>(&ap);
        auto handler = Microsoft::WRL::Make<ActivateHandler>();
        ComPtr<IActivateAudioInterfaceAsyncOperation> op;
        hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &pv,
                                         handler.Get(), &op);
        if (FAILED(hr)) return fail(hr_text("ActivateAudioInterfaceAsync", hr));
        if (WaitForSingleObject(handler->done_, 5000) != WAIT_OBJECT_0) return fail("app loopback activation timed out");
        if (FAILED(handler->result_)) return fail(hr_text("app loopback activation", handler->result_));
        client = handler->client_;
        app_fmt.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        app_fmt.nChannels = 2;
        app_fmt.nSamplesPerSec = kAppLoopbackRate;
        app_fmt.wBitsPerSample = 32;
        app_fmt.nBlockAlign = app_fmt.nChannels * app_fmt.wBitsPerSample / 8;
        app_fmt.nAvgBytesPerSec = app_fmt.nSamplesPerSec * app_fmt.nBlockAlign;
        fmt = &app_fmt;
        flags |= AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM;
        device_name_ = L"app: " + exe_name_of(cfg_.app_pid) + L" (pid " + std::to_wstring(cfg_.app_pid) + L")";
    } else {
        const EDataFlow flow = cfg_.kind == SourceKind::Microphone ? eCapture : eRender;
        ComPtr<IMMDeviceEnumerator> en;
        ComPtr<IMMDevice> dev;
        hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
        if (FAILED(hr)) return fail(hr_text("MMDeviceEnumerator", hr));
        hr = cfg_.device_id.empty() ? en->GetDefaultAudioEndpoint(flow, eConsole, &dev)
                                    : en->GetDevice(cfg_.device_id.c_str(), &dev);
        if (FAILED(hr)) return fail(hr_text("open audio device", hr));
        device_name_ = friendly_name(dev.Get());
        LPWSTR opened_id = nullptr;
        if (SUCCEEDED(dev->GetId(&opened_id))) {
            device_id_ = opened_id;
            CoTaskMemFree(opened_id);
        }
        hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client);
        if (FAILED(hr)) return fail(hr_text("IAudioClient activate", hr));
        hr = client->GetMixFormat(&mix);
        if (FAILED(hr)) return fail(hr_text("GetMixFormat", hr));
        fmt = mix;
        if (cfg_.kind == SourceKind::SystemLoopback) flags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
    }

    // Free the mix format however this function exits.
    struct MixFree {
        WAVEFORMATEX* p;
        ~MixFree() { CoTaskMemFree(p); }
    } mix_free{mix};

    bool is_float = fmt->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
    if (fmt->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(fmt);
        is_float = ext->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    }

    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, kBufferHns, 0, fmt, nullptr);
    if (FAILED(hr)) return fail(hr_text("IAudioClient::Initialize", hr));

    HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    struct EventClose {
        HANDLE h;
        ~EventClose() {
            if (h) CloseHandle(h);
        }
    } event_close{event};
    hr = client->SetEventHandle(event);
    if (FAILED(hr)) return fail(hr_text("SetEventHandle", hr));

    ComPtr<IAudioCaptureClient> capture;
    hr = client->GetService(IID_PPV_ARGS(&capture));
    if (FAILED(hr)) return fail(hr_text("GetService(IAudioCaptureClient)", hr));

    UINT32 buffer_frames = 0;
    client->GetBufferSize(&buffer_frames);
    const int rate = static_cast<int>(fmt->nSamplesPerSec);
    native_rate_ = rate;
    native_channels_ = fmt->nChannels;

    // All scratch memory is allocated here, before streaming starts.
    const std::size_t max_packet = std::max<std::size_t>(buffer_frames, static_cast<std::size_t>(rate));
    Resampler resampler(rate, kSampleRate, max_packet);
    std::vector<float> mono(max_packet);
    std::vector<float> resampled(resampler.max_output(max_packet));
    const std::vector<float> zeros(kSampleRate / 10, 0.0f);  // 100 ms of silence for gap filling

    DWORD task_index = 0;
    HANDLE mmcss = AvSetMmThreadCharacteristicsW(L"Audio", &task_index);

    hr = client->Start();
    if (FAILED(hr)) {
        if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
        return fail(hr_text("IAudioClient::Start", hr));
    }
    opened.set_value({});
    reported = true;

    LARGE_INTEGER freq, t0;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    LARGE_INTEGER last_packet = t0;
    std::int64_t produced = 0;  // 16 kHz samples pushed so far
    const bool fill_gaps = cfg_.kind != SourceKind::Microphone;

    while (!stop_) {
        if (fake_failure_) {
            fail("audio device was removed or changed (simulated)");
            break;
        }
        const DWORD w = WaitForSingleObject(event, 100);
        if (w == WAIT_OBJECT_0) {
            UINT32 packet = 0;
            while (SUCCEEDED(hr = capture->GetNextPacketSize(&packet)) && packet > 0) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD bflags = 0;
                hr = capture->GetBuffer(&data, &frames, &bflags, nullptr, nullptr);
                if (FAILED(hr)) break;
                const UINT32 n = std::min<UINT32>(frames, static_cast<UINT32>(mono.size()));
                if (bflags & AUDCLNT_BUFFERFLAGS_SILENT)
                    std::fill_n(mono.begin(), n, 0.0f);
                else
                    to_mono(data, n, fmt, is_float, mono.data());
                capture->ReleaseBuffer(frames);

                float pk = 0.0f;
                for (UINT32 i = 0; i < n; ++i) pk = std::max(pk, std::fabs(mono[i]));
                float prev = peak_.load(std::memory_order_relaxed);
                while (pk > prev && !peak_.compare_exchange_weak(prev, pk)) {}

                const std::size_t out_n = resampler.process(mono.data(), n, resampled.data());
                ring_.push(resampled.data(), out_n);
                produced += static_cast<std::int64_t>(out_n);
                QueryPerformanceCounter(&last_packet);
            }
            if (FAILED(hr)) {
                fail(hr == AUDCLNT_E_DEVICE_INVALIDATED ? "audio device was removed or changed"
                                                        : hr_text("capture", hr));
                break;
            }
        }
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        if (fill_gaps && (now.QuadPart - last_packet.QuadPart) * 10 > freq.QuadPart) {
            // No packets for 100 ms = nothing is playing (loopback sends nothing then). Catch the
            // timeline up with the wall clock, trailing by 150 ms. Only done during real gaps, so
            // device-clock drift never inserts silence into the middle of audio.
            const std::int64_t expected =
                (now.QuadPart - t0.QuadPart) * kSampleRate / freq.QuadPart - kSampleRate * 15 / 100;
            while (expected - produced > 0) {
                const std::size_t gap = static_cast<std::size_t>(
                    std::min<std::int64_t>(expected - produced, static_cast<std::int64_t>(zeros.size())));
                ring_.push(zeros.data(), gap);
                produced += static_cast<std::int64_t>(gap);
            }
        }
    }

    client->Stop();
    if (mmcss) AvRevertMmThreadCharacteristics(mmcss);
}

}  // namespace th::audio
