#include "vision/camera.h"

#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>

#include <cmath>
#include <cstring>

namespace th::vision {

namespace {

template <class T>
void release(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

std::string narrow(const wchar_t* w) {
    if (!w) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

std::string hr_text(HRESULT hr) {
    char b[32];
    std::snprintf(b, sizeof b, "0x%08lX", static_cast<unsigned long>(hr));
    return b;
}

// Media Foundation, once per process (kept started: MFShutdown while a reader lives would break it).
bool mf_started() {
    static const bool ok = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    return ok;
}

struct ComInit {
    HRESULT hr;
    ComInit() : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
    ~ComInit() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};

// Each video camera: its activate object (the caller releases them).
std::vector<IMFActivate*> enum_devices() {
    std::vector<IMFActivate*> out;
    if (!mf_started()) return out;
    IMFAttributes* attr = nullptr;
    if (FAILED(MFCreateAttributes(&attr, 1))) return out;
    attr->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);
    IMFActivate** devs = nullptr;
    UINT32 n = 0;
    if (SUCCEEDED(MFEnumDeviceSources(attr, &devs, &n))) {
        for (UINT32 i = 0; i < n; ++i) out.push_back(devs[i]);
        CoTaskMemFree(devs);
    }
    attr->Release();
    return out;
}

std::wstring device_string(IMFActivate* a, const GUID& key) {
    WCHAR* s = nullptr;
    UINT32 len = 0;
    std::wstring out;
    if (SUCCEEDED(a->GetAllocatedString(key, &s, &len))) {
        out.assign(s, len);
        CoTaskMemFree(s);
    }
    return out;
}

}  // namespace

std::vector<CameraInfo> list_cameras() {
    ComInit com;
    std::vector<CameraInfo> out;
    for (auto* a : enum_devices()) {
        CameraInfo c;
        c.id = device_string(a, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK);
        c.name = narrow(device_string(a, MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME).c_str());
        out.push_back(std::move(c));
        a->Release();
    }
    return out;
}

struct Camera::Impl {
    IMFMediaSource* source = nullptr;
    IMFSourceReader* reader = nullptr;
    int w = 0, h = 0;
    LONG stride = 0;
    bool com = false;

    void close() {
        release(reader);
        if (source) {
            source->Shutdown();   // turns the camera (and its light) off
            release(source);
        }
        w = h = 0;
    }
};

Camera::Camera() : impl_(std::make_unique<Impl>()) {}
Camera::~Camera() { close(); }

bool Camera::is_open() const { return impl_->reader != nullptr; }

bool Camera::open(const std::wstring& id, std::string& error) {
    close();
    if (!impl_->com) impl_->com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    if (!mf_started()) {
        error = "Media Foundation is not available on this Windows.";
        return false;
    }
    auto devs = enum_devices();
    IMFActivate* pick = nullptr;
    for (auto* a : devs)
        if (!pick && (id.empty() || device_string(a, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK) == id)) pick = a;
    if (!pick && !devs.empty()) pick = devs[0];   // the chosen one is gone: the first camera
    HRESULT hr = E_FAIL;
    if (pick) hr = pick->ActivateObject(IID_PPV_ARGS(&impl_->source));
    for (auto* a : devs) a->Release();
    if (devs.empty()) {
        error = "No camera found.";
        return false;
    }
    if (FAILED(hr)) {
        error = hr == E_ACCESSDENIED ? "Windows blocks the camera for desktop apps (Settings > Privacy & security > Camera)."
                                      : "The camera couldn't be opened (" + hr_text(hr) + "). Another app may be using it.";
        impl_->close();
        return false;
    }
    IMFAttributes* attr = nullptr;
    MFCreateAttributes(&attr, 2);
    attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);   // any camera format -> RGB32
    hr = MFCreateSourceReaderFromMediaSource(impl_->source, attr, &impl_->reader);
    attr->Release();
    if (FAILED(hr)) {
        error = "The camera couldn't be read (" + hr_text(hr) + ").";
        impl_->close();
        return false;
    }
    const DWORD stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
    // The native mode closest to 640x480 (smaller frames, less work).
    IMFMediaType* best = nullptr;
    double best_score = 1e18;
    for (DWORD i = 0;; ++i) {
        IMFMediaType* t = nullptr;
        if (FAILED(impl_->reader->GetNativeMediaType(stream, i, &t))) break;
        UINT32 w = 0, h = 0;
        MFGetAttributeSize(t, MF_MT_FRAME_SIZE, &w, &h);
        const double score = std::abs(static_cast<double>(w) * h - 640.0 * 480.0) + (w < 320 ? 1e9 : 0);
        if (w && h && score < best_score) {
            best_score = score;
            release(best);
            best = t;
        } else {
            t->Release();
        }
    }
    if (best) {
        impl_->reader->SetCurrentMediaType(stream, nullptr, best);
        best->Release();
    }
    IMFMediaType* out = nullptr;
    MFCreateMediaType(&out);
    out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    hr = impl_->reader->SetCurrentMediaType(stream, nullptr, out);
    out->Release();
    if (FAILED(hr)) {
        error = "The camera has no usable picture format (" + hr_text(hr) + ").";
        impl_->close();
        return false;
    }
    IMFMediaType* cur = nullptr;
    if (SUCCEEDED(impl_->reader->GetCurrentMediaType(stream, &cur))) {
        UINT32 w = 0, h = 0;
        MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &w, &h);
        impl_->w = static_cast<int>(w);
        impl_->h = static_cast<int>(h);
        UINT32 stride = 0;
        impl_->stride = SUCCEEDED(cur->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride)) ? static_cast<LONG>(static_cast<INT32>(stride))
                                                                                 : static_cast<LONG>(w * 4);
        cur->Release();
    }
    impl_->reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
    impl_->reader->SetStreamSelection(stream, TRUE);
    return impl_->w > 0 && impl_->h > 0;
}

