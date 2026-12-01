#pragma once
// Turns a continuous 16 kHz stream into speech segments using a VAD, with pre-roll so the first
// syllable isn't clipped, a hang-over so short pauses don't split a sentence, and a hard maximum
// length (Whisper works on <= 30 s windows) that cuts at the quietest point.

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "audio/vad.h"

namespace th::audio {

struct SegmenterConfig {
    float start_threshold = 0.5f;  // probability to count a frame as speech
    float end_threshold = 0.35f;   // below this counts toward the end of speech
    int start_frames = 3;          // ~96 ms of speech to open a segment
    int end_frames = 19;           // ~600 ms of non-speech to close it
    int preroll_frames = 10;       // ~320 ms kept before the start
    int min_frames = 12;           // segments under ~384 ms are dropped
    int max_frames = 781;          // ~25 s hard cap
};

struct Segment {
    std::string source;          // "me" / "them"
    std::int64_t start_sample;   // in the source's 16 kHz timeline
    std::vector<float> samples;  // 16 kHz mono
    double start_seconds() const { return start_sample / static_cast<double>(kSampleRate); }
    double duration_seconds() const { return samples.size() / static_cast<double>(kSampleRate); }
};

class Segmenter {
public:
    using Callback = std::function<void(Segment&&)>;

    Segmenter(std::string source, std::unique_ptr<Vad> vad, Callback on_segment, SegmenterConfig cfg = {});

    // Feed any number of 16 kHz samples. Calls on_segment for each finished segment.
    void feed(const float* samples, std::size_t n);
    // Close any open segment (call when stopping).
    void flush();

    float last_probability() const noexcept { return last_prob_; }
    bool in_speech() const noexcept { return active_; }
    std::int64_t samples_seen() const noexcept { return total_; }

private:
    void process_frame(const float* frame);
    void close_segment(std::size_t keep_frames);

    std::string source_;
    std::unique_ptr<Vad> vad_;
    Callback on_segment_;
    SegmenterConfig cfg_;

    std::vector<float> pending_;   // partial frame
    std::vector<float> preroll_;   // ring of the last preroll_frames frames
    std::size_t preroll_count_ = 0, preroll_head_ = 0;

    bool active_ = false;
    int speech_run_ = 0, silence_run_ = 0;
    std::vector<float> current_;       // samples of the open segment
    std::vector<float> frame_energy_;  // per frame of the open segment (for quietest-cut)
    std::int64_t current_start_ = 0;
    std::int64_t total_ = 0;           // samples consumed
    float last_prob_ = 0.0f;
};

}  // namespace th::audio
