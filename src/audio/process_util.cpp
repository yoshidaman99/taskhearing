#include "audio/process_util.h"

#include <windows.h>
#include <tlhelp32.h>

#include <unordered_map>

namespace th::audio {

std::uint32_t find_root_process(const std::wstring& exe_name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    std::unordered_map<DWORD, DWORD> parent_of;  // pid -> parent pid, for matching processes
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        if (_wcsicmp(pe.szExeFile, exe_name.c_str()) == 0) parent_of[pe.th32ProcessID] = pe.th32ParentProcessID;
    CloseHandle(snap);
    for (const auto& [pid, parent] : parent_of)
        if (!parent_of.contains(parent)) return pid;
    return 0;
}

}  // namespace th::audio
