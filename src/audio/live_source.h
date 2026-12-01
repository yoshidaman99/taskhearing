#pragma once
// A capture that survives unplugging (Phase 9). Wraps WasapiCapture:
//
//   - every 2 s it asks `resolve` which device should be in use now (your Settings choice if it is
//     present, else the Windows default) and switches if that changed, e.g. a headset plugged in
//   - if the device stops (unplugged, driver restart), listening goes on: it retries every 2 s
//     and opens whatever `resolve` names, and switches back to your choice when it returns
//   - while nothing is open it outputs silence at the wall-clock rate, so this source's timeline
//     stays in step with the other one (the echo guard and segment times rely on that)
//
// Single-threaded: call poll() from one thread (the listener's capture loop).

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "audio/wasapi_capture.h"

namespace th::audio {

struct SourceTarget {
    std::wstring device_id;      // Microphone / SystemLoopback: the endpoint to open
    std::uint32_t app_pid = 0;   // AppLoopback
    std::string missing;         // non-empty = nothing to open right now (why)
};

class LiveSource {
public:
    using Resolver = std::function<SourceTarget()>;
    LiveSource(std::string label, SourceKind kind, Resolver resolve, double retry_seconds = 2.0);
    ~LiveSource();

    // The first open. Fails (with the reason) if nothing can be opened at all.
    bool start(double now, std::string& error);
    // Appends new 16 kHz samples (silence while disconnected) to `out`; adds user-facing notes
    // ("Microphone disconnected...", "Now using ...") to `notes`.
    void poll(double now, std::vector<float>& out, std::vector<std::string>& notes);
    void stop();

    bool connected() const { return cap_ != nullptr; }
    std::wstring device_name() const { return cap_ ? cap_->device_name() : L""; }
    int reconnects() const { return reconnects_; }
    WasapiCapture* capture() { return cap_.get(); }  // tests (simulate_failure)

private:
    bool open(const SourceTarget& t, std::string& error);
    std::string what() const;  // "Microphone" / "Computer audio"
    void catch_up(double now, std::vector<float>& out);  // silence up to the wall clock after a reconnect

    std::string label_;
    SourceKind kind_;
    Resolver resolve_;
    double retry_s_;
    std::unique_ptr<WasapiCapture> cap_;
    std::wstring opened_id_;
    std::uint32_t opened_pid_ = 0;
    double last_poll_ = 0, next_check_ = 0, lost_since_ = -1, started_ = 0;
    std::int64_t produced_ = 0;  // samples handed out since start()
    bool told_lost_ = false;
    int reconnects_ = 0;
    std::vector<float> block_;
};

}  // namespace th::audio
