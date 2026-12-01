// th_record: Phase 1 test tool for the audio core.
//
//   th_record --list                         show mics, outputs and apps playing audio
//   th_record                                mic ("me") + all computer audio ("them") until Ctrl+C
//   th_record --app brave.exe --seconds 60   mic + only Brave's audio, for 60 s
//   th_record --mic Realtek --no-them        only a specific mic
//   th_record --raw                          also save the full continuous stream per source
//   th_record --denoise gpu                  noise removal on the integrated GPU (default: cpu; off to disable)
//   th_record --vad energy                   simple energy VAD instead of Silero
//   th_record --keep-noisy                   also save each segment before noise removal
//
// Writes speech segments as 16 kHz WAV files plus segments.jsonl into --out (default: recordings\<time>).

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "audio/deep_filter.h"
#include "audio/model_paths.h"
#include "audio/process_util.h"
#include "audio/segmenter.h"
#include "audio/silero_vad.h"
#include "audio/vad.h"
#include "audio/wasapi_capture.h"
#include "audio/wav_writer.h"

namespace fs = std::filesystem;
using namespace th::audio;

namespace {

std::atomic<bool> g_stop{false};

BOOL WINAPI on_ctrl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        g_stop = true;
        return TRUE;
    }
    return FALSE;
}

std::wstring lower(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(towlower(c));
    return s;
}

bool contains_ci(const std::wstring& hay, const std::wstring& needle) {
    return lower(hay).find(lower(needle)) != std::wstring::npos;
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// Virtual mics already process audio (NVIDIA Broadcast removes noise); the app must hear the real
// signal, so they are skipped unless asked for by name.
bool is_virtual_mic(const std::wstring& name) {
    for (const wchar_t* v : {L"broadcast", L"webcam", L"virtual", L"stereo mix", L"voicemeeter", L"cable output"})
        if (contains_ci(name, v)) return true;
    return false;
}

std::optional<DeviceInfo> pick_mic(const std::wstring& wanted) {
    const auto mics = list_capture_devices();
    if (!wanted.empty()) {
        for (const auto& d : mics)
            if (contains_ci(d.name, wanted)) return d;
        return std::nullopt;
    }
    for (const auto& d : mics)
        if (d.is_default && !is_virtual_mic(d.name)) return d;
    for (const auto& d : mics)
        if (!is_virtual_mic(d.name) && contains_ci(d.name, L"headset")) return d;
    for (const auto& d : mics)
        if (!is_virtual_mic(d.name)) return d;
    return mics.empty() ? std::nullopt : std::optional<DeviceInfo>(mics.front());
}

void print_list() {
    std::printf("Microphones:\n");
    for (const auto& d : list_capture_devices())
        std::printf("  %s%s%s\n", to_utf8(d.name).c_str(), d.is_default ? "  [default]" : "",
                    is_virtual_mic(d.name) ? "  [skipped by default (virtual or webcam) - use --mic to pick it]" : "");
    std::printf("\nOutputs (\"them\" = loopback of the default one):\n");
    for (const auto& d : list_render_devices())
        std::printf("  %s%s\n", to_utf8(d.name).c_str(), d.is_default ? "  [default]" : "");
    std::printf("\nApps with audio on the default output (use --app <exe>):\n");
    for (const auto& a : list_audio_apps())
        std::printf("  %-28s pid %-6u %s\n", to_utf8(a.exe).c_str(), a.pid, a.active ? "PLAYING" : "idle");
}

std::string timestamp_name() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &tm);
    return buf;
}

std::string json_escape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        o += c;
    }
    return o;
}

struct Source {
    std::string label;  // "me" / "them"
    std::unique_ptr<WasapiCapture> capture;
    std::unique_ptr<Segmenter> segmenter;
    std::vector<float> raw;  // only with --raw
    float level = 0.0f;
};

