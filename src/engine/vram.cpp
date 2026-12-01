#include "engine/vram.h"

#include <windows.h>
#include <dxgi1_6.h>

#include <ggml-backend.h>

namespace th::engine {

VramMeter::VramMeter() {
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return;
    IDXGIAdapter1* a = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &a) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 d{};
        a->GetDesc1(&d);
        if (d.VendorId == 0x10DE) {  // NVIDIA
            IDXGIAdapter3* a3 = nullptr;
            if (SUCCEEDED(a->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&a3)))) {
                adapter_ = a3;
                name_ = d.Description;
            }
            a->Release();
            break;
        }
        a->Release();
    }
    factory->Release();
}

VramMeter::~VramMeter() {
    if (adapter_) static_cast<IDXGIAdapter3*>(adapter_)->Release();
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
    for (size_t i = 0; i < ggml_backend_dev_count(); ++i) {
        ggml_backend_dev_t dev = ggml_backend_dev_get(i);
        if (ggml_backend_dev_type(dev) != GGML_BACKEND_DEVICE_TYPE_GPU) continue;
        size_t free = 0, total = 0;
        ggml_backend_dev_memory(dev, &free, &total);
        v.device_free_mb = static_cast<double>(free) / (1024.0 * 1024.0);
        v.device_total_mb = static_cast<double>(total) / (1024.0 * 1024.0);
        break;
    }
    return v;
}

}  // namespace th::engine
