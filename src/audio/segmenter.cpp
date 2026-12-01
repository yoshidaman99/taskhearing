#include "audio/segmenter.h"

#include <algorithm>
#include <utility>

namespace th::audio {

namespace {
constexpr int kTailFrames = 6;  // ~190 ms of trailing quiet kept on each segment
}

Segmenter::Segmenter(std::string source, std::unique_ptr<Vad> vad, Callback on_segment, SegmenterConfig cfg)
    : source_(std::move(source)), vad_(std::move(vad)), on_segment_(std::move(on_segment)), cfg_(cfg) {
    pending_.reserve(kVadFrame);
    const std::size_t ring_frames = static_cast<std::size_t>(cfg_.preroll_frames + cfg_.start_frames);
    preroll_.assign(ring_frames * kVadFrame, 0.0f);
    current_.reserve(static_cast<std::size_t>(cfg_.max_frames + 1) * kVadFrame);
    frame_energy_.reserve(static_cast<std::size_t>(cfg_.max_frames + 1));
}

void Segmenter::feed(const float* samples, std::size_t n) {
    while (n > 0) {
        const std::size_t take = std::min(n, kVadFrame - pending_.size());
        pending_.insert(pending_.end(), samples, samples + take);
        samples += take;
        n -= take;
        if (pending_.size() == kVadFrame) {
            process_frame(pending_.data());
            pending_.clear();
        }
    }
}

void Segmenter::process_frame(const float* frame) {
    const float p = vad_->speech_probability(frame);
    last_prob_ = p;
    const std::int64_t frame_start = total_;
    total_ += static_cast<std::int64_t>(kVadFrame);

    double e = 0.0;
    for (std::size_t i = 0; i < kVadFrame; ++i) e += static_cast<double>(frame[i]) * frame[i];

    if (!active_) {
        // Remember the frame in the pre-roll ring.
        const std::size_t ring_frames = preroll_.size() / kVadFrame;
        std::copy_n(frame, kVadFrame, preroll_.begin() + static_cast<std::ptrdiff_t>(preroll_head_ * kVadFrame));
        preroll_head_ = (preroll_head_ + 1) % ring_frames;
        preroll_count_ = std::min(preroll_count_ + 1, ring_frames);

        speech_run_ = (p >= cfg_.start_threshold) ? speech_run_ + 1 : 0;
        if (speech_run_ < cfg_.start_frames) return;

        // Open a segment with everything in the ring, oldest first.
        active_ = true;
        silence_run_ = 0;
        current_.clear();
        frame_energy_.clear();
        const std::size_t oldest = (preroll_head_ + ring_frames - preroll_count_) % ring_frames;
        for (std::size_t k = 0; k < preroll_count_; ++k) {
            const std::size_t f = (oldest + k) % ring_frames;
            const float* src = preroll_.data() + f * kVadFrame;
            current_.insert(current_.end(), src, src + kVadFrame);
            double fe = 0.0;
            for (std::size_t i = 0; i < kVadFrame; ++i) fe += static_cast<double>(src[i]) * src[i];
            frame_energy_.push_back(static_cast<float>(fe));
        }
        current_start_ = frame_start + static_cast<std::int64_t>(kVadFrame) -
                         static_cast<std::int64_t>(preroll_count_ * kVadFrame);
        preroll_count_ = 0;
        return;
    }

    current_.insert(current_.end(), frame, frame + kVadFrame);
    frame_energy_.push_back(static_cast<float>(e));
    silence_run_ = (p < cfg_.end_threshold) ? silence_run_ + 1 : 0;

    const int frames = static_cast<int>(frame_energy_.size());
    if (silence_run_ >= cfg_.end_frames) {
        // End of speech: keep a short tail, drop the rest of the silence.
        const int keep = frames - silence_run_ + std::min(kTailFrames, silence_run_);
        close_segment(static_cast<std::size_t>(keep));
        active_ = false;
        speech_run_ = 0;
        silence_run_ = 0;
        current_.clear();
        frame_energy_.clear();
    } else if (frames >= cfg_.max_frames) {
        // Too long: cut at the quietest frame in the second half and keep going.
        const auto first = frame_energy_.begin() + frames / 2;
        const int cut = static_cast<int>(std::min_element(first, frame_energy_.end()) - frame_energy_.begin()) + 1;
        close_segment(static_cast<std::size_t>(cut));
        current_.erase(current_.begin(), current_.begin() + static_cast<std::ptrdiff_t>(cut) * kVadFrame);
        frame_energy_.erase(frame_energy_.begin(), frame_energy_.begin() + cut);
        current_start_ += static_cast<std::int64_t>(cut) * kVadFrame;
    }
}

void Segmenter::close_segment(std::size_t keep_frames) {
    if (keep_frames < static_cast<std::size_t>(cfg_.min_frames) || !on_segment_) return;
    Segment seg;
    seg.source = source_;
    seg.start_sample = current_start_;
    seg.samples.assign(current_.begin(), current_.begin() + static_cast<std::ptrdiff_t>(keep_frames * kVadFrame));
    on_segment_(std::move(seg));
}

void Segmenter::flush() {
    if (active_) {
        close_segment(frame_energy_.size());
        active_ = false;
        current_.clear();
        frame_energy_.clear();
    }
    speech_run_ = silence_run_ = 0;
    preroll_count_ = 0;
}

}  // namespace th::audio
