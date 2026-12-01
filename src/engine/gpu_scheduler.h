#pragma once
// The one thread allowed to touch the NVIDIA GPU. Two queues:
//   - Speech (Whisper): high priority, runs as soon as the GPU is free.
//   - Text (Laya / tasks): low priority, runs in the gaps. While a long LLM answer is being
//     generated, waiting speech jobs run between two tokens (via run_urgent()), so transcription
//     is delayed by at most one token (~15 ms), never by a whole LLM answer.
// Nothing runs on the GPU in parallel, so memory use is predictable.

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace th::engine {

class GpuScheduler {
public:
    using Job = std::function<void()>;

    GpuScheduler();
    ~GpuScheduler();  // finishes queued jobs, then stops
    GpuScheduler(const GpuScheduler&) = delete;
    GpuScheduler& operator=(const GpuScheduler&) = delete;

    void submit_speech(Job job);
    void submit_text(Job job);
    // For use inside a text job, on the scheduler thread: runs every waiting speech job now.
    void run_urgent();
    // Blocks until both queues are empty and nothing is running.
    void drain();

    std::size_t speech_waiting() const;
    std::size_t text_waiting() const;

private:
    void loop();

    mutable std::mutex m_;
    std::condition_variable cv_, idle_cv_;
    std::deque<Job> speech_, text_;
    bool stop_ = false;
    int running_ = 0;
    std::thread thread_;
};

}  // namespace th::engine
