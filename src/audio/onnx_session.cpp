#include "audio/onnx_session.h"

#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <dml_provider_factory.h>

namespace th::audio {

using Microsoft::WRL::ComPtr;

GpuAdapter find_integrated_gpu() {
    GpuAdapter found;
    ComPtr<IDXGIFactory1> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return found;
    ComPtr<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 d{};
        adapter->GetDesc1(&d);
        adapter.Reset();
        if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        constexpr UINT kNvidia = 0x10DE, kIntel = 0x8086, kAmd = 0x1002;
        if (d.VendorId == kNvidia) continue;
        // Integrated GPUs share system memory: little or no dedicated VRAM.
        const bool integrated = d.VendorId == kIntel || (d.VendorId == kAmd && d.DedicatedVideoMemory < (512ull << 20));
        if (integrated) {
            found.dxgi_index = static_cast<int>(i);
            found.name = d.Description;
            return found;
        }
    }
    return found;
}

Ort::Env& ort_env() {
    static Ort::Env env(ORT_LOGGING_LEVEL_ERROR, "taskhearing");
    return env;
}

namespace {

Ort::SessionOptions base_options(int cpu_threads) {
    Ort::SessionOptions o;
    o.SetIntraOpNumThreads(cpu_threads);
    o.SetInterOpNumThreads(1);
    o.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    o.AddConfigEntry("session.intra_op.allow_spinning", "0");  // don't burn a core between frames
    return o;
}

}  // namespace

std::unique_ptr<Ort::Session> make_session(const std::filesystem::path& model, Device device, int cpu_threads,
                                           std::string& note) {
    if (device == Device::IntegratedGpu) {
        const GpuAdapter gpu = find_integrated_gpu();
        if (gpu.dxgi_index < 0) {
            note = "no integrated GPU found, using CPU";
        } else {
            try {
                Ort::SessionOptions o = base_options(cpu_threads);
                o.DisableMemPattern();  // required by DirectML
                o.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
                const OrtDmlApi* dml = nullptr;
                Ort::ThrowOnError(Ort::GetApi().GetExecutionProviderApi("DML", ORT_API_VERSION,
                                                                        reinterpret_cast<const void**>(&dml)));
                Ort::ThrowOnError(dml->SessionOptionsAppendExecutionProvider_DML(o, gpu.dxgi_index));
                auto s = std::make_unique<Ort::Session>(ort_env(), model.c_str(), o);
                std::string name;
                for (wchar_t c : gpu.name) name += (c < 128) ? static_cast<char>(c) : '?';  // adapter names are ASCII
                note = "DirectML on " + name;
                return s;
            } catch (const Ort::Exception& e) {
                note = std::string("DirectML failed (") + e.what() + "), using CPU";
            }
        }
    }
    Ort::SessionOptions o = base_options(cpu_threads);
    auto s = std::make_unique<Ort::Session>(ort_env(), model.c_str(), o);
    if (note.empty()) note = "CPU";
    return s;
}

}  // namespace th::audio
