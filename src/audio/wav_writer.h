#pragma once
#include <filesystem>
#include <vector>

namespace th::audio {

// Writes mono 16-bit PCM WAV. Returns false on I/O error.
bool write_wav_pcm16(const std::filesystem::path& path, const float* samples, std::size_t n, int sample_rate);

// Reads a mono or stereo 16-bit / 32-bit-float WAV into mono float. Returns false if unsupported.
bool read_wav_mono(const std::filesystem::path& path, std::vector<float>& out, int& sample_rate);

}  // namespace th::audio
