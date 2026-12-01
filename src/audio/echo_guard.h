#pragma once
// Echo guard (Phase 9): without headphones the microphone also hears the speakers, so what the
// other side says would be transcribed a second time as "Me". The guard keeps the loudness
// envelope (10 ms frames) of what the speakers played (the "Them" stream) for the last 90 s.
// When a "Me" segment closes, it is compared with that envelope over the same stretch of time,
// trying every delay from -0.6 s to +1.0 s (output + room + input latency, Bluetooth included).
//
// The speakers' sound coming back follows the speakers' loudness pattern closely (correlation
// near 1). Your own voice does not, and neither does your voice over the speakers (double-talk):
// those segments are kept. Only envelopes are kept, never audio, and nothing is stored on disk.
//
// Times are wall-clock seconds (steady clock), so the two devices' clocks drifting apart over a
// long day does not matter.

#include <cstddef>
#include <deque>
#include <mutex>

namespace th::audio {

struct EchoVerdict {
    bool echo = false;
    float correlation = 0;   // best Pearson correlation of the envelopes, -1..1
    int lag_ms = 0;          // delay at the best match (+ = the mic heard it later)
    float reference_level = 0;  // RMS of the speaker sound over the matched stretch
};

struct EchoGuardConfig {
    float threshold = 0.70f;        // correlation at or above this = echo
    float min_reference = 0.003f;   // speakers quieter than this (about -50 dBFS) can't echo
    int min_lag_ms = -600, max_lag_ms = 1000;
    double keep_seconds = 90;
};

class EchoGuard {
public:
    explicit EchoGuard(EchoGuardConfig cfg = {});

    // The speakers' sound, 16 kHz mono; the last sample was played at `end_time` (seconds).
    void add_reference(const float* samples, std::size_t n, double end_time);
    // Was this mic segment (16 kHz mono, last sample heard at `end_time`) only the speakers?
    EchoVerdict check(const float* samples, std::size_t n, double end_time) const;
    void reset();

    std::size_t frames() const;

private:
    EchoGuardConfig cfg_;
    mutable std::mutex mu_;
    std::deque<float> env_;     // RMS per 10 ms frame
    double env_end_time_ = 0;   // time at the end of the last full frame
    float partial_sum_ = 0;
    int partial_n_ = 0;
};

}  // namespace th::audio