bool Camera::read(Frame& f, std::string& error) {
    if (!impl_->reader) {
        error = "The camera is not open.";
        return false;
    }
    for (int tries = 0; tries < 50; ++tries) {
        DWORD idx = 0, flags = 0;
        LONGLONG ts = 0;
        IMFSample* sample = nullptr;
        const HRESULT hr = impl_->reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, &idx, &flags, &ts, &sample);
        if (FAILED(hr) || (flags & (MF_SOURCE_READERF_ERROR | MF_SOURCE_READERF_ENDOFSTREAM))) {
            release(sample);
            error = "The camera stopped (" + hr_text(hr) + "). Was it unplugged?";
            return false;
        }
        if (!sample) continue;   // a stream tick without a picture
        IMFMediaBuffer* buf = nullptr;
        bool ok = false;
        if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf))) {
            BYTE* p = nullptr;
            LONG pitch = 0;
            IMF2DBuffer* b2 = nullptr;
            const bool two_d = SUCCEEDED(buf->QueryInterface(IID_PPV_ARGS(&b2))) && SUCCEEDED(b2->Lock2D(&p, &pitch));
            DWORD len = 0;
            if (!two_d) {
                buf->Lock(&p, nullptr, &len);
                pitch = impl_->stride;
                // Bottom-up rows when the stride is negative: start from the last row.
                if (pitch < 0) p += static_cast<std::ptrdiff_t>(-pitch) * (impl_->h - 1);
            }
            if (p) {
                f.w = impl_->w;
                f.h = impl_->h;
                f.bgra.resize(static_cast<std::size_t>(f.w) * f.h * 4);
                for (int y = 0; y < f.h; ++y)
                    std::memcpy(f.bgra.data() + static_cast<std::size_t>(y) * f.w * 4, p + static_cast<std::ptrdiff_t>(pitch) * y, static_cast<std::size_t>(f.w) * 4);
                ok = true;
            }
            if (two_d) b2->Unlock2D();
            else buf->Unlock();
            release(b2);
            buf->Release();
        }
        sample->Release();
        if (ok) return true;
    }
    error = "No picture from the camera.";
    return false;
}

void Camera::close() {
    impl_->close();
    if (impl_->com) {
        CoUninitialize();
        impl_->com = false;
    }
}

}  // namespace th::vision
