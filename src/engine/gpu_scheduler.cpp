#include "engine/gpu_scheduler.h"

namespace th::engine {

GpuScheduler::GpuScheduler() : thread_([this] { loop(); }) {}

GpuScheduler::~GpuScheduler() {
    {
        std::lock_guard lock(m_);
        stop_ = true;
    }
    cv_.notify_all();
    thread_.join();
}

void GpuScheduler::submit_speech(Job job) {
    {
        std::lock_guard lock(m_);
        speech_.push_back(std::move(job));
    }
    cv_.notify_one();
}

void GpuScheduler::submit_text(Job job) {
    {
        std::lock_guard lock(m_);
        text_.push_back(std::move(job));
    }
    cv_.notify_one();
}

void GpuScheduler::run_urgent() {
    for (;;) {
        Job job;
        {
            std::lock_guard lock(m_);
            if (speech_.empty()) return;
            job = std::move(speech_.front());
            speech_.pop_front();
        }
        job();
    }
}

void GpuScheduler::drain() {
    std::unique_lock lock(m_);
    idle_cv_.wait(lock, [this] { return speech_.empty() && text_.empty() && running_ == 0; });
}

std::size_t GpuScheduler::speech_waiting() const {
    std::lock_guard lock(m_);
    return speech_.size();
}

std::size_t GpuScheduler::text_waiting() const {
    std::lock_guard lock(m_);
    return text_.size();
}

void GpuScheduler::loop() {
    for (;;) {
        Job job;
        {
            std::unique_lock lock(m_);
            cv_.wait(lock, [this] { return stop_ || !speech_.empty() || !text_.empty(); });
            if (speech_.empty() && text_.empty()) return;  // stop requested and nothing left
            auto& q = !speech_.empty() ? speech_ : text_;  // speech always first
            job = std::move(q.front());
            q.pop_front();
            ++running_;
        }
        job();
        {
            std::lock_guard lock(m_);
            --running_;
        }
        idle_cv_.notify_all();
    }
}

}  // namespace th::engine
