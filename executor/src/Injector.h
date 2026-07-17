#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <TlHelp32.h>
#include <winternl.h>
#include <string>
#include <vector>
#include <fstream>
#include <functional>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <algorithm>
#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
#endif

// ─────────────────────────────────────────────────────────────────────────────
//  True Manual-Map Injector  —  No LoadLibraryW, no module list entry
//  Technique:
//    1. Read DLL from disk into a local buffer
//    2. VirtualAllocEx SizeOfImage bytes in target (anywhere)
//    3. Write PE header + sections via WriteProcessMemory
//    4. Fix base relocations (IMAGE_BASE_RELOCATION delta patching)
//    5. Fix imports: resolve each function address from OUR process
//       (system DLLs share ASLR slide per-boot → same VA in all processes)
//    6. Erase PE header magic bytes (make memory look like heap)
//    7. Shellcode: calls DllMain(base, DLL_PROCESS_ATTACH, NULL)
//    8. Execute via NtCreateThreadEx with hide-from-debugger flag
//       (avoids CreateRemoteThread which Byfron monitors)
// ─────────────────────────────────────────────────────────────────────────────
namespace Injector
{

// ── Result codes ──────────────────────────────────────────────────────────────
enum class Result : int {
    OK = 0,
    ERR_DLL_NOT_FOUND,
    ERR_INVALID_PE,
    ERR_PROCESS_NOT_FOUND,
    ERR_OPEN_PROCESS,
    ERR_ALLOC,
    ERR_WRITE,
    ERR_THREAD,
    ERR_TIMEOUT,
    ERR_IMPORTS,
};

inline const char* ResultStr(Result r) {
    switch (r) {
    case Result::OK:                    return "OK";
    case Result::ERR_DLL_NOT_FOUND:     return "DLL file not found";
    case Result::ERR_INVALID_PE:        return "Not a valid 64-bit PE";
    case Result::ERR_PROCESS_NOT_FOUND: return "Roblox not running (join a game first)";
    case Result::ERR_OPEN_PROCESS:      return "OpenProcess failed — run as Admin";
    case Result::ERR_ALLOC:             return "VirtualAllocEx failed";
    case Result::ERR_WRITE:             return "WriteProcessMemory failed";
    case Result::ERR_THREAD:            return "NtCreateThreadEx failed — Byfron blocked";
    case Result::ERR_TIMEOUT:           return "Thread timeout";
    case Result::ERR_IMPORTS:           return "Import resolution failed";
    default:                            return "Unknown";
    }
}

using LogFn = std::function<void(const std::string&)>;

// ── Hex helpers ───────────────────────────────────────────────────────────────
static std::string ToHex(uint64_t v) {
    char b[24]; sprintf_s(b, "0x%llX", (unsigned long long)v); return b;
}
static std::string ToHex32(uint32_t v) {
    char b[16]; sprintf_s(b, "0x%X", v); return b;
}

// ── Wide→Narrow helper ────────────────────────────────────────────────────────
static std::string WStrToStr(const std::wstring& ws) {
    if (ws.empty()) return {};
    int sz = WideCharToMultiByte(CP_ACP, 0, ws.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (sz <= 0) return {};
    std::string s(sz - 1, '\0');
    WideCharToMultiByte(CP_ACP, 0, ws.c_str(), -1, &s[0], sz, nullptr, nullptr);
    return s;
}

// ── NtCreateThreadEx (undocumented — avoids CreateRemoteThread hooks) ─────────
// Flag 0x4 = THREAD_CREATE_FLAGS_HIDE_FROM_DEBUGGER (hides thread from Byfron)
using NtCreateThreadEx_t = NTSTATUS(NTAPI*)(
    PHANDLE             ThreadHandle,
    ACCESS_MASK         DesiredAccess,
    PVOID               ObjectAttributes,
    HANDLE              ProcessHandle,
    PVOID               StartRoutine,
    PVOID               Argument,
    ULONG               CreateFlags,
    SIZE_T              ZeroBits,
    SIZE_T              StackSize,
    SIZE_T              MaximumStackSize,
    PVOID               AttributeList
);

// ── GetPID ────────────────────────────────────────────────────────────────────
static DWORD GetPID(const wchar_t* name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe = { sizeof(pe) };
    DWORD pid = 0;
    if (Process32FirstW(snap, &pe))
        do { if (_wcsicmp(pe.szExeFile, name) == 0) { pid = pe.th32ProcessID; break; } }
        while (Process32NextW(snap, &pe));
    CloseHandle(snap);
    return pid;
}

// ─────────────────────────────────────────────────────────────────────────────
//  ManualMap — true PE manual mapping
// ─────────────────────────────────────────────────────────────────────────────
static Result ManualMap(
    const std::wstring& dllPath,
    const wchar_t*      target  = L"RobloxPlayerBeta.exe",
    LogFn               log     = nullptr)
{
    auto L = [&](const std::string& m) { if (log) log(m); };

    // ── 1. Read DLL file ──────────────────────────────────────────────────────
    if (GetFileAttributesW(dllPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        L("DLL not found: " + WStrToStr(dllPath));
        return Result::ERR_DLL_NOT_FOUND;
    }
    std::ifstream f(dllPath, std::ios::binary | std::ios::ate);
    if (!f) { L("Cannot open DLL file"); return Result::ERR_DLL_NOT_FOUND; }
    size_t fileSize = (size_t)f.tellg();
    f.seekg(0);
    std::vector<BYTE> fileData(fileSize);
    f.read(reinterpret_cast<char*>(fileData.data()), fileSize);
    f.close();

    // ── 2. Parse PE headers ───────────────────────────────────────────────────
    auto* dosHdr = reinterpret_cast<IMAGE_DOS_HEADER*>(fileData.data());
    if (dosHdr->e_magic != IMAGE_DOS_SIGNATURE) {
        L("Bad DOS signature"); return Result::ERR_INVALID_PE;
    }
    auto* ntHdr = reinterpret_cast<IMAGE_NT_HEADERS64*>(fileData.data() + dosHdr->e_lfanew);
    if (ntHdr->Signature != IMAGE_NT_SIGNATURE) {
        L("Bad NT signature"); return Result::ERR_INVALID_PE;
    }
    if (ntHdr->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64) {
        L("Not a 64-bit PE"); return Result::ERR_INVALID_PE;
    }

    DWORD   sizeOfImage  = ntHdr->OptionalHeader.SizeOfImage;
    DWORD   sizeOfHdrs   = ntHdr->OptionalHeader.SizeOfHeaders;
    ULONGLONG prefBase   = ntHdr->OptionalHeader.ImageBase;
    L("PE parsed  SizeOfImage=" + ToHex32(sizeOfImage));

    // ── 3. Find target process ────────────────────────────────────────────────
    DWORD pid = GetPID(target);
    if (!pid) {
        L("Target process not found — join a game first");
        return Result::ERR_PROCESS_NOT_FOUND;
    }
    L("Target PID: " + std::to_string(pid));

    HANDLE hProc = OpenProcess(
        PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION | PROCESS_VM_OPERATION |
        PROCESS_VM_READ | PROCESS_VM_WRITE,
        FALSE, pid);
    if (!hProc) {
        L("OpenProcess failed  error=" + std::to_string(GetLastError()) + " (run as Admin)");
        return Result::ERR_OPEN_PROCESS;
    }

    // ── 4. Allocate memory in target ──────────────────────────────────────────
    // Try preferred base first (avoids relocation patching)
    LPVOID remoteBase = VirtualAllocEx(hProc,
        reinterpret_cast<LPVOID>(prefBase), sizeOfImage,
        MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!remoteBase) {
        // Preferred base taken — allocate anywhere
        remoteBase = VirtualAllocEx(hProc, nullptr, sizeOfImage,
            MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    }
    if (!remoteBase) {
        CloseHandle(hProc);
        L("VirtualAllocEx failed  error=" + std::to_string(GetLastError()));
        return Result::ERR_ALLOC;
    }
    L("Allocated " + ToHex32(sizeOfImage) + " bytes at " + ToHex((uint64_t)remoteBase));

    // ── 5. Write PE header ────────────────────────────────────────────────────
    SIZE_T written = 0;
    if (!WriteProcessMemory(hProc, remoteBase, fileData.data(), sizeOfHdrs, &written)) {
        VirtualFreeEx(hProc, remoteBase, 0, MEM_RELEASE);
        CloseHandle(hProc);
        L("WriteProcessMemory (headers) failed");
        return Result::ERR_WRITE;
    }

    // ── 6. Write sections ─────────────────────────────────────────────────────
    auto* secHdr = IMAGE_FIRST_SECTION(ntHdr);
    WORD  numSec = ntHdr->FileHeader.NumberOfSections;
    for (WORD i = 0; i < numSec; ++i) {
        if (!secHdr[i].SizeOfRawData) continue;
        LPVOID dst = reinterpret_cast<LPVOID>(
            reinterpret_cast<BYTE*>(remoteBase) + secHdr[i].VirtualAddress);
        BYTE* src = fileData.data() + secHdr[i].PointerToRawData;
        if (!WriteProcessMemory(hProc, dst, src, secHdr[i].SizeOfRawData, &written)) {
            VirtualFreeEx(hProc, remoteBase, 0, MEM_RELEASE);
            CloseHandle(hProc);
            char sname[9] = {}; memcpy(sname, secHdr[i].Name, 8);
            L("WriteProcessMemory (section " + std::string(sname) + ") failed");
            return Result::ERR_WRITE;
        }
    }
    L("Sections written (" + std::to_string(numSec) + " sections)");

    // ── 7. Fix base relocations ───────────────────────────────────────────────
    INT64 delta = reinterpret_cast<INT64>(remoteBase) - static_cast<INT64>(prefBase);
    if (delta != 0) {
        L("Relocating (delta=" + ToHex((uint64_t)delta) + ")");
        auto& relocDir = ntHdr->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
        if (relocDir.VirtualAddress && relocDir.Size) {
            // Read relocation table from our local copy and patch it in target
            DWORD relocOffset = 0;
            while (relocOffset < relocDir.Size) {
                auto* block = reinterpret_cast<IMAGE_BASE_RELOCATION*>(
                    fileData.data() + relocDir.VirtualAddress + relocOffset);
                if (!block->SizeOfBlock || !block->VirtualAddress) break;
                DWORD entryCount = (block->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / sizeof(WORD);
                auto* entries = reinterpret_cast<WORD*>(block + 1);

                // Read current values from target, patch, write back
                LPVOID blockBase = reinterpret_cast<LPVOID>(
                    reinterpret_cast<BYTE*>(remoteBase) + block->VirtualAddress);

                // Read the whole block from target into a local buffer
                std::vector<BYTE> pageBuf(0x1000, 0);
                ReadProcessMemory(hProc, blockBase, pageBuf.data(), pageBuf.size(), nullptr);

                for (DWORD e = 0; e < entryCount; ++e) {
                    WORD type   = entries[e] >> 12;
                    WORD offset = entries[e] & 0x0FFF;
                    if (type == IMAGE_REL_BASED_DIR64) {
                        auto* patchAddr = reinterpret_cast<ULONGLONG*>(pageBuf.data() + offset);
                        *patchAddr += static_cast<ULONGLONG>(delta);
                    }
                }
                WriteProcessMemory(hProc, blockBase, pageBuf.data(), pageBuf.size(), nullptr);
                relocOffset += block->SizeOfBlock;
            }
        }
    }

    // ── 8. Fix imports ────────────────────────────────────────────────────────
    // System DLLs load at same VA in all processes (shared ASLR per boot)
    // We resolve function addresses in OUR process and write them to the IAT in target
    auto& importDir = ntHdr->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (importDir.VirtualAddress && importDir.Size) {
        auto* impDesc = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(
            fileData.data() + importDir.VirtualAddress);

        while (impDesc->Name) {
            const char* modName = reinterpret_cast<const char*>(
                fileData.data() + impDesc->Name);
            HMODULE hMod = LoadLibraryA(modName);
            if (!hMod) {
                L("Import: failed to load " + std::string(modName));
                ++impDesc;
                continue;
            }

            auto* origThunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(
                fileData.data() + (impDesc->OriginalFirstThunk
                    ? impDesc->OriginalFirstThunk : impDesc->FirstThunk));
            auto* iatThunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(
                fileData.data() + impDesc->FirstThunk);

            LPVOID iatInTarget = reinterpret_cast<LPVOID>(
                reinterpret_cast<BYTE*>(remoteBase) + impDesc->FirstThunk);

            std::vector<ULONGLONG> resolvedFuncs;
            for (; origThunk->u1.AddressOfData; ++origThunk, ++iatThunk) {
                FARPROC fn = nullptr;
                if (origThunk->u1.Ordinal & IMAGE_ORDINAL_FLAG64) {
                    // Import by ordinal
                    fn = GetProcAddress(hMod, MAKEINTRESOURCEA(IMAGE_ORDINAL64(origThunk->u1.Ordinal)));
                } else {
                    auto* ibn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(
                        fileData.data() + origThunk->u1.AddressOfData);
                    fn = GetProcAddress(hMod, ibn->Name);
                    if (!fn) {
                        L("Import: " + std::string(modName) + "!" + std::string(ibn->Name) + " not found");
                    }
                }
                resolvedFuncs.push_back(reinterpret_cast<ULONGLONG>(fn));
            }

            // Write resolved addresses to IAT in target process
            if (!resolvedFuncs.empty()) {
                WriteProcessMemory(hProc, iatInTarget,
                    resolvedFuncs.data(),
                    resolvedFuncs.size() * sizeof(ULONGLONG),
                    &written);
            }
            ++impDesc;
        }
        L("Imports resolved");
    }

    // ── 9. Erase PE header magic (make memory look like heap) ─────────────────
    // Zero out MZ signature and PE signature — scanner can't identify it as a PE
    BYTE zeros[16] = {};
    WriteProcessMemory(hProc, remoteBase, zeros, sizeof(zeros), &written);
    L("PE header erased (anti-scan)");

    // ── 10. Shellcode: calls DllMain(base, DLL_PROCESS_ATTACH, NULL) ──────────
    // x64 shellcode:
    //   sub  rsp, 28h          ; shadow space
    //   mov  rcx, <ImageBase>  ; arg1 = HINSTANCE
    //   mov  rdx, 1            ; arg2 = DLL_PROCESS_ATTACH
    //   xor  r8, r8            ; arg3 = NULL
    //   mov  rax, <DllMain>    ; DllMain address in target
    //   call rax
    //   add  rsp, 28h
    //   ret

    // Find DllMain VA in target (it's at OptionalHeader.AddressOfEntryPoint)
    ULONGLONG dllMainVA = reinterpret_cast<ULONGLONG>(remoteBase)
                        + ntHdr->OptionalHeader.AddressOfEntryPoint;
    ULONGLONG imageBaseVA = reinterpret_cast<ULONGLONG>(remoteBase);

    BYTE shellcode[] = {
        0x48, 0x83, 0xEC, 0x28,                         // sub  rsp, 28h
        0x48, 0xB9, 0,0,0,0,0,0,0,0,                    // mov  rcx, imageBase (8 bytes)
        0x48, 0xC7, 0xC2, 0x01, 0x00, 0x00, 0x00,       // mov  rdx, 1
        0x4D, 0x33, 0xC0,                                // xor  r8, r8
        0x48, 0xB8, 0,0,0,0,0,0,0,0,                    // mov  rax, dllMain (8 bytes)
        0xFF, 0xD0,                                      // call rax
        0x48, 0x83, 0xC4, 0x28,                         // add  rsp, 28h
        0xC3                                             // ret
    };
    memcpy(shellcode + 6,  &imageBaseVA, 8);
    memcpy(shellcode + 27, &dllMainVA,   8);

    // Allocate and write shellcode
    LPVOID remoteShell = VirtualAllocEx(hProc, nullptr, sizeof(shellcode),
        MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!remoteShell) {
        VirtualFreeEx(hProc, remoteBase, 0, MEM_RELEASE);
        CloseHandle(hProc);
        L("VirtualAllocEx (shellcode) failed");
        return Result::ERR_ALLOC;
    }
    WriteProcessMemory(hProc, remoteShell, shellcode, sizeof(shellcode), &written);
    L("DllMain shellcode written at " + ToHex((uint64_t)remoteShell));

    // ── 11. Execute via NtCreateThreadEx (hidden from debugger) ───────────────
    // Load NtCreateThreadEx from ntdll dynamically
    HMODULE hNtdll = GetModuleHandleW(L"ntdll.dll");
    auto NtCreateThreadEx_fn = reinterpret_cast<NtCreateThreadEx_t>(
        GetProcAddress(hNtdll, "NtCreateThreadEx"));

    HANDLE hThread = nullptr;
    NTSTATUS status = (NTSTATUS)0xC0000002L; // STATUS_NOT_IMPLEMENTED

    if (NtCreateThreadEx_fn) {
        status = NtCreateThreadEx_fn(
            &hThread,
            THREAD_ALL_ACCESS,
            nullptr,
            hProc,
            remoteShell,
            nullptr,
            0x4,        // THREAD_CREATE_FLAGS_HIDE_FROM_DEBUGGER
            0, 0, 0,
            nullptr
        );
        if (NT_SUCCESS(status)) L("Thread created via NtCreateThreadEx (stealth)");
    }

    // Fallback: CreateRemoteThread if NtCreateThreadEx failed
    if (!hThread || !NT_SUCCESS(status)) {
        L("NtCreateThreadEx failed (status=" + ToHex32((DWORD)status) + ") — falling back to CreateRemoteThread");
        hThread = CreateRemoteThread(hProc, nullptr, 0,
            reinterpret_cast<LPTHREAD_START_ROUTINE>(remoteShell),
            nullptr, 0, nullptr);
    }

    if (!hThread) {
        VirtualFreeEx(hProc, remoteShell, 0, MEM_RELEASE);
        VirtualFreeEx(hProc, remoteBase,  0, MEM_RELEASE);
        CloseHandle(hProc);
        L("Thread creation failed  error=" + std::to_string(GetLastError()));
        return Result::ERR_THREAD;
    }

    // Wait for DllMain shellcode to finish (max 15s)
    DWORD waitRes = WaitForSingleObject(hThread, 15000);
    CloseHandle(hThread);
    VirtualFreeEx(hProc, remoteShell, 0, MEM_RELEASE);
    CloseHandle(hProc);

    if (waitRes == WAIT_TIMEOUT) {
        L("Thread timeout — DllMain took too long");
        return Result::ERR_TIMEOUT;
    }

    L("Injection thread completed — DllMain ran");
    return Result::OK;
}

} // namespace Injector
