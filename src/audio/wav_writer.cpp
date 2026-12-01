#include "audio/wav_writer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>

namespace th::audio {
namespace {

template <typename T>
void put(std::ofstream& f, T v) {
    f.write(reinterpret_cast<const char*>(&v), sizeof(T));
}

}  // namespace

bool write_wav_pcm16(const std::filesystem::path& path, const float* samples, std::size_t n, int sample_rate) {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    const std::uint32_t data_bytes = static_cast<std::uint32_t>(n * 2);
    f.write("RIFF", 4);
    put<std::uint32_t>(f, 36 + data_bytes);
    f.write("WAVEfmt ", 8);
    put<std::uint32_t>(f, 16);
    put<std::uint16_t>(f, 1);  // PCM
    put<std::uint16_t>(f, 1);  // mono
    put<std::uint32_t>(f, static_cast<std::uint32_t>(sample_rate));
    put<std::uint32_t>(f, static_cast<std::uint32_t>(sample_rate * 2));
    put<std::uint16_t>(f, 2);
    put<std::uint16_t>(f, 16);
    f.write("data", 4);
    put<std::uint32_t>(f, data_bytes);
    std::vector<std::int16_t> pcm(n);
    for (std::size_t i = 0; i < n; ++i)
        pcm[i] = static_cast<std::int16_t>(std::lrint(std::clamp(samples[i], -1.0f, 1.0f) * 32767.0f));
    f.write(reinterpret_cast<const char*>(pcm.data()), static_cast<std::streamsize>(data_bytes));
    return static_cast<bool>(f);
}

bool read_wav_mono(const std::filesystem::path& path, std::vector<float>& out, int& sample_rate) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    char riff[12];
    if (!f.read(riff, 12) || std::memcmp(riff, "RIFF", 4) != 0 || std::memcmp(riff + 8, "WAVE", 4) != 0) return false;
    std::uint16_t format = 0, channels = 0, bits = 0;
    std::uint32_t rate = 0;
    while (f) {
        char id[4];
        std::uint32_t size = 0;
        if (!f.read(id, 4) || !f.read(reinterpret_cast<char*>(&size), 4)) return false;
        if (std::memcmp(id, "fmt ", 4) == 0) {
            std::vector<char> fmt(size);
            f.read(fmt.data(), size);
            std::memcpy(&format, fmt.data(), 2);
            std::memcpy(&channels, fmt.data() + 2, 2);
            std::memcpy(&rate, fmt.data() + 4, 4);
            std::memcpy(&bits, fmt.data() + 14, 2);
            if (format == 0xFFFE && size >= 26) std::memcpy(&format, fmt.data() + 24, 2);  // extensible
        } else if (std::memcmp(id, "data", 4) == 0) {
            if (channels == 0) return false;
            std::vector<char> raw(size);
            f.read(raw.data(), size);
            const std::size_t frames = size / (bits / 8) / channels;
            out.assign(frames, 0.0f);
            for (std::size_t i = 0; i < frames; ++i) {
                float acc = 0.0f;
                for (std::uint16_t c = 0; c < channels; ++c) {
                    const std::size_t s = i * channels + c;
                    if (format == 1 && bits == 16) {
                        std::int16_t v;
                        std::memcpy(&v, raw.data() + s * 2, 2);
                        acc += v / 32768.0f;
                    } else if (format == 3 && bits == 32) {
                        float v;
                        std::memcpy(&v, raw.data() + s * 4, 4);
                        acc += v;
                    } else {
                        return false;
                    }
                }
                out[i] = acc / channels;
            }
            sample_rate = static_cast<int>(rate);
            return true;
        } else {
            f.seekg(size + (size & 1), std::ios::cur);
        }
    }
    return false;
}

}  // namespace th::audio
