#include "engine/vram.h"

#include <windows.h>
#include <dxgi1_6.h>

#include <ggml-backend.h>

namespace th::engine {

namespace {

// The first GPU ggml will run the models on (CUDA or Vulkan, whichever engine Setup installed).
ggml_backend_dev_t first_gpu() {
    for (size_t i = 0; i < ggml_backend_dev_count(); ++i) {
        ggml_backend_dev_t dev = ggml_backend_dev_get(i);
        if (ggml_backend_dev_type(dev) == GGML_BACKEND_DEVICE_TYPE_GPU) return dev;
    }
    return nullptr;
}

std::wstring widen(const char* s) {
    if (!s || !*s) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    return w;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, s.data(), n, nullptr, nullptr);
    return s;
}

}  // namespace

VramMeter::VramMeter() {
    std::wstring want;
    if (ggml_backend_dev_t gpu = first_gpu()) {
        backend_ = ggml_backend_dev_name(gpu);  // "CUDA0", "Vulkan0"
        want = widen(ggml_backend_dev_description(gpu));
    }

    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return;
    // The DXGI adapter for that GPU, for the per-process memory reading: the one with the same name;
    // failing that, an NVIDIA card (CUDA); failing that, the one with the most dedicated memory.
    IDXGIAdapter1* best = nullptr;
    int best_rank = -1;
    SIZE_T best_mem = 0;
    IDXGIAdapter1* a = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 d{};
        a->GetDesc1(&d);
        int rank = -1;
        if (!(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            if (!want.empty() && want == d.Description) rank = 3;
            else if (d.VendorId == 0x10DE && backend_.rfind("CUDA", 0) == 0) rank = 2;
            else rank = 1;
        }
        if (rank > best_rank || (rank == best_rank && rank >= 0 && d.DedicatedVideoMemory > best_mem)) {
            if (best) best->Release();
            best = a;
            best_rank = rank;
            best_mem = d.DedicatedVideoMemory;
            name_ = d.Description;
        } else {
            a->Release();
        }
    }
    if (best && best_rank >= 0) {
        IDXGIAdapter3* a3 = nullptr;
        if (SUCCEEDED(best->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&a3)))) adapter_ = a3;
        else name_.clear();
    } else {
        name_.clear();
    }
    if (best) best->Release();
    factory->Release();
}

VramMeter::~VramMeter() {
    if (adapter_) static_cast<IDXGIAdapter3*>(adapter_)->Release();
}

std::string VramMeter::device() const {
    return narrow(name_);
}

double VramMeter::process_mb() const {
    if (!adapter_) return 0;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (FAILED(static_cast<IDXGIAdapter3*>(adapter_)->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
        return 0;
    return static_cast<double>(info.CurrentUsage) / (1024.0 * 1024.0);
}

VramInfo VramMeter::read() const {
    VramInfo v;
    v.process_mb = process_mb();
    if (ggml_backend_dev_t gpu = first_gpu()) {
        size_t free = 0, total = 0;
        ggml_backend_dev_memory(gpu, &free, &total);
        v.device_free_mb = static_cast<double>(free) / (1024.0 * 1024.0);
        v.device_total_mb = static_cast<double>(total) / (1024.0 * 1024.0);
    }
    return v;
}

}  // namespace th::engine
