#pragma once
// WASAPI capture: microphone, whole-system loopback, or a single app's audio (Windows 11 process
// loopback, e.g. only Brave or only Zoom). Output is always 16 kHz mono float in a lock-free ring.
//
// Timeline: system/app loopback delivers no packets while nothing plays. The capture thread fills
// those gaps with silence based on the wall clock, so "me" and "them" sample positions stay aligned
// and segment start times are comparable across sources.

#include <atomic>
#include <cstdint>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "audio/ring_buffer.h"

namespace th::audio {

enum class SourceKind { Microphone, SystemLoopback, AppLoopback };

struct DeviceInfo {
    std::wstring id;
    std::wstring name;
    bool is_default = false;
};

struct AudioAppInfo {
    std::uint32_t pid = 0;
    std::wstring exe;
    bool active = false;  // currently playing
};

std::vector<DeviceInfo> list_capture_devices();
std::vector<DeviceInfo> list_render_devices();
// The Windows default device right now ("" if there is none).
std::wstring default_capture_id();
std::wstring default_render_id();
// Apps that have an audio session on the default output device.
std::vector<AudioAppInfo> list_audio_apps();

struct CaptureConfig {
    SourceKind kind = SourceKind::Microphone;
    std::wstring device_id;      // Microphone / SystemLoopback: empty = default device
    std::uint32_t app_pid = 0;   // AppLoopback: root process (its whole process tree is captured)
    double ring_seconds = 30.0;  // output buffer size at 16 kHz
};

class WasapiCapture {
public:
    explicit WasapiCapture(CaptureConfig cfg);
    ~WasapiCapture();
    WasapiCapture(const WasapiCapture&) = delete;
    WasapiCapture& operator=(const WasapiCapture&) = delete;

    // Opens the device and starts the capture thread. Returns false and fills error on failure.
    bool start(std::string& error);
    void stop();

    RingBuffer<float>& output() noexcept { return ring_; }
    const std::wstring& device_name() const noexcept { return device_name_; }
    const std::wstring& device_id() const noexcept { return device_id_; }  // the endpoint actually opened
    // Tests: behave as if the device was unplugged (the thread stops, failed() becomes true).
    void simulate_failure() noexcept { fake_failure_ = true; }
    int native_rate() const noexcept { return native_rate_.load(); }
    int native_channels() const noexcept { return native_channels_.load(); }
    float peak_and_reset() noexcept { return peak_.exchange(0.0f); }
    bool failed() const noexcept { return failed_.load(); }
    std::string failure() const;

private:
    void run(std::promise<std::string> opened);

    CaptureConfig cfg_;
    RingBuffer<float> ring_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> failed_{false};
    std::atomic<float> peak_{0.0f};
    std::atomic<int> native_rate_{0}, native_channels_{0};
    std::wstring device_name_, device_id_;
    std::atomic<bool> fake_failure_{false};
    std::string failure_;
    mutable std::mutex failure_mutex_;
};

std::string to_utf8(const std::wstring& w);

}  // namespace th::audio
