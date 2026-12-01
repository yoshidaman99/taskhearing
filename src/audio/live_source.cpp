#include "audio/live_source.h"

#include <algorithm>

#include "audio/vad.h"  // kSampleRate

namespace th::audio {

LiveSource::LiveSource(std::string label, SourceKind kind, Resolver resolve, double retry_seconds)
    : label_(std::move(label)), kind_(kind), resolve_(std::move(resolve)), retry_s_(retry_seconds), block_(kSampleRate) {}

LiveSource::~LiveSource() { stop(); }

std::string LiveSource::what() const { return kind_ == SourceKind::Microphone ? "Microphone" : "Computer audio"; }

bool LiveSource::open(const SourceTarget& t, std::string& error) {
    if (!t.missing.empty()) {
        error = t.missing;
        return false;
    }
    CaptureConfig c;
    c.kind = kind_;
    c.device_id = t.device_id;
    c.app_pid = t.app_pid;
    auto cap = std::make_unique<WasapiCapture>(c);
    if (!cap->start(error)) return false;
    cap_ = std::move(cap);
    opened_id_ = kind_ == SourceKind::AppLoopback ? L"" : cap_->device_id();
    opened_pid_ = t.app_pid;
    return true;
}

// After a reconnect: a new capture starts a little behind the clock (device start-up, loopback
// trailing by 150 ms). Silence fills that, so many reconnects never shift this timeline against
// the other source. Only done at reconnects, never in the middle of audio.
void LiveSource::catch_up(double now, std::vector<float>& out) {
    const auto behind = static_cast<std::int64_t>((now - started_) * kSampleRate) - produced_ - kSampleRate * 15 / 100;
    if (behind > 0) out.insert(out.end(), static_cast<std::size_t>(behind), 0.0f);
}

bool LiveSource::start(double now, std::string& error) {
    started_ = now;
    last_poll_ = now;
    next_check_ = now + retry_s_;
    return open(resolve_(), error);
}

void LiveSource::stop() {
    if (cap_) cap_->stop();
    cap_.reset();
}

void LiveSource::poll(double now, std::vector<float>& out, std::vector<std::string>& notes) {
    const std::size_t out_before = out.size();
    if (cap_) {
        std::size_t n;
        while ((n = cap_->output().pop(block_.data(), block_.size())) > 0) out.insert(out.end(), block_.begin(), block_.begin() + n);
        if (cap_->failed()) {
            notes.push_back(what() + " disconnected (" + to_utf8(cap_->device_name()) + "). Still listening; it reconnects by itself.");
            cap_->stop();
            cap_.reset();
            lost_since_ = now;
            next_check_ = now;  // try the Windows default right away
        }
    } else {
        // Nothing open: keep this timeline moving with silence, as the device would have.
        const auto gap = static_cast<std::size_t>(std::max(0.0, now - last_poll_) * kSampleRate);
        out.insert(out.end(), gap, 0.0f);
    }
    last_poll_ = now;
    produced_ += static_cast<std::int64_t>(out.size() - out_before);

    if (now < next_check_) return;
    next_check_ = now + retry_s_;
    const SourceTarget t = resolve_();
    if (cap_) {
        // Connected: switch if another device should be used now (plugged-in headset, your choice back).
        const bool same = kind_ == SourceKind::AppLoopback ? t.app_pid == opened_pid_ || t.app_pid == 0
                                                           : t.device_id.empty() || t.device_id == opened_id_;
        if (same || !t.missing.empty()) return;
        auto old = std::move(cap_);
        std::string err;
        if (open(t, err)) {
            // The old device's last few ms come before anything from the new one.
            old->stop();
            std::size_t n;
            const std::size_t at = out.size();
            while ((n = old->output().pop(block_.data(), block_.size())) > 0) out.insert(out.end(), block_.begin(), block_.begin() + n);
            produced_ += static_cast<std::int64_t>(out.size() - at);
            const std::size_t gap_at = out.size();
            catch_up(now, out);
            produced_ += static_cast<std::int64_t>(out.size() - gap_at);
            ++reconnects_;
            notes.push_back(what() + ": now using " + to_utf8(cap_->device_name()) + ".");
        } else {
            cap_ = std::move(old);  // keep what works
        }
        return;
    }
    std::string err;
    if (open(t, err)) {
        const std::size_t gap_at = out.size();
        catch_up(now, out);
        produced_ += static_cast<std::int64_t>(out.size() - gap_at);
        ++reconnects_;
        lost_since_ = -1;
        told_lost_ = false;
        notes.push_back(what() + " back: " + to_utf8(cap_->device_name()) + ".");
    } else if (!told_lost_ && lost_since_ >= 0 && now - lost_since_ > 10) {
        told_lost_ = true;  // say it once, not every 2 s
        notes.push_back("No " + std::string(kind_ == SourceKind::Microphone ? "microphone" : "computer audio") +
                        " yet (" + err + "). Still trying.");
    }
}

}  // namespace th::audio
