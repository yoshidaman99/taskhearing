// th_denoise: run DeepFilterNet3 noise removal on a mono WAV file.
//
//   th_denoise in.wav out.wav [--gpu] [--limit DB] [--chunk N] [--bench]
//
// --gpu    run on the integrated GPU (DirectML) instead of the CPU
// --limit  maximum noise reduction in dB (default: unlimited)
// --chunk  frames per network call (default 400 = 4 s)
// --bench  run 3 times and report each time (the first GPU run includes shader compilation)
// A 48 kHz file is processed directly; a 16 kHz file goes 16k -> 48k -> denoise -> 16k.

#include <windows.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "audio/deep_filter.h"
#include "audio/model_paths.h"
#include "audio/wasapi_capture.h"
#include "audio/wav_writer.h"

using namespace th::audio;

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::filesystem::path in, out;
    Device device = Device::Cpu;
    float limit = 100.0f;
    int chunk = 0, runs = 1;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--gpu") device = Device::IntegratedGpu;
        else if (a == L"--limit" && i + 1 < argc) limit = static_cast<float>(_wtof(argv[++i]));
        else if (a == L"--chunk" && i + 1 < argc) chunk = _wtoi(argv[++i]);
        else if (a == L"--bench") runs = 3;
        else if (in.empty()) in = a;
        else if (out.empty()) out = a;
    }
    if (in.empty() || out.empty()) {
        std::fprintf(stderr, "th_denoise in.wav out.wav [--gpu] [--limit DB] [--chunk N] [--bench]\n");
        return 2;
    }
    std::vector<float> x;
    int rate = 0;
    if (!read_wav_mono(in, x, rate) || (rate != kDenoiseRate && rate != DeepFilter::kRate)) {
        std::fprintf(stderr, "Need a 16 or 48 kHz mono WAV: %s\n", to_utf8(in.wstring()).c_str());
        return 1;
    }
    std::string err, note;
    auto df = DeepFilter::load(find_model_dir() / "audio" / "dfn3", device, err, note);
    if (!df) {
        std::fprintf(stderr, "Couldn't load DeepFilterNet3: %s\n", err.c_str());
        return 1;
    }
    df->set_attenuation_limit_db(limit);
    if (chunk > 0) df->set_chunk_frames(chunk);
    Denoiser16k den(std::move(df));
    std::vector<float> y;
    for (int r = 0; r < runs; ++r) {
        const auto t0 = std::chrono::steady_clock::now();
        bool ok;
        if (rate == DeepFilter::kRate) {
            ok = den.filter().enhance(x.data(), x.size(), y, &err);
        } else {
            y = x;
            ok = den.process(y, &err);
        }
        if (!ok) {
            std::fprintf(stderr, "Denoising failed: %s\n", err.c_str());
            return 1;
        }
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("%.1f s of audio denoised in %.2f s on %s\n", static_cast<double>(x.size()) / rate, s, note.c_str());
    }
    write_wav_pcm16(out, y.data(), y.size(), rate);
    return 0;
}
