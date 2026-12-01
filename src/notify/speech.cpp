#include "notify/speech.h"

#include <windows.h>
#include <sapi.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace th::notify {

namespace {
std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}
}  // namespace

struct Speech::Impl {
    struct Job {
        std::wstring text;
        int rate = 0, volume = 100;
        std::function<void()> done;
        bool stop = false;
    };
    std::thread worker;
    std::mutex mu;
    std::condition_variable cv;
    std::deque<Job> jobs;
    bool quit = false;
    std::atomic<bool> ok{false}, busy{false}, cut{false};
    std::atomic<bool> started{false};
    std::mutex start_mu;
    std::condition_variable start_cv;

    void run() {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ISpVoice* voice = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, reinterpret_cast<void**>(&voice))))
            ok = true;
        {
            std::lock_guard lk(start_mu);
            started = true;
        }
        start_cv.notify_all();
        for (;;) {
            Job j;
            {
                std::unique_lock lk(mu);
                cv.wait(lk, [&] { return quit || !jobs.empty(); });
                if (quit) break;
                j = std::move(jobs.front());
                jobs.pop_front();
            }
            if (!voice || j.stop) continue;
            cut = false;
            busy = true;
            voice->SetRate(std::clamp(j.rate, -10, 10));
            voice->SetVolume(static_cast<USHORT>(std::clamp(j.volume, 0, 100)));
            voice->Speak(j.text.c_str(), SPF_ASYNC | SPF_PURGEBEFORESPEAK | SPF_IS_NOT_XML, nullptr);
            // Wait in short steps so stop() and a new say() cut it off quickly.
            while (voice->WaitUntilDone(50) == S_FALSE) {
                std::lock_guard lk(mu);
                if (quit || cut || !jobs.empty()) {
                    voice->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
                    break;
                }
            }
            busy = false;
            if (j.done) j.done();
        }
        if (voice) {
            voice->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
            voice->Release();
        }
        if (SUCCEEDED(co)) CoUninitialize();
    }
};

Speech::Speech() : impl_(std::make_unique<Impl>()) {
    impl_->worker = std::thread([this] { impl_->run(); });
    std::unique_lock lk(impl_->start_mu);
    impl_->start_cv.wait(lk, [this] { return impl_->started.load(); });
}

Speech::~Speech() {
    {
        std::lock_guard lk(impl_->mu);
        impl_->quit = true;
    }
    impl_->cv.notify_all();
    if (impl_->worker.joinable()) impl_->worker.join();
}

void Speech::say(const std::string& text, int rate, int volume, std::function<void()> done) {
    if (text.empty()) return;
    {
        std::lock_guard lk(impl_->mu);
        impl_->jobs.clear();
        impl_->jobs.push_back({wide(text), rate, volume, std::move(done), false});
    }
    impl_->cv.notify_all();
}

void Speech::stop() {
    {
        std::lock_guard lk(impl_->mu);
        impl_->jobs.clear();
        impl_->cut = true;
    }
    impl_->cv.notify_all();
}

bool Speech::available() const { return impl_->ok; }
bool Speech::speaking() const { return impl_->busy; }

}  // namespace th::notify
