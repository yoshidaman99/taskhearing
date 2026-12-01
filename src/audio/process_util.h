#pragma once
#include <cstdint>
#include <string>

namespace th::audio {

// Finds the top-level process for an exe name (e.g. L"brave.exe"): a running instance whose parent
// is not the same exe. Capturing that process's tree gets audio from all its child processes
// (browsers play audio from a separate utility process). Returns 0 if not running.
std::uint32_t find_root_process(const std::wstring& exe_name);

}  // namespace th::audio
