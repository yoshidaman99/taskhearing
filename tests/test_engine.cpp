// Engine unit tests that need no GPU: the scheduler's priority rules.

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "engine/asr_whisper.h"
#include "engine/gpu_scheduler.h"

using namespace th::engine;
using Clock = std::chrono::steady_clock;

static int g_failures = 0, g_checks = 0;
#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        ++g_checks;                                                            \
        if (!(cond)) {                                                         \
            ++g_failures;                                                      \
            std::printf("  FAIL %s:%d  %s  ", __FILE__, __LINE__, #cond);      \
            std::printf(__VA_ARGS__);                                          \
            std::printf("\n");                                                 \
        }                                                                      \
    } while (0)

static void test_speech_first() {
    std::printf("scheduler: queued speech runs before queued text\n");
    std::vector<std::string> order;
    std::mutex m;
    auto rec = [&](const char* s) {
        std::lock_guard lock(m);
        order.push_back(s);
    };
    {
        GpuScheduler sched;
        std::atomic<bool> gate{false};
        sched.submit_text([&] {  // occupies the GPU thread while we queue the rest
            while (!gate) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            rec("block");
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        sched.submit_text([&] { rec("text1"); });
        sched.submit_speech([&] { rec("speech1"); });
        sched.submit_text([&] { rec("text2"); });
        sched.submit_speech([&] { rec("speech2"); });
        gate = true;
        sched.drain();
    }
    const std::vector<std::string> want = {"block", "speech1", "speech2", "text1", "text2"};
    CHECK(order == want, "order was %s %s %s %s %s", order.size() > 0 ? order[0].c_str() : "-",
          order.size() > 1 ? order[1].c_str() : "-", order.size() > 2 ? order[2].c_str() : "-",
          order.size() > 3 ? order[3].c_str() : "-", order.size() > 4 ? order[4].c_str() : "-");
}

static void test_speech_preempts_long_text() {
    std::printf("scheduler: speech arriving mid-answer runs within one token\n");
    GpuScheduler sched;
    std::atomic<bool> text_done{false};
    std::atomic<double> waited_ms{-1};
    std::atomic<bool> ran_inside_text{false};
    sched.submit_text([&] {  // a 2 s "LLM answer": 200 tokens of 10 ms
        for (int i = 0; i < 200; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            sched.run_urgent();
        }
        text_done = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const auto t = Clock::now();
    sched.submit_speech([&] {
        waited_ms = std::chrono::duration<double, std::milli>(Clock::now() - t).count();
        ran_inside_text = !text_done;
    });
    sched.drain();
    CHECK(ran_inside_text, "speech waited for the whole answer");
    CHECK(waited_ms < 50, "speech waited %.0f ms", waited_ms.load());
}

static void test_loop_guard() {
    std::printf("whisper loop guard\n");
    CHECK(looks_looped("aim, bet, aim, bet, aim, bet, aim, bet, aim"), "missed a 2-word loop");
    CHECK(collapse_loop("aim, bet, aim, bet, aim, bet, aim, bet, aim") == "aim bet aim", "got '%s'",
          collapse_loop("aim, bet, aim, bet, aim, bet, aim, bet, aim").c_str());
    CHECK(collapse_loop("I said go go go go go now") == "i said go now", "got '%s'",
          collapse_loop("I said go go go go go now").c_str());
    CHECK(!looks_looped("no, no, no, I'm good"), "normal repetition flagged");
    CHECK(!looks_looped("Remind me to send the contract to legal by next Tuesday."), "normal sentence flagged");
}

int main() {
    test_loop_guard();
    test_speech_first();
    test_speech_preempts_long_text();
    std::printf("\n%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