void usage() {
    std::printf(
        "th_record [--list] [--mic NAME | --no-mic] [--app EXE | --pid PID | --no-them] [--seconds N] [--out DIR] [--raw]\n"
        "          [--denoise cpu|gpu|off] [--vad silero|energy] [--keep-noisy]\n");
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::wstring mic_name, app_exe;
    std::uint32_t app_pid = 0;
    bool use_mic = true, use_them = true, raw = false, keep_noisy = false, silero = true;
    std::wstring denoise = L"cpu";
    double seconds = 0;
    fs::path out_dir;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        auto next = [&]() -> std::wstring { return i + 1 < argc ? argv[++i] : L""; };
        if (a == L"--list") {
            print_list();
            return 0;
        } else if (a == L"--mic") mic_name = next();
        else if (a == L"--no-mic") use_mic = false;
        else if (a == L"--app") app_exe = next();
        else if (a == L"--pid") app_pid = static_cast<std::uint32_t>(_wtoi(next().c_str()));
        else if (a == L"--no-them") use_them = false;
        else if (a == L"--seconds") seconds = _wtof(next().c_str());
        else if (a == L"--out") out_dir = next();
        else if (a == L"--raw") raw = true;
        else if (a == L"--denoise") denoise = next();
        else if (a == L"--vad") silero = next() != L"energy";
        else if (a == L"--keep-noisy") keep_noisy = true;
        else {
            usage();
            return 2;
        }
    }
    if (!use_mic && !use_them) {
        std::fprintf(stderr, "Nothing to record.\n");
        return 2;
    }
    if (out_dir.empty()) out_dir = fs::path("recordings") / timestamp_name();
    fs::create_directories(out_dir);

    const auto models = find_model_dir();
    std::unique_ptr<Denoiser16k> denoiser;
    if (denoise != L"off") {
        std::string err, note;
        const Device dev = denoise == L"gpu" ? Device::IntegratedGpu : Device::Cpu;
        if (auto df = DeepFilter::load(models / "audio" / "dfn3", dev, err, note)) {
            denoiser = std::make_unique<Denoiser16k>(std::move(df));
            std::printf("Noise removal: DeepFilterNet3 on %s\n", note.c_str());
        } else {
            std::printf("Noise removal: off (DeepFilterNet3 failed to load: %s)\n", err.c_str());
        }
    } else {
        std::printf("Noise removal: off\n");
    }

    std::mutex seg_mutex;
    std::ofstream index(out_dir / "segments.jsonl", std::ios::app);
    int seg_count = 0;
    auto on_segment = [&](Segment&& s) {
        std::lock_guard lock(seg_mutex);
        char name[64];
        std::snprintf(name, sizeof(name), "%s_%08.2f.wav", s.source.c_str(), s.start_seconds());
        const char* cleaned = "";
        if (denoiser) {
            if (keep_noisy) {
                char noisy[80];
                std::snprintf(noisy, sizeof(noisy), "%s_%08.2f_noisy.wav", s.source.c_str(), s.start_seconds());
                write_wav_pcm16(out_dir / noisy, s.samples.data(), s.samples.size(), kSampleRate);
            }
            std::string err;
            cleaned = denoiser->process(s.samples, &err) ? "  denoised" : "  (denoise failed)";
        }
        write_wav_pcm16(out_dir / name, s.samples.data(), s.samples.size(), kSampleRate);
        index << "{\"source\":\"" << s.source << "\",\"start_s\":" << s.start_seconds()
              << ",\"duration_s\":" << s.duration_seconds() << ",\"file\":\"" << json_escape(name) << "\"}\n";
        index.flush();
        ++seg_count;
        std::printf("\r  + %-4s %7.2fs  %5.1fs  %s%s\n", s.source.c_str(), s.start_seconds(), s.duration_seconds(), name, cleaned);
    };

    std::vector<Source> sources;
    if (use_mic) {
        const auto mic = pick_mic(mic_name);
        if (!mic) {
            std::fprintf(stderr, "No microphone matches '%s'. Run --list.\n", to_utf8(mic_name).c_str());
            return 1;
        }
        CaptureConfig c;
        c.kind = SourceKind::Microphone;
        c.device_id = mic->id;
        sources.push_back({"me", std::make_unique<WasapiCapture>(c), nullptr, {}, 0.0f});
    }
    if (use_them) {
        CaptureConfig c;
        if (app_pid != 0) {
            c.kind = SourceKind::AppLoopback;
            c.app_pid = app_pid;
        } else if (!app_exe.empty()) {
            c.kind = SourceKind::AppLoopback;
            c.app_pid = find_root_process(app_exe);
            if (c.app_pid == 0) {
                std::fprintf(stderr, "'%s' is not running.\n", to_utf8(app_exe).c_str());
                return 1;
            }
        } else {
            c.kind = SourceKind::SystemLoopback;
        }
        sources.push_back({"them", std::make_unique<WasapiCapture>(c), nullptr, {}, 0.0f});
    }

    std::string vad_name = "energy VAD";
    for (auto& s : sources) {
        auto vad = silero ? make_best_vad(models / "audio" / "silero_vad.onnx", vad_name) : make_energy_vad();
        s.segmenter = std::make_unique<Segmenter>(s.label, std::move(vad), on_segment);
        std::string err;
        if (!s.capture->start(err)) {
            std::fprintf(stderr, "Couldn't start %s: %s\n", s.label.c_str(), err.c_str());
            return 1;
        }
        std::printf("%-4s <- %s  (%d Hz, %d ch -> 16 kHz mono)\n", s.label.c_str(),
                    to_utf8(s.capture->device_name()).c_str(), s.capture->native_rate(), s.capture->native_channels());
    }
    std::printf("Speech detection: %s\n", vad_name.c_str());
    std::printf("Saving to %s\nRecording%s. Ctrl+C to stop.\n\n", out_dir.string().c_str(),
                seconds > 0 ? (" for " + std::to_string(static_cast<int>(seconds)) + " s").c_str() : "");
    SetConsoleCtrlHandler(on_ctrl, TRUE);

    std::vector<float> block(kSampleRate);  // 1 s scratch, allocated once
    const auto t_start = std::chrono::steady_clock::now();
    auto last_status = t_start;
    while (!g_stop) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        for (auto& s : sources) {
            std::size_t n;
            while ((n = s.capture->output().pop(block.data(), block.size())) > 0) {
                s.segmenter->feed(block.data(), n);
                if (raw) s.raw.insert(s.raw.end(), block.data(), block.data() + n);
            }
            if (s.capture->failed()) {
                std::fprintf(stderr, "\n%s stopped: %s\n", s.label.c_str(), s.capture->failure().c_str());
                g_stop = true;
            }
        }
        const auto now = std::chrono::steady_clock::now();
        if (now - last_status > std::chrono::milliseconds(250)) {
            last_status = now;
            std::printf("\r");
            for (auto& s : sources) {
                const float pk = s.capture->peak_and_reset();
                s.level = std::max(pk, s.level * 0.6f);
                const int bars = std::min(10, static_cast<int>(s.level * 30));
                std::printf("%s [%-10.*s] %s   ", s.label.c_str(), bars, "##########",
                            s.segmenter->in_speech() ? "SPEECH" : "      ");
            }
            const double el = std::chrono::duration<double>(now - t_start).count();
            std::printf("%6.1fs  segments %d ", el, seg_count);
            std::fflush(stdout);
            if (seconds > 0 && el >= seconds) g_stop = true;
        }
    }

    std::printf("\n\nStopping...\n");
    for (auto& s : sources) {
        s.capture->stop();
        std::size_t n;
        while ((n = s.capture->output().pop(block.data(), block.size())) > 0) {
            s.segmenter->feed(block.data(), n);
            if (raw) s.raw.insert(s.raw.end(), block.data(), block.data() + n);
        }
        s.segmenter->flush();
        if (raw) write_wav_pcm16(out_dir / (s.label + "_full.wav"), s.raw.data(), s.raw.size(), kSampleRate);
        if (s.capture->output().dropped() > 0)
            std::printf("  warning: %s dropped %zu samples (processing fell behind)\n", s.label.c_str(),
                        s.capture->output().dropped());
    }
    std::printf("%d segments saved in %s\n", seg_count, out_dir.string().c_str());
    return 0;
}
