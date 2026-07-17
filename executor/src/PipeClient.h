#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <string>

// ─────────────────────────────────────────────────────────────────────────────
//  PipeClient  —  Sends Lua scripts to the injected payload
// ─────────────────────────────────────────────────────────────────────────────
namespace PipeClient
{
    static constexpr wchar_t PIPE_NAME[] = L"\\\\.\\pipe\\BekonExecutor";

    inline bool Send(const std::string& script) {
        HANDLE h = CreateFileW(
            PIPE_NAME, GENERIC_WRITE, 0,
            nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        bool ok = WriteFile(h, script.c_str(),
                            static_cast<DWORD>(script.size()), &written, nullptr);
        CloseHandle(h);
        return ok && written == static_cast<DWORD>(script.size());
    }

    inline bool IsReady() {
        HANDLE h = CreateFileW(
            PIPE_NAME, GENERIC_WRITE, 0,
            nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        CloseHandle(h);
        return true;
    }
}
