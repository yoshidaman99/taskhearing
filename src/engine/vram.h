#pragma once
// VRAM accounting for the 4 GB budget.
//
// - process_mb(): what THIS process has on the NVIDIA card (DXGI per-process video memory, which
//   counts CUDA allocations under WDDM). This is the number the 4 GB cap applies to.
// - device_free_mb()/device_total_mb(): the whole card (CUDA's view), used before loading to decide
//   whether the Max profile fits next to what Windows, Brave, NVIDIA Broadcast etc. already use.

#include <cstdint>
#include <string>

namespace th::engine {

struct VramInfo {
    double process_mb = 0;  // this process
    double device_free_mb = 0;
    double device_total_mb = 0;
};

class VramMeter {
public:
    VramMeter();
    ~VramMeter();
    VramMeter(const VramMeter&) = delete;
    VramMeter& operator=(const VramMeter&) = delete;

    bool ok() const noexcept { return adapter_ != nullptr; }
    std::wstring adapter_name() const { return name_; }
    double process_mb() const;
    VramInfo read() const;

private:
    void* adapter_ = nullptr;  // IDXGIAdapter3*
    std::wstring name_;
};

}  // namespace th::engine
