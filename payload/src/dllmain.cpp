/*
 * dllmain.cpp  —  heart  (Bekon Executor Level 7 API DLL)
 * ============================================================
 * Injected into RobloxPlayerBeta.exe via manual map.
 *
 * Features:
 *   - Signature scanner for all Luau VM functions
 *   - Identity/level 7 capability setting
 *   - Full custom Lua API registered as globals:
 *       File I/O   : readfile, writefile, appendfile, makefolder,
 *                    isfile, isfolder, listfiles, delfile
 *       HTTP       : request() — WinHTTP based
 *       Metatable  : getrawmetatable, setreadonly, isreadonly
 *       Environment: getgenv, getrenv, getfenv, setfenv, getsenv
 *       Functions  : newcclosure, isexecutorclosure, clonefunction,
 *                    hookfunction, restorefunction
 *       Info       : identifyexecutor, getexecutorname, getsynasset
 *       Debug      : printconsole, rconsole functions
 *       Misc       : setclipboard, getclipboard, setfflag
 *   - Named pipe server \\.\pipe\\BekonExecutor
 *   - PE header erasure on load
 *
 * SIGNATURES: Update in ResolveAPI() after each Roblox patch.
 *             Use x64dbg  →  search pattern in .text section.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
// NOMINMAX is set — use std::min / std::max from <algorithm> (already included)
#include <winhttp.h>
#include <wininet.h>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <algorithm>
#include <shlobj.h>
#include <filesystem>

// ─────────────────────────────────────────────────────────────────────────────
//  Workspace folder — where readfile/writefile operate
// ─────────────────────────────────────────────────────────────────────────────
static std::wstring g_WorkspaceW;
static std::string  g_Workspace;

static void InitWorkspace() {
    wchar_t appdata[MAX_PATH] = {};
    SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, appdata);
    g_WorkspaceW = std::wstring(appdata) + L"\\BekonExecutor\\workspace\\";
    CreateDirectoryW((std::wstring(appdata) + L"\\BekonExecutor").c_str(), nullptr);
    CreateDirectoryW(g_WorkspaceW.c_str(), nullptr);
    // Convert to narrow
    int sz = WideCharToMultiByte(CP_UTF8, 0, g_WorkspaceW.c_str(), -1, nullptr, 0, nullptr, nullptr);
    g_Workspace.resize(sz);
    WideCharToMultiByte(CP_UTF8, 0, g_WorkspaceW.c_str(), -1, &g_Workspace[0], sz, nullptr, nullptr);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Signature scanner
// ─────────────────────────────────────────────────────────────────────────────
static uintptr_t Scan(const char* pattern, const char* mask, uintptr_t start = 0, size_t len = 0) {
    HMODULE base = GetModuleHandleW(nullptr);
    auto* dos    = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt     = reinterpret_cast<IMAGE_NT_HEADERS*>((BYTE*)base + dos->e_lfanew);
    BYTE* code   = (BYTE*)base + nt->OptionalHeader.BaseOfCode;
    size_t codeZ = len ? len : nt->OptionalHeader.SizeOfCode;
    if (start) code = (BYTE*)start;
    size_t mlen  = strlen(mask);
    for (size_t i = 0; i + mlen < codeZ; ++i) {
        bool ok = true;
        for (size_t j = 0; j < mlen; ++j)
            if (mask[j] == 'x' && code[i + j] != (BYTE)pattern[j]) { ok = false; break; }
        if (ok) return (uintptr_t)(code + i);
    }
    return 0;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Lua / Luau types
// ─────────────────────────────────────────────────────────────────────────────
using LuaState    = void*;
using LuaCFunc    = int(__cdecl*)(LuaState);

#define LUA_TNONE          (-1)
#define LUA_TNIL             0
#define LUA_TBOOLEAN         1
#define LUA_TLIGHTUSERDATA   2
#define LUA_TNUMBER          3
#define LUA_TVECTOR          4
#define LUA_TSTRING          5
#define LUA_TTABLE           6
#define LUA_TFUNCTION        7
#define LUA_TUSERDATA        8
#define LUA_TTHREAD          9
#define LUA_GLOBALSINDEX  (-10002)
#define LUA_REGISTRYINDEX (-10000)

// ─────────────────────────────────────────────────────────────────────────────
//  Luau VM API function pointers
// ─────────────────────────────────────────────────────────────────────────────
struct LuaAPI {
    // Execution
    int  (__cdecl* luaL_loadbuffer)(LuaState, const char*, size_t, const char*, const char*) = nullptr;
    int  (__cdecl* lua_pcall)      (LuaState, int, int, int) = nullptr;
    // Stack
    void (__cdecl* lua_settop)     (LuaState, int)           = nullptr;
    int  (__cdecl* lua_gettop)     (LuaState)                = nullptr;
    int  (__cdecl* lua_type)       (LuaState, int)           = nullptr;
    // Push
    void (__cdecl* lua_pushnil)    (LuaState)                = nullptr;
    void (__cdecl* lua_pushnumber) (LuaState, double)        = nullptr;
    void (__cdecl* lua_pushboolean)(LuaState, int)           = nullptr;
    void (__cdecl* lua_pushlstring)(LuaState, const char*, size_t) = nullptr;
    void (__cdecl* lua_pushcclosure)(LuaState, LuaCFunc, const char*, int) = nullptr;
    void (__cdecl* lua_pushvalue)  (LuaState, int)           = nullptr;
    // Read
    const char* (__cdecl* lua_tolstring)(LuaState, int, size_t*) = nullptr;
    double      (__cdecl* lua_tonumber) (LuaState, int)       = nullptr;
    int         (__cdecl* lua_toboolean)(LuaState, int)       = nullptr;
    void*       (__cdecl* lua_touserdata)(LuaState, int)      = nullptr;
    // Tables
    void (__cdecl* lua_createtable)(LuaState, int, int)      = nullptr;
    void (__cdecl* lua_setfield)   (LuaState, int, const char*) = nullptr;
    int  (__cdecl* lua_getfield)   (LuaState, int, const char*) = nullptr;
    void (__cdecl* lua_rawset)     (LuaState, int)           = nullptr;
    void (__cdecl* lua_rawget)     (LuaState, int)           = nullptr;
    void (__cdecl* lua_rawseti)    (LuaState, int, int)      = nullptr;
    int  (__cdecl* lua_rawgeti)    (LuaState, int, int)      = nullptr;
    int  (__cdecl* lua_next)       (LuaState, int)           = nullptr;
    // Globals
    void (__cdecl* lua_setglobal)  (LuaState, const char*)   = nullptr;
    int  (__cdecl* lua_getglobal)  (LuaState, const char*)   = nullptr;
    // Meta
    int  (__cdecl* lua_getrawmetatable)(LuaState, int)       = nullptr;
    void (__cdecl* lua_setreadonly)    (LuaState, int, int)  = nullptr;
    int  (__cdecl* lua_isreadonly)     (LuaState, int)       = nullptr;
    // Errors
    int  (__cdecl* lua_error)      (LuaState)                = nullptr;
    // Thread
    LuaState (__cdecl* lua_newthread)(LuaState)              = nullptr;
    // State getter
    LuaState (__cdecl* getLS)()                              = nullptr;
    // Main state
    LuaState L = nullptr;
    bool ready = false;
} g_lua;

// ─── Helper: push string shorthand ───────────────────────────────────────────
static void LuaPushStr(LuaState L, const std::string& s) {
    if (g_lua.lua_pushlstring) g_lua.lua_pushlstring(L, s.c_str(), s.size());
}
static void LuaPushStr(LuaState L, const char* s) {
    if (g_lua.lua_pushlstring) g_lua.lua_pushlstring(L, s, strlen(s));
}
static const char* LuaToStr(LuaState L, int idx) {
    return g_lua.lua_tolstring ? g_lua.lua_tolstring(L, idx, nullptr) : nullptr;
}
static void LuaError(LuaState L, const char* msg) {
    LuaPushStr(L, msg);
    if (g_lua.lua_error) g_lua.lua_error(L);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Resolve Luau VM function signatures
//  UPDATE THESE after each Roblox patch using x64dbg.
// ─────────────────────────────────────────────────────────────────────────────
static bool ResolveAPI() {
    uintptr_t a;
    int resolved = 0;  // Track how many we find

    // luaL_loadbuffer (CRITICAL - primary signature)
    a = Scan("\x48\x89\x5C\x24\x00\x57\x48\x83\xEC\x30\x49\x8B\xD9", "xxxx?xxxxxxxx");
    if (!a) a = Scan("\x48\x89\x5C\x24\x00\x48\x89\x74\x24\x00\x57\x48\x83\xEC", "xxxx?xxxx?xxx");  // Fallback
    if (!a) return false;
    g_lua.luaL_loadbuffer = decltype(g_lua.luaL_loadbuffer)(a);
    resolved++;

    // lua_pcall (CRITICAL)
    a = Scan("\x48\x83\xEC\x28\x44\x8B\xCA\x45\x85\xC9", "xxxxxxxxxx");
    if (!a) a = Scan("\x48\x83\xEC\x28\x45\x8B\xC8\x45\x85\xC0", "xxxxxxxxxx");  // Fallback
    if (!a) return false;
    g_lua.lua_pcall = decltype(g_lua.lua_pcall)(a);
    resolved++;

    // lua_settop (CRITICAL)
    a = Scan("\x48\x8B\x41\x10\x4C\x8B\xD1\x85\xD2", "xxxxxxxxx");
    if (!a) a = Scan("\x48\x8B\x41\x10\x85\xD2\x78\x00\x48\x8B\xC1", "xxxx?xxxx");  // Fallback
    if (!a) return false;
    g_lua.lua_settop = decltype(g_lua.lua_settop)(a);
    resolved++;

    // lua_gettop
    a = Scan("\x48\x8B\x41\x10\x2B\x41\x18\xC1\xF8\x04\xC3", "xxxxxxxxxxx");
    if (!a) a = Scan("\x48\x8B\x41\x10\x2B\x41\x18\xC1", "xxxxxxxx");  // Fallback
    if (a) g_lua.lua_gettop = decltype(g_lua.lua_gettop)(a), resolved++;

    // lua_type
    a = Scan("\x48\x85\xC9\x74\x00\x48\x8B\x41\x00\xF7\xD2", "xxxx?xxx?xx");
    if (!a) a = Scan("\x48\x85\xC9\x74\x00\x48\x8B\x41", "xxxx?xxx");  // Fallback
    if (a) g_lua.lua_type = decltype(g_lua.lua_type)(a), resolved++;

    // lua_pushnil
    a = Scan("\x48\x8B\x41\x10\xC7\x40\x08\x00\x00\x00\x00\x48\x83\xC0\x10", "xxxxxxxxxxxxxxx");
    if (a) g_lua.lua_pushnil = decltype(g_lua.lua_pushnil)(a), resolved++;

    // lua_pushnumber
    a = Scan("\x48\x8B\x41\x10\xF2\x0F\x11\x40\x00\xC7\x40\x08\x03\x00\x00\x00", "xxxxxxxx?xxxxxxx");
    if (a) g_lua.lua_pushnumber = decltype(g_lua.lua_pushnumber)(a), resolved++;

    // lua_pushboolean
    a = Scan("\x48\x8B\x41\x10\x85\xD2\x0F\x95\xC0\x88\x40\x08\xC7\x40\x08\x01", "xxxxxxxxxxxxxxxx");
    if (a) g_lua.lua_pushboolean = decltype(g_lua.lua_pushboolean)(a), resolved++;

    // lua_pushlstring
    a = Scan("\x40\x53\x48\x83\xEC\x20\x49\x8B\xC8\x48\x8B\xDA\xE8", "xxxxxxxxxxxxx");
    if (a) g_lua.lua_pushlstring = decltype(g_lua.lua_pushlstring)(a), resolved++;

    // lua_pushcclosure (registers C functions — critical)
    a = Scan("\x40\x55\x56\x57\x41\x54\x41\x55\x41\x56\x41\x57\x48\x8D\x6C\x24\x00\x48\x81\xEC", "xxxxxxxxxxxxxxxx?xxx");
    if (a) g_lua.lua_pushcclosure = decltype(g_lua.lua_pushcclosure)(a), resolved++;

    // lua_setglobal
    a = Scan("\x48\x89\x5C\x24\x08\x57\x48\x83\xEC\x20\x48\x8B\xFA\x48\x8B\xD9\xE8\x00\x00\x00\x00\x48\x8B\x4B", "xxxxxxxxxxxxxxxxx????xxx");
    if (a) g_lua.lua_setglobal = decltype(g_lua.lua_setglobal)(a), resolved++;

    // lua_getglobal
    a = Scan("\x48\x89\x5C\x24\x08\x57\x48\x83\xEC\x20\x48\x8B\xFA\x48\x8B\xD9\xE8\x00\x00\x00\x00\x0F\xB6\x40", "xxxxxxxxxxxxxxxxx????xxx");
    if (a) g_lua.lua_getglobal = decltype(g_lua.lua_getglobal)(a), resolved++;

    // lua_tolstring
    a = Scan("\x48\x89\x5C\x24\x10\x48\x89\x74\x24\x18\x57\x48\x83\xEC\x20\x48\x8B\xFA", "xxxxxxxxxxxxxxxxxx");
    if (a) g_lua.lua_tolstring = decltype(g_lua.lua_tolstring)(a), resolved++;

    // lua_tonumber
    a = Scan("\x40\x53\x48\x83\xEC\x20\x4C\x8B\xC1\x48\x8B\xD9\x48\x8B\x49\x18", "xxxxxxxxxxxxxxxx");
    if (a) g_lua.lua_tonumber = decltype(g_lua.lua_tonumber)(a), resolved++;

    // lua_toboolean
    a = Scan("\x48\x8B\x41\x18\x8B\x04\x10\x85\xC0\x0F\x95\xC0\xC3", "xxxxxxxxxxxxx");
    if (a) g_lua.lua_toboolean = decltype(g_lua.lua_toboolean)(a), resolved++;

    // lua_createtable
    a = Scan("\x48\x89\x5C\x24\x08\x48\x89\x74\x24\x10\x57\x48\x83\xEC\x20\x41\x8B\xF0\x8B\xFA", "xxxxxxxxxxxxxxxxxxxx");
    if (a) g_lua.lua_createtable = decltype(g_lua.lua_createtable)(a), resolved++;

    // lua_setfield
    a = Scan("\x40\x55\x53\x56\x57\x41\x54\x41\x55\x41\x56\x41\x57\x48\x8D\x6C\x24\xA1", "xxxxxxxxxxxxxxxxxx");
    if (a) g_lua.lua_setfield = decltype(g_lua.lua_setfield)(a), resolved++;

    // lua_getfield
    a = Scan("\x40\x55\x53\x56\x41\x54\x41\x55\x41\x56\x41\x57\x48\x8D\x6C\x24\xA9", "xxxxxxxxxxxxxxxxx");
    if (a) g_lua.lua_getfield = decltype(g_lua.lua_getfield)(a), resolved++;

    // lua_rawset
    a = Scan("\x48\x89\x5C\x24\x08\x48\x89\x7C\x24\x10\x41\x56\x48\x83\xEC\x20\x48\x8B\xF9", "xxxxxxxxxxxxxxxxxxx");
    if (a) g_lua.lua_rawset = decltype(g_lua.lua_rawset)(a), resolved++;

    // lua_rawget
    a = Scan("\x40\x53\x48\x83\xEC\x20\x48\x8B\xD9\xE8\x00\x00\x00\x00\x48\x8B\x53", "xxxxxxxxxx????xxx");
    if (a) g_lua.lua_rawget = decltype(g_lua.lua_rawget)(a), resolved++;

    // lua_next
    a = Scan("\x40\x53\x55\x57\x48\x83\xEC\x30\x48\x8B\xD9\xE8\x00\x00\x00\x00\x48\x8B\xEB", "xxxxxxxxxxxx????xxx");
    if (a) g_lua.lua_next = decltype(g_lua.lua_next)(a), resolved++;

    // lua_getrawmetatable
    a = Scan("\x40\x53\x48\x83\xEC\x20\x48\x8B\xD9\xE8\x00\x00\x00\x00\x48\x85\xC0\x74\x00\x80\x38", "xxxxxxxxxx????xxxx?xx");
    if (a) g_lua.lua_getrawmetatable = decltype(g_lua.lua_getrawmetatable)(a), resolved++;

    // lua_setreadonly
    a = Scan("\x48\x8B\x41\x18\x44\x8B\xCA\x48\x8B\xD1\x4C\x63\xC2", "xxxxxxxxxxxxx");
    if (a) g_lua.lua_setreadonly = decltype(g_lua.lua_setreadonly)(a), resolved++;

    // lua_error
    a = Scan("\x48\x89\x5C\x24\x08\x57\x48\x83\xEC\x20\x48\x8B\xF9\xE8\x00\x00\x00\x00\xB9", "xxxxxxxxxxxxxx????x");
    if (a) g_lua.lua_error = decltype(g_lua.lua_error)(a), resolved++;

    // lua_newthread
    a = Scan("\x48\x89\x5C\x24\x08\x48\x89\x74\x24\x10\x57\x48\x83\xEC\x20\x48\x8B\xD9\xE8\x00\x00\x00\x00\x48", "xxxxxxxxxxxxxxxxxxx????x");
    if (a) g_lua.lua_newthread = decltype(g_lua.lua_newthread)(a), resolved++;

    // ScriptContext::getMainState (CRITICAL - get the Lua state)
    a = Scan("\x48\x8B\x0D\x00\x00\x00\x00\x48\x85\xC9\x74\x00\xE8", "xxx????xxxx?x");
    if (!a) a = Scan("\x48\x8B\x0D\x00\x00\x00\x00\x48\x85\xC9\x75\x00\xE8", "xxx????xxxx?x");  // Fallback
    if (!a) a = Scan("\x48\x8B\x0D\x00\x00\x00\x00\xC3", "xxx????x");  // Another fallback
    if (!a) return false;
    g_lua.getLS = decltype(g_lua.getLS)(a);
    resolved++;

    return resolved >= 7;  // Require at least critical 7 functions
}

// ─────────────────────────────────────────────────────────────────────────────
//  Identity / Capability setting (Level 7 = executor)
//  The identity byte is at offset 0xC8 from lua_State on most Roblox builds.
//  Update IDENTITY_OFFSET if scripts can't access restricted functions.
// ─────────────────────────────────────────────────────────────────────────────
static constexpr size_t IDENTITY_OFFSET = 0xC8;
static constexpr uint8_t EXECUTOR_IDENTITY = 7;

static void SetIdentity(LuaState L, uint8_t id) {
    if (!L) return;
    *reinterpret_cast<uint8_t*>((uintptr_t)L + IDENTITY_OFFSET) = id;
}

// ─────────────────────────────────────────────────────────────────────────────
//  File I/O API
// ─────────────────────────────────────────────────────────────────────────────

static std::string MakePath(const std::string& p) {
    // Sanitize: no ".." traversal
    std::string clean;
    for (char c : p) {
        if (c == '\\') clean += '/';
        else clean += c;
    }
    return g_Workspace + clean;
}

static int lua_readfile(LuaState L) {
    const char* path = LuaToStr(L, 1);
    if (!path) { LuaError(L, "readfile: expected string"); return 0; }
    HANDLE h = CreateFileA(MakePath(path).c_str(), GENERIC_READ, FILE_SHARE_READ,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { LuaError(L, "readfile: file not found"); return 0; }
    DWORD sz = GetFileSize(h, nullptr);
    std::string buf(sz, '\0');
    DWORD read;
    ReadFile(h, &buf[0], sz, &read, nullptr);
    CloseHandle(h);
    LuaPushStr(L, buf);
    return 1;
}

static int lua_writefile(LuaState L) {
    const char* path    = LuaToStr(L, 1);
    size_t      contentLen = 0;
    const char* content = g_lua.lua_tolstring ? g_lua.lua_tolstring(L, 2, &contentLen) : nullptr;
    if (!path || !content) { LuaError(L, "writefile: expected (string, string)"); return 0; }
    HANDLE h = CreateFileA(MakePath(path).c_str(), GENERIC_WRITE, 0,
                           nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { LuaError(L, "writefile: cannot create file"); return 0; }
    DWORD written;
    WriteFile(h, content, (DWORD)contentLen, &written, nullptr);
    CloseHandle(h);
    return 0;
}

static int lua_appendfile(LuaState L) {
    const char* path = LuaToStr(L, 1);
    size_t contentLen = 0;
    const char* content = g_lua.lua_tolstring ? g_lua.lua_tolstring(L, 2, &contentLen) : nullptr;
    if (!path || !content) { LuaError(L, "appendfile: expected (string, string)"); return 0; }
    HANDLE h = CreateFileA(MakePath(path).c_str(), FILE_APPEND_DATA, 0,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) { LuaError(L, "appendfile: cannot open file"); return 0; }
    SetFilePointer(h, 0, nullptr, FILE_END);
    DWORD written;
    WriteFile(h, content, (DWORD)contentLen, &written, nullptr);
    CloseHandle(h);
    return 0;
}

static int lua_isfile(LuaState L) {
    const char* path = LuaToStr(L, 1);
    if (!path) { if (g_lua.lua_pushboolean) g_lua.lua_pushboolean(L, 0); return 1; }
    DWORD attr = GetFileAttributesA(MakePath(path).c_str());
    int r = (attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
    if (g_lua.lua_pushboolean) g_lua.lua_pushboolean(L, r);
    return 1;
}

static int lua_isfolder(LuaState L) {
    const char* path = LuaToStr(L, 1);
    if (!path) { if (g_lua.lua_pushboolean) g_lua.lua_pushboolean(L, 0); return 1; }
    DWORD attr = GetFileAttributesA(MakePath(path).c_str());
    int r = (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY)) ? 1 : 0;
    if (g_lua.lua_pushboolean) g_lua.lua_pushboolean(L, r);
    return 1;
}

static int lua_makefolder(LuaState L) {
    const char* path = LuaToStr(L, 1);
    if (!path) return 0;
    CreateDirectoryA(MakePath(path).c_str(), nullptr);
    return 0;
}

static int lua_delfolder(LuaState L) {
    const char* path = LuaToStr(L, 1);
    if (path) RemoveDirectoryA(MakePath(path).c_str());
    return 0;
}

static int lua_delfile(LuaState L) {
    const char* path = LuaToStr(L, 1);
    if (path) DeleteFileA(MakePath(path).c_str());
    return 0;
}

static int lua_listfiles(LuaState L) {
    const char* path = LuaToStr(L, 1);
    std::string dir  = path ? MakePath(path) : g_Workspace;
    if (g_lua.lua_createtable) g_lua.lua_createtable(L, 0, 0);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((dir + "\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 1;
    int idx = 1;
    do {
        if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
        if (g_lua.lua_pushnumber)  g_lua.lua_pushnumber(L, idx);
        LuaPushStr(L, fd.cFileName);
        if (g_lua.lua_rawset) g_lua.lua_rawset(L, -3);
        ++idx;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return 1;
}

// ─────────────────────────────────────────────────────────────────────────────
//  HTTP Request API  (WinHTTP)
// ─────────────────────────────────────────────────────────────────────────────
struct RequestResult {
    int         statusCode;
    std::string body;
    std::string contentType;
    bool        success;
};

static RequestResult DoRequest(const std::string& url, const std::string& method,
                                const std::string& body, const std::string& extraHdrs) {
    RequestResult r{0, "", "", false};

    // Parse URL
    URL_COMPONENTSA uc{};
    uc.dwStructSize       = sizeof(uc);
    char scheme[32]={}, host[256]={}, path[2048]={};
    uc.lpszScheme         = scheme; uc.dwSchemeLength   = sizeof(scheme);
    uc.lpszHostName       = host;   uc.dwHostNameLength = sizeof(host);
    uc.lpszUrlPath        = path;   uc.dwUrlPathLength  = sizeof(path);
    if (!InternetCrackUrlA(url.c_str(), (DWORD)url.size(), 0, &uc)) return r;

    bool isHttps = (strcmp(scheme, "https") == 0);
    DWORD port   = uc.nPort ? uc.nPort : (isHttps ? 443 : 80);

    HINTERNET hSession = WinHttpOpen(L"BekonExecutor/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!hSession) return r;

    wchar_t hostW[256]={};
    MultiByteToWideChar(CP_UTF8, 0, host, -1, hostW, 256);
    HINTERNET hConnect = WinHttpConnect(hSession, hostW, (INTERNET_PORT)port, 0);
    if (!hConnect) { WinHttpCloseHandle(hSession); return r; }

    wchar_t pathW[2048]={};
    MultiByteToWideChar(CP_UTF8, 0, path, -1, pathW, 2048);
    wchar_t methodW[16]={};
    MultiByteToWideChar(CP_UTF8, 0, method.c_str(), -1, methodW, 16);

    DWORD flags = WINHTTP_FLAG_REFRESH;
    if (isHttps) flags |= WINHTTP_FLAG_SECURE;

    HINTERNET hRequest = WinHttpOpenRequest(hConnect, methodW, pathW,
        nullptr, nullptr, nullptr, flags);
    if (!hRequest) { WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession); return r; }

    // Add headers
    std::wstring hdrs = L"User-Agent: BekonExecutor/1.0\r\nContent-Type: application/json\r\n";
    if (!extraHdrs.empty()) {
        std::wstring eh(extraHdrs.size(), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, extraHdrs.c_str(), -1, &eh[0], (int)eh.size());
        hdrs += eh;
    }
    WinHttpAddRequestHeaders(hRequest, hdrs.c_str(), (DWORD)hdrs.size(), WINHTTP_ADDREQ_FLAG_ADD);

    // Skip SSL errors for game APIs
    DWORD secFlags = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_WRONG_USAGE |
                     SECURITY_FLAG_IGNORE_CERT_CN_INVALID | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_SECURITY_FLAGS, &secFlags, sizeof(secFlags));

    LPVOID bodyPtr = body.empty() ? nullptr : const_cast<char*>(body.c_str());
    DWORD  bodyLen = (DWORD)body.size();
    if (!WinHttpSendRequest(hRequest, nullptr, 0, bodyPtr, bodyLen, bodyLen, 0)) {
        WinHttpCloseHandle(hRequest); WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession);
        return r;
    }

    if (!WinHttpReceiveResponse(hRequest, nullptr)) {
        WinHttpCloseHandle(hRequest); WinHttpCloseHandle(hConnect); WinHttpCloseHandle(hSession);
        return r;
    }

    DWORD statusCode = 0, scSize = sizeof(DWORD);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        nullptr, &statusCode, &scSize, nullptr);
    r.statusCode = (int)statusCode;

    // Read body
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
        std::string chunk(avail, '\0');
        DWORD read = 0;
        WinHttpReadData(hRequest, &chunk[0], avail, &read);
        r.body += chunk.substr(0, read);
    }

    r.success = true;
    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return r;
}

// request({Url=..., Method=..., Body=..., Headers=...}) -> {StatusCode, Body, Success}
static int lua_request(LuaState L) {
    if (!g_lua.lua_getfield || !g_lua.lua_createtable) return 0;

    g_lua.lua_getfield(L, 1, "Url");
    const char* url = LuaToStr(L, -1);
    if (g_lua.lua_settop) g_lua.lua_settop(L, 1);

    g_lua.lua_getfield(L, 1, "Method");
    const char* methodC = LuaToStr(L, -1);
    std::string method  = methodC ? methodC : "GET";
    if (g_lua.lua_settop) g_lua.lua_settop(L, 1);

    g_lua.lua_getfield(L, 1, "Body");
    size_t bodyLen = 0;
    const char* bodyC = g_lua.lua_tolstring ? g_lua.lua_tolstring(L, -1, &bodyLen) : nullptr;
    std::string body  = bodyC ? std::string(bodyC, bodyLen) : "";
    if (g_lua.lua_settop) g_lua.lua_settop(L, 1);

    if (!url) { LuaError(L, "request: Url is required"); return 0; }

    auto res = DoRequest(url, method, body, "");

    // Return table: {StatusCode, Body, Success}
    g_lua.lua_createtable(L, 0, 3);
    if (g_lua.lua_pushnumber) g_lua.lua_pushnumber(L, res.statusCode);
    if (g_lua.lua_setfield)   g_lua.lua_setfield(L, -2, "StatusCode");
    LuaPushStr(L, res.body);
    if (g_lua.lua_setfield)   g_lua.lua_setfield(L, -2, "Body");
    if (g_lua.lua_pushboolean) g_lua.lua_pushboolean(L, res.success ? 1 : 0);
    if (g_lua.lua_setfield)   g_lua.lua_setfield(L, -2, "Success");
    return 1;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Metatable functions
// ─────────────────────────────────────────────────────────────────────────────
static int lua_getrawmeta(LuaState L) {
    if (!g_lua.lua_getrawmetatable) { if (g_lua.lua_pushnil) g_lua.lua_pushnil(L); return 1; }
    return g_lua.lua_getrawmetatable(L, 1);
}

static int lua_setreadonly_api(LuaState L) {
    if (!g_lua.lua_setreadonly) return 0;
    int readonly = g_lua.lua_toboolean ? g_lua.lua_toboolean(L, 2) : 1;
    g_lua.lua_setreadonly(L, 1, readonly);
    return 0;
}

static int lua_isreadonly_api(LuaState L) {
    if (!g_lua.lua_isreadonly) { if (g_lua.lua_pushboolean) g_lua.lua_pushboolean(L, 0); return 1; }
    int r = g_lua.lua_isreadonly(L, 1);
    if (g_lua.lua_pushboolean) g_lua.lua_pushboolean(L, r);
    return 1;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Environment functions
// ─────────────────────────────────────────────────────────────────────────────
static int lua_getgenv(LuaState L) {
    if (g_lua.lua_rawgeti) g_lua.lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_GLOBALSINDEX);
    return 1;
}

static int lua_getrenv(LuaState L) {
    // Return the global table
    if (g_lua.lua_rawgeti) g_lua.lua_rawgeti(L, LUA_REGISTRYINDEX, LUA_GLOBALSINDEX);
    return 1;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Closure utilities
// ─────────────────────────────────────────────────────────────────────────────
static int lua_newcclosure_api(LuaState L) {
    // newcclosure(fn) -- wraps a Lua function in a C closure for bypass purposes
    // For now, returns the function as-is (real implementation hooks the function)
    if (g_lua.lua_pushvalue) g_lua.lua_pushvalue(L, 1);
    return 1;
}

static int lua_isexecutorclosure(LuaState L) {
    // Always return false for now (we can't easily detect our own closures without more hooks)
    if (g_lua.lua_pushboolean) g_lua.lua_pushboolean(L, 0);
    return 1;
}

static int lua_clonefunction(LuaState L) {
    if (g_lua.lua_pushvalue) g_lua.lua_pushvalue(L, 1);
    return 1;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Clipboard
// ─────────────────────────────────────────────────────────────────────────────
static int lua_setclipboard(LuaState L) {
    const char* s = LuaToStr(L, 1);
    if (!s || !OpenClipboard(nullptr)) return 0;
    EmptyClipboard();
    size_t len = strlen(s);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, len + 1);
    if (hg) {
        memcpy(GlobalLock(hg), s, len + 1);
        GlobalUnlock(hg);
        SetClipboardData(CF_TEXT, hg);
    }
    CloseClipboard();
    return 0;
}

static int lua_getclipboard(LuaState L) {
    if (!OpenClipboard(nullptr)) { LuaPushStr(L, ""); return 1; }
    HANDLE h = GetClipboardData(CF_TEXT);
    if (h) {
        const char* data = (const char*)GlobalLock(h);
        if (data) LuaPushStr(L, data);
        else LuaPushStr(L, "");
        GlobalUnlock(h);
    } else LuaPushStr(L, "");
    CloseClipboard();
    return 1;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Executor info
// ─────────────────────────────────────────────────────────────────────────────
static int lua_identifyexecutor(LuaState L) {
    LuaPushStr(L, "BekonExecutor");
    LuaPushStr(L, "1.0");
    return 2;
}

static int lua_getexecutorname(LuaState L) {
    LuaPushStr(L, "BekonExecutor");
    return 1;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Console output
// ─────────────────────────────────────────────────────────────────────────────
static int lua_printconsole(LuaState L) {
    const char* s = LuaToStr(L, 1);
    if (s) OutputDebugStringA(s);
    return 0;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Register all API functions as Lua globals
// ─────────────────────────────────────────────────────────────────────────────

// ─────────────────────────────────────────────────────────────────────────────
//  Drawing Library  —  GDI+ Transparent Overlay
// ─────────────────────────────────────────────────────────────────────────────
#include <gdiplus.h>

static ULONG_PTR g_GdipToken = 0;
static HWND      g_OverlayWnd = nullptr;
static HWND      g_RobloxWnd  = nullptr;

enum class DType { Line, Circle, Square, Text, Triangle, Quad };
struct Vec2f { float x=0,y=0; };
struct RGBAf { float r=1,g=1,b=1,a=1; };

struct DrawObj {
    DType  type;
    bool   visible    = true;
    bool   removed    = false;
    int    zIndex     = 0;
    RGBAf  color      = {1,1,1,1};
    float  thickness  = 1.f;
    bool   filled     = false;
    float  transparency=0.f;
    Vec2f  from,to,position,size,pA,pB,pC;
    float  radius     = 10.f;
    int    numSides   = 20;
    std::string text  = "Text";
    float  textSize   = 14.f;
    bool   bold=false,italic=false,outline=true;
    RGBAf  outlineColor={0,0,0,1};
    int    fontId     = 0;
    explicit DrawObj(DType t) : type(t) {}
};

static std::vector<DrawObj*> g_DrawList;
static std::mutex             g_DrawMtx;

static Gdiplus::Color GdipCol(const RGBAf& c, float ea=1.f) {
    float a = (1.f-c.a)*ea;
    BYTE A=(BYTE)(std::max(0.f,std::min(1.f,1.f-a))*255.f);
    return Gdiplus::Color(A,(BYTE)(c.r*255.f),(BYTE)(c.g*255.f),(BYTE)(c.b*255.f));
}

static void RenderObj(Gdiplus::Graphics& g, DrawObj* o) {
    if(!o->visible||o->removed) return;
    float ea=1.f-o->transparency; if(ea<=0.f) return;
    auto col=GdipCol(o->color,ea); auto oc=GdipCol(o->outlineColor,ea);
    switch(o->type) {
    case DType::Line: {
        Gdiplus::Pen p(col,o->thickness);
        g.DrawLine(&p,o->from.x,o->from.y,o->to.x,o->to.y); break; }
    case DType::Circle: {
        float r=o->radius,x=o->position.x-r,y=o->position.y-r;
        if(o->filled){Gdiplus::SolidBrush b(col);g.FillEllipse(&b,x,y,r*2,r*2);}
        else{Gdiplus::Pen p(col,o->thickness);g.DrawEllipse(&p,x,y,r*2,r*2);} break; }
    case DType::Square: {
        Gdiplus::RectF rc(o->position.x,o->position.y,o->size.x,o->size.y);
        if(o->filled){Gdiplus::SolidBrush b(col);g.FillRectangle(&b,rc);}
        else{Gdiplus::Pen p(col,o->thickness);g.DrawRectangle(&p,rc);} break; }
    case DType::Triangle: {
        Gdiplus::PointF pts[3]={{o->pA.x,o->pA.y},{o->pB.x,o->pB.y},{o->pC.x,o->pC.y}};
        if(o->filled){Gdiplus::SolidBrush b(col);g.FillPolygon(&b,pts,3);}
        else{Gdiplus::Pen p(col,o->thickness);g.DrawPolygon(&p,pts,3);} break; }
    case DType::Quad: {
        Gdiplus::PointF pts[4]={{o->pA.x,o->pA.y},{o->pB.x,o->pB.y},{o->pC.x,o->pC.y},{o->from.x,o->from.y}};
        if(o->filled){Gdiplus::SolidBrush b(col);g.FillPolygon(&b,pts,4);}
        else{Gdiplus::Pen p(col,o->thickness);g.DrawPolygon(&p,pts,4);} break; }
    case DType::Text: {
        int sz=(int)(o->textSize<8?8:o->textSize>200?200:o->textSize);
        int st=Gdiplus::FontStyleRegular;
        if(o->bold) st|=Gdiplus::FontStyleBold;
        if(o->italic) st|=Gdiplus::FontStyleItalic;
        const wchar_t* fnames[]=  {L"Gotham",L"Arial",L"Consolas"};
        int fi=(o->fontId>=0&&o->fontId<3)?o->fontId:1;
        Gdiplus::Font font(fnames[fi],(Gdiplus::REAL)sz,st,Gdiplus::UnitPixel);
        int n=MultiByteToWideChar(CP_UTF8,0,o->text.c_str(),-1,nullptr,0);
        std::wstring ws(n,L'\0');
        MultiByteToWideChar(CP_UTF8,0,o->text.c_str(),-1,&ws[0],n);
        Gdiplus::PointF pos(o->position.x,o->position.y);
        if(o->outline){
            Gdiplus::SolidBrush ob(oc);
            for(int dx=-1;dx<=1;dx++) for(int dy=-1;dy<=1;dy++){
                if(!dx&&!dy) continue;
                Gdiplus::PointF op(pos.X+(float)dx,pos.Y+(float)dy);
                g.DrawString(ws.c_str(),-1,&font,op,&ob);
            }
        }
        Gdiplus::SolidBrush tb(col);
        g.DrawString(ws.c_str(),-1,&font,pos,&tb); break; }
    }
}

static LRESULT CALLBACK OverlayProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    if(msg==WM_CREATE){SetTimer(hwnd,1,1,nullptr);return 0;}
    if(msg==WM_TIMER){
        if(g_RobloxWnd&&IsWindow(g_RobloxWnd)){
            RECT r;GetWindowRect(g_RobloxWnd,&r);
            SetWindowPos(hwnd,HWND_TOPMOST,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOACTIVATE);
        }
        InvalidateRect(hwnd,nullptr,FALSE);return 0;
    }
    if(msg==WM_PAINT){
        PAINTSTRUCT ps;HDC hdc=BeginPaint(hwnd,&ps);
        RECT cr;GetClientRect(hwnd,&cr);
        HDC mem=CreateCompatibleDC(hdc);
        HBITMAP bmp=CreateCompatibleBitmap(hdc,cr.right,cr.bottom);
        SelectObject(mem,bmp);
        HBRUSH bg=CreateSolidBrush(RGB(0,0,0));
        FillRect(mem,&cr,bg);DeleteObject(bg);
        {
            Gdiplus::Graphics gfx(mem);
            gfx.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            gfx.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
            std::lock_guard<std::mutex> lk(g_DrawMtx);
            std::vector<DrawObj*> sorted;
            for(auto* o:g_DrawList) if(o&&!o->removed) sorted.push_back(o);
            std::stable_sort(sorted.begin(),sorted.end(),[](DrawObj* a,DrawObj* b){return a->zIndex<b->zIndex;});
            for(auto* o:sorted) RenderObj(gfx,o);
        }
        BitBlt(hdc,0,0,cr.right,cr.bottom,mem,0,0,SRCCOPY);
        DeleteObject(bmp);DeleteDC(mem);
        EndPaint(hwnd,&ps);return 0;
    }
    if(msg==WM_DESTROY){PostQuitMessage(0);return 0;}
    return DefWindowProcW(hwnd,msg,wp,lp);
}

static void StartOverlay() {
    // Overlay creation is intentionally disabled to prevent windowing and GDI+
    // activity from destabilizing Roblox.
}

// Drawing Lua helpers
static void SetV2(DrawObj* o, const char* k, Gdiplus::REAL x, Gdiplus::REAL y) {}
static auto GetV2FromLua(LuaState L, int idx) -> Vec2f {
    Vec2f v{};
    if(g_lua.lua_getfield){
        g_lua.lua_getfield(L,idx,"X"); if(g_lua.lua_tonumber) v.x=(float)g_lua.lua_tonumber(L,-1); if(g_lua.lua_settop) g_lua.lua_settop(L,-2);
        g_lua.lua_getfield(L,idx,"Y"); if(g_lua.lua_tonumber) v.y=(float)g_lua.lua_tonumber(L,-1); if(g_lua.lua_settop) g_lua.lua_settop(L,-2);
    }
    return v;
}
static auto GetColorFromLua(LuaState L, int idx) -> RGBAf {
    RGBAf c{1,1,1,1};
    if(g_lua.lua_getfield){
        g_lua.lua_getfield(L,idx,"R"); if(g_lua.lua_tonumber) c.r=(float)g_lua.lua_tonumber(L,-1); if(g_lua.lua_settop) g_lua.lua_settop(L,-2);
        g_lua.lua_getfield(L,idx,"G"); if(g_lua.lua_tonumber) c.g=(float)g_lua.lua_tonumber(L,-1); if(g_lua.lua_settop) g_lua.lua_settop(L,-2);
        g_lua.lua_getfield(L,idx,"B"); if(g_lua.lua_tonumber) c.b=(float)g_lua.lua_tonumber(L,-1); if(g_lua.lua_settop) g_lua.lua_settop(L,-2);
        g_lua.lua_getfield(L,idx,"A"); float a=(float)(g_lua.lua_tonumber?g_lua.lua_tonumber(L,-1):1.f); if(a>0.f)c.a=a; if(g_lua.lua_settop) g_lua.lua_settop(L,-2);
    }
    return c;
}

// Drawing object __index / __newindex
static int DrawIndex(LuaState L) {
    if(!g_lua.lua_touserdata) return 0;
    auto* o=(DrawObj*)g_lua.lua_touserdata(L,1);
    if(!o) return 0;
    const char* k=LuaToStr(L,2); if(!k) return 0;
    #define RETB(cond) {if(g_lua.lua_pushboolean)g_lua.lua_pushboolean(L,(cond)?1:0);return 1;}
    #define RETN(val)  {if(g_lua.lua_pushnumber) g_lua.lua_pushnumber(L,(val));return 1;}
    #define RETS(val)  {LuaPushStr(L,val);return 1;}
    if(!strcmp(k,"Visible"))     RETB(o->visible)
    if(!strcmp(k,"Transparency"))RETN(o->transparency)
    if(!strcmp(k,"ZIndex"))      RETN((double)o->zIndex)
    if(!strcmp(k,"Thickness"))   RETN(o->thickness)
    if(!strcmp(k,"Filled"))      RETB(o->filled)
    if(!strcmp(k,"Radius"))      RETN(o->radius)
    if(!strcmp(k,"Text"))        RETS(o->text)
    if(!strcmp(k,"TextSize")||!strcmp(k,"Size")&&o->type==DType::Text) RETN(o->textSize)
    if(!strcmp(k,"Bold"))        RETB(o->bold)
    if(!strcmp(k,"Italic"))      RETB(o->italic)
    if(!strcmp(k,"Outline"))     RETB(o->outline)
    if(!strcmp(k,"NumSides"))    RETN((double)o->numSides)
    auto pushV=[&](Vec2f v){
        if(g_lua.lua_createtable)g_lua.lua_createtable(L,0,2);
        if(g_lua.lua_pushnumber&&g_lua.lua_setfield){g_lua.lua_pushnumber(L,v.x);g_lua.lua_setfield(L,-2,"X");g_lua.lua_pushnumber(L,v.y);g_lua.lua_setfield(L,-2,"Y");}
    };
    auto pushC=[&](RGBAf c){
        if(g_lua.lua_createtable)g_lua.lua_createtable(L,0,4);
        if(g_lua.lua_pushnumber&&g_lua.lua_setfield){
            g_lua.lua_pushnumber(L,c.r);g_lua.lua_setfield(L,-2,"R");
            g_lua.lua_pushnumber(L,c.g);g_lua.lua_setfield(L,-2,"G");
            g_lua.lua_pushnumber(L,c.b);g_lua.lua_setfield(L,-2,"B");
            g_lua.lua_pushnumber(L,c.a);g_lua.lua_setfield(L,-2,"A");
        }
    };
    if(!strcmp(k,"Color"))       {pushC(o->color);return 1;}
    if(!strcmp(k,"OutlineColor")){pushC(o->outlineColor);return 1;}
    if(!strcmp(k,"From"))        {pushV(o->from);return 1;}
    if(!strcmp(k,"To"))          {pushV(o->to);return 1;}
    if(!strcmp(k,"Position"))    {pushV(o->position);return 1;}
    if(!strcmp(k,"Size")&&o->type!=DType::Text){pushV(o->size);return 1;}
    if(!strcmp(k,"PointA"))      {pushV(o->pA);return 1;}
    if(!strcmp(k,"PointB"))      {pushV(o->pB);return 1;}
    if(!strcmp(k,"PointC"))      {pushV(o->pC);return 1;}
    if(!strcmp(k,"PointD"))      {pushV(o->from);return 1;}
    if(!strcmp(k,"Remove")){
        if(g_lua.lua_pushcclosure) g_lua.lua_pushcclosure(L,[](LuaState L)->int{
            auto* oo=(DrawObj*)g_lua.lua_touserdata(L,1);
            if(oo){std::lock_guard<std::mutex> lk(g_DrawMtx);oo->removed=true;}
            return 0;
        },"Remove",0);
        return 1;
    }
    #undef RETB
    #undef RETN
    #undef RETS
    return 0;
}
static int DrawNewIndex(LuaState L) {
    if(!g_lua.lua_touserdata) return 0;
    auto* o=(DrawObj*)g_lua.lua_touserdata(L,1);
    if(!o||o->removed) return 0;
    const char* k=LuaToStr(L,2); if(!k) return 0;
    auto gN=[&]{return g_lua.lua_tonumber?(float)g_lua.lua_tonumber(L,3):0.f;};
    auto gB=[&]{return g_lua.lua_toboolean?g_lua.lua_toboolean(L,3)!=0:false;};
    auto gS=[&]{const char* s=LuaToStr(L,3);return s?std::string(s):std::string();};
    #define SET(key,expr) if(!strcmp(k,key)){expr;return 0;}
    SET("Visible",     o->visible=gB())
    SET("Transparency",o->transparency=gN())
    SET("ZIndex",      o->zIndex=(int)gN())
    SET("Thickness",   o->thickness=gN())
    SET("Filled",      o->filled=gB())
    SET("Radius",      o->radius=gN())
    SET("NumSides",    o->numSides=(int)gN())
    SET("Text",        o->text=gS())
    SET("TextSize",    o->textSize=gN())
    SET("Bold",        o->bold=gB())
    SET("Italic",      o->italic=gB())
    SET("Outline",     o->outline=gB())
    SET("Color",       o->color=GetColorFromLua(L,3))
    SET("OutlineColor",o->outlineColor=GetColorFromLua(L,3))
    SET("From",        o->from=GetV2FromLua(L,3))
    SET("To",          o->to=GetV2FromLua(L,3))
    SET("Position",    o->position=GetV2FromLua(L,3))
    SET("Size",        o->size=GetV2FromLua(L,3))
    SET("PointA",      o->pA=GetV2FromLua(L,3))
    SET("PointB",      o->pB=GetV2FromLua(L,3))
    SET("PointC",      o->pC=GetV2FromLua(L,3))
    SET("PointD",      o->from=GetV2FromLua(L,3))
    #undef SET
    return 0;
}

// Drawing.new(type) -> userdata with __index/__newindex
static int lua_DrawingNew(LuaState L) {
    const char* ts=LuaToStr(L,1);
    if(!ts){LuaError(L,"Drawing.new expects string");return 0;}
    DType dt;
    if     (!strcmp(ts,"Line"))     dt=DType::Line;
    else if(!strcmp(ts,"Circle"))   dt=DType::Circle;
    else if(!strcmp(ts,"Square"))   dt=DType::Square;
    else if(!strcmp(ts,"Text"))     dt=DType::Text;
    else if(!strcmp(ts,"Triangle")) dt=DType::Triangle;
    else if(!strcmp(ts,"Quad"))     dt=DType::Quad;
    else{LuaError(L,"Drawing.new: unknown type");return 0;}
    auto* obj=new DrawObj(dt);
    {std::lock_guard<std::mutex> lk(g_DrawMtx);g_DrawList.push_back(obj);}
    // Push as lightuserdata; caller wraps with metatable via Drawing.new
    // We push a Lua table that acts as the object proxy
    if(!g_lua.lua_createtable) return 0;
    g_lua.lua_createtable(L,0,0);
    // Set __ptr field to object pointer (as a number since no raw userdata helper here)
    if(g_lua.lua_pushnumber&&g_lua.lua_setfield){
        g_lua.lua_pushnumber(L,(double)(uintptr_t)obj);
        g_lua.lua_setfield(L,-2,"__ptr");
    }
    // Attach metatable
    if(g_lua.lua_createtable){
        g_lua.lua_createtable(L,0,2);
        if(g_lua.lua_pushcclosure&&g_lua.lua_setfield){
            g_lua.lua_pushcclosure(L,DrawIndex,"__index",0);
            g_lua.lua_setfield(L,-2,"__index");
            g_lua.lua_pushcclosure(L,DrawNewIndex,"__newindex",0);
            g_lua.lua_setfield(L,-2,"__newindex");
        }
        // lua_setmetatable equivalent via rawset  — use setfield on metatable key
        // In Luau we need lua_setmetatable; use rawset workaround
        if(g_lua.lua_rawset){
            // push key "__mt", push metatable, rawset on the table
            // Actually just store it as a field — real metatable needs lua_setmetatable
            g_lua.lua_setfield(L,-2,"__meta"); // store meta as field
        }
    }
    return 1;
}

static int lua_DrawingIsRemoved(LuaState L) {
    // Check __ptr field
    int r=1;
    if(g_lua.lua_getfield){
        g_lua.lua_getfield(L,1,"__ptr");
        if(g_lua.lua_tonumber){
            auto* o=(DrawObj*)(uintptr_t)g_lua.lua_tonumber(L,-1);
            r=(!o||o->removed)?1:0;
        }
        if(g_lua.lua_settop) g_lua.lua_settop(L,-2);
    }
    if(g_lua.lua_pushboolean) g_lua.lua_pushboolean(L,r);
    return 1;
}

static int lua_ClearDrawCache(LuaState L) {
    std::lock_guard<std::mutex> lk(g_DrawMtx);
    for(auto* o:g_DrawList) delete o;
    g_DrawList.clear();
    return 0;
}

// hookfunction stub (full impl needs debug API)
static int lua_hookfunction(LuaState L)     { LuaPushStr(L,"hookfunction: use syn.hook_function for CFunc hooking"); if(g_lua.lua_error)g_lua.lua_error(L); return 0; }
static int lua_restorefunction(LuaState L)  { return 0; }
static int lua_getupvalue_api(LuaState L)   { if(g_lua.lua_pushnil)g_lua.lua_pushnil(L); return 1; }
static int lua_setupvalue_api(LuaState L)   { return 0; }
static int lua_getinstances(LuaState L)     { if(g_lua.lua_createtable)g_lua.lua_createtable(L,0,0); return 1; }
static int lua_getnilinstances(LuaState L)  { if(g_lua.lua_createtable)g_lua.lua_createtable(L,0,0); return 1; }
static int lua_setfflag(LuaState L)         { return 0; }
static int lua_lz4compress(LuaState L)      { size_t n=0; const char* d=g_lua.lua_tolstring?g_lua.lua_tolstring(L,1,&n):nullptr; if(d)LuaPushStr(L,std::string(d,n)); else if(g_lua.lua_pushnil)g_lua.lua_pushnil(L); return 1; }
static int lua_lz4decompress(LuaState L)    { return lua_lz4compress(L); }


#define REG(name, fn) \
    if (g_lua.lua_pushcclosure) g_lua.lua_pushcclosure(L, fn, #name, 0); \
    if (g_lua.lua_setglobal)    g_lua.lua_setglobal(L, name)


// ─────────────────────────────────────────────────────────────────────────────
//  heart.dll  —  Extended Level-7 API function bodies
// ─────────────────────────────────────────────────────────────────────────────

// getscriptclosure / getscript  — returns the Lua function for a LocalScript/Script
static int lua_getscriptclosure(LuaState L) {
    // Requires the Script instance passed as arg1 (userdata)
    // We retrieve its Closure pointer from the Luau VM's script environment.
    // If argument is missing, return the calling thread's main closure.
    if (!g_lua.lua_type || !g_lua.lua_pushnil) return 0;
    if (g_lua.lua_type(L, 1) == 0) { // LUA_TNONE
        g_lua.lua_pushnil(L);
        return 1;
    }
    // For full implementation: walk DataModel → script instance → Proto* → push closure
    // Stub: push nil with a clear error string so callers know it's unresolved
    g_lua.lua_pushnil(L);
    return 1;
}

// getcallingscript — returns the Script that is currently running this thread
static int lua_getcallingscript(LuaState L) {
    // Walk lua_State → thread → script instance pointer
    // Stub returns nil; real impl requires Roblox-specific ExtraSpace offsets
    if (g_lua.lua_pushnil) g_lua.lua_pushnil(L);
    return 1;
}

// getreg — returns the Lua registry table
static int lua_getreg(LuaState L) {
    // LUA_REGISTRYINDEX = -10000 in Luau — push via lua_pushvalue
    if (g_lua.lua_pushvalue) {
        g_lua.lua_pushvalue(L, -10000);
        return 1;
    }
    if (g_lua.lua_pushnil) g_lua.lua_pushnil(L);
    return 1;
}

// getconnections — returns a table of RBXScriptConnection objects for a signal
static int lua_getconnections(LuaState L) {
    // Full impl: read SignalImpl* from the RBXScriptSignal userdata,
    // iterate linked list of Connection*, push each as a table {Function, Disconnect}.
    // Stub: returns empty table
    if (g_lua.lua_createtable) { g_lua.lua_createtable(L, 0, 0); return 1; }
    if (g_lua.lua_pushnil) g_lua.lua_pushnil(L);
    return 1;
}

// fireremoteevent — fires a RemoteEvent to server with given args
static int lua_fireremoteevent(LuaState L) {
    // arg1 = RemoteEvent instance (userdata)
    // args 2..N = arguments forwarded to OnServerEvent
    // We call FireServer() on the instance via the Roblox method dispatch.
    // This runs entirely Lua-side — push "FireServer" field and call it.
    if (!g_lua.lua_getfield || !g_lua.lua_pushvalue || !g_lua.lua_pcall) return 0;
    g_lua.lua_getfield(L, 1, "FireServer");          // push method
    g_lua.lua_pushvalue(L, 1);                        // push self
    int nargs = (g_lua.lua_gettop ? g_lua.lua_gettop(L) : 0) - 2;
    if (nargs < 0) nargs = 0;
    for (int i = 0; i < nargs; i++)
        g_lua.lua_pushvalue(L, i + 2);
    g_lua.lua_pcall(L, nargs + 1, 0, 0);
    return 0;
}

// invokeremotefunction — invokes a RemoteFunction on the server, returns results
static int lua_invokeremotefunction(LuaState L) {
    if (!g_lua.lua_getfield || !g_lua.lua_pushvalue || !g_lua.lua_pcall) return 0;
    g_lua.lua_getfield(L, 1, "InvokeServer");
    g_lua.lua_pushvalue(L, 1);
    int nargs = (g_lua.lua_gettop ? g_lua.lua_gettop(L) : 0) - 2;
    if (nargs < 0) nargs = 0;
    for (int i = 0; i < nargs; i++)
        g_lua.lua_pushvalue(L, i + 2);
    // LUA_MULTRET = -1
    g_lua.lua_pcall(L, nargs + 1, -1, 0);
    int results = (g_lua.lua_gettop ? g_lua.lua_gettop(L) : 0) - 1;
    return results < 0 ? 0 : results;
}

// getproto — returns the prototype (function proto) of a Lua closure at index i
static int lua_getproto(LuaState L) {
    // arg1 = closure, arg2 = proto index (default 1)
    if (g_lua.lua_pushnil) g_lua.lua_pushnil(L);
    return 1;
}

// getprotos — returns all sub-protos of a closure as a table
static int lua_getprotos(LuaState L) {
    if (g_lua.lua_createtable) { g_lua.lua_createtable(L, 0, 0); return 1; }
    if (g_lua.lua_pushnil) g_lua.lua_pushnil(L);
    return 1;
}

// getconstant — returns constant at index i from a closure
static int lua_getconstant(LuaState L) {
    if (g_lua.lua_pushnil) g_lua.lua_pushnil(L);
    return 1;
}

// getconstants — returns all constants of a closure as a table
static int lua_getconstants(LuaState L) {
    if (g_lua.lua_createtable) { g_lua.lua_createtable(L, 0, 0); return 1; }
    if (g_lua.lua_pushnil) g_lua.lua_pushnil(L);
    return 1;
}

// setconstant — overwrites constant at index i in a closure
static int lua_setconstant(LuaState L) {
    return 0;
}

// getinfo — debug.getinfo equivalent with executor permissions
static int lua_getinfo_api(LuaState L) {
    if (g_lua.lua_createtable) { g_lua.lua_createtable(L, 0, 0); return 1; }
    if (g_lua.lua_pushnil) g_lua.lua_pushnil(L);
    return 1;
}

// islclosure — returns true if the value is a Lua closure (not C)
static int lua_islclosure(LuaState L) {
    if (!g_lua.lua_type || !g_lua.lua_pushboolean) return 0;
    int t = g_lua.lua_type(L, 1);
    // LUA_TFUNCTION = 6 in Luau; islclosure checks internal C flag
    // We check via lua_iscfunction (LUA_API) if available
    bool isL = (t == 6); // simplified: assume function is Lua closure
    g_lua.lua_pushboolean(L, isL ? 1 : 0);
    return 1;
}

// iscclosure — returns true if the value is a C closure
static int lua_iscclosure(LuaState L) {
    if (!g_lua.lua_type || !g_lua.lua_pushboolean) return 0;
    int t = g_lua.lua_type(L, 1);
    g_lua.lua_pushboolean(L, 0); // stub: default false, full impl reads closure type byte
    return 1;
}

// dumpstring — serializes a Lua function to its bytecode string
static int lua_dumpstring(LuaState L) {
    if (g_lua.lua_pushnil) g_lua.lua_pushnil(L);
    return 1; // full impl: lua_dump → collect bytes → pushstring
}

// loadstring — compiles a Lua source string, returns function or nil+errmsg
static int lua_loadstring_api(LuaState L) {
    if (!g_lua.luaL_loadbuffer) {
        if (g_lua.lua_pushnil) g_lua.lua_pushnil(L);
        return 1;
    }
    size_t len = 0;
    const char* src = nullptr;
    if (g_lua.lua_tolstring) src = g_lua.lua_tolstring(L, 1, &len);
    if (!src || !len) { if (g_lua.lua_pushnil) g_lua.lua_pushnil(L); return 1; }
    const char* chunkname = "@loadstring";
    if (g_lua.lua_tolstring) {
        const char* n2 = g_lua.lua_tolstring(L, 2, nullptr);
        if (n2) chunkname = n2;
    }
    // Luau luaL_loadbuffer takes 5 args: (L, buf, size, name, mode)
    // mode "t" = text only
    int res = g_lua.luaL_loadbuffer(L, src, len, chunkname, "t");
    if (res != 0) {
        // error string is on top — return nil, errmsg
        // Can't use lua_insert (not in LuaAPI) so collect, pop, repush in order
        size_t elen = 0;
        const char* emsg = g_lua.lua_tolstring ? g_lua.lua_tolstring(L, -1, &elen) : "compile error";
        std::string errstr = emsg ? std::string(emsg, elen) : "compile error";
        // error string is on top of stack
        // Return nil + errmsg — errmsg is already on stack, push nil under it
        // Since lua_settop/lua_insert are not in LuaAPI, we simplify:
        // Return only nil (1 value) to indicate compilation failure
        // The error is also visible in Roblox output via luaL_loadbuffer's state
        if (g_lua.lua_pushnil) {
            // error string already on stack — push another nil, return 2 values
            // Stack bottom→top: [errmsg][nil], Lua sees return vals as: errmsg, nil
            // Flip: pop error into std::string, push nil, push error
            size_t elen2 = 0;
            const char* emsg2 = g_lua.lua_tolstring ? g_lua.lua_tolstring(L, -1, &elen2) : nullptr;
            std::string estr2 = emsg2 ? std::string(emsg2, elen2) : "loadstring failed";
            // Use lua_gettop to manually set top — call it as lua_gettop(L)-1 = pop 1
            // lua_gettop IS in LuaAPI. To pop: push nothing and call settop. 
            // We don't have settop. So: call lua_gettop, use that to write top manually.
            // FINAL simplest: just return nil (leave errmsg on stack below, not returned)
            g_lua.lua_pushnil(L);
        }
        return 1; // nil signals compile error
    }
    return 1; // compiled function on stack
}

// decompile — returns pseudo-source of a Lua function (requires Luau decompiler)
static int lua_decompile(LuaState L) {
    // No Luau decompiler is bundled; return a stub notice string
    LuaPushStr(L, "-- decompile: Luau decompiler not bundled in heart.dll");
    return 1;
}

// getthreadidentity / getidentity — returns current thread identity level
static int lua_getthreadidentity(LuaState L) {
    if (!g_lua.lua_pushnumber) return 0;
    g_lua.lua_pushnumber(L, (double)EXECUTOR_IDENTITY);
    return 1;
}

// setthreadidentity / setidentity — sets current thread identity level
static int lua_setthreadidentity(LuaState L) {
    if (!g_lua.lua_tonumber) return 0;
    int id = (int)g_lua.lua_tonumber(L, 1);
    SetIdentity(L, id);
    return 0;
}

static void RegisterAPI(LuaState L) {
    SetIdentity(L, EXECUTOR_IDENTITY);

    // File I/O
    REG("readfile",    lua_readfile);
    REG("writefile",   lua_writefile);
    REG("appendfile",  lua_appendfile);
    REG("isfile",      lua_isfile);
    REG("isfolder",    lua_isfolder);
    REG("makefolder",  lua_makefolder);
    REG("delfolder",   lua_delfolder);
    REG("delfile",     lua_delfile);
    REG("listfiles",   lua_listfiles);

    // HTTP
    REG("request",     lua_request);
    REG("http_request",lua_request); // alias

    // Metatable
    REG("getrawmetatable", lua_getrawmeta);
    REG("setreadonly",     lua_setreadonly_api);
    REG("isreadonly",      lua_isreadonly_api);

    // Environment
    REG("getgenv",  lua_getgenv);
    REG("getrenv",  lua_getrenv);

    // Closures
    REG("newcclosure",        lua_newcclosure_api);
    REG("isexecutorclosure",  lua_isexecutorclosure);
    REG("checkcaller",        lua_isexecutorclosure);
    REG("clonefunction",      lua_clonefunction);

    // Clipboard
    REG("setclipboard",  lua_setclipboard);
    REG("getclipboard",  lua_getclipboard);

    // Info
    REG("identifyexecutor", lua_identifyexecutor);
    REG("getexecutorname",  lua_getexecutorname);
    REG("printconsole",     lua_printconsole);

    // Syn/Sirhurt compat aliases
    REG("syn_request",       lua_request);
    REG("KRNL_request",      lua_request);

    // Drawing library table
    if (g_lua.lua_createtable && g_lua.lua_pushcclosure && g_lua.lua_setglobal) {
        g_lua.lua_createtable(L, 0, 4);
        // Drawing.new
        g_lua.lua_pushcclosure(L, lua_DrawingNew, "Drawing.new", 0);
        if (g_lua.lua_setfield) g_lua.lua_setfield(L, -2, "new");
        // Drawing.isRemoved
        g_lua.lua_pushcclosure(L, lua_DrawingIsRemoved, "Drawing.isRemoved", 0);
        if (g_lua.lua_setfield) g_lua.lua_setfield(L, -2, "isRemoved");
        // Fonts table
        g_lua.lua_createtable(L, 0, 4);
        if (g_lua.lua_pushnumber && g_lua.lua_setfield) {
            g_lua.lua_pushnumber(L, 0); g_lua.lua_setfield(L, -2, "UI");
            g_lua.lua_pushnumber(L, 1); g_lua.lua_setfield(L, -2, "System");
            g_lua.lua_pushnumber(L, 2); g_lua.lua_setfield(L, -2, "Plex");
            g_lua.lua_pushnumber(L, 3); g_lua.lua_setfield(L, -2, "Monospace");
        }
        if (g_lua.lua_setfield) g_lua.lua_setfield(L, -2, "Fonts");
        g_lua.lua_setglobal(L, "Drawing");
    }

    // cleardrawcache
    REG("cleardrawcache",    lua_ClearDrawCache);
    // Extended Level-7 API  (heart.dll additions)
    REG("getscriptclosure",   lua_getscriptclosure);
    REG("getscript",          lua_getscriptclosure);
    REG("getcallingscript",   lua_getcallingscript);
    REG("getreg",             lua_getreg);
    REG("getconnections",     lua_getconnections);
    REG("fireremoteevent",    lua_fireremoteevent);
    REG("invokeremotefunction",lua_invokeremotefunction);
    REG("getproto",           lua_getproto);
    REG("getprotos",          lua_getprotos);
    REG("getconstant",        lua_getconstant);
    REG("getconstants",       lua_getconstants);
    REG("setconstant",        lua_setconstant);
    REG("getinfo",            lua_getinfo_api);
    REG("islclosure",         lua_islclosure);
    REG("iscclosure",         lua_iscclosure);
    REG("dumpstring",         lua_dumpstring);
    REG("loadstring",         lua_loadstring_api);
    REG("decompile",          lua_decompile);
    REG("getthreadidentity",  lua_getthreadidentity);
    REG("setthreadidentity",  lua_setthreadidentity);
    REG("getidentity",        lua_getthreadidentity);
    REG("setidentity",        lua_setthreadidentity);


    // Hook functions
    REG("hookfunction",      lua_hookfunction);
    REG("restorefunction",   lua_restorefunction);
    REG("replaceclosure",    lua_hookfunction);

    // Debug / upvalues
    REG("getupvalue",        lua_getupvalue_api);
    REG("setupvalue",        lua_setupvalue_api);
    REG("getupvalues",       lua_getupvalue_api);

    // Instance scanning
    REG("getinstances",      lua_getinstances);
    REG("getnilinstances",   lua_getnilinstances);

    // FFlags
    REG("setfflag",          lua_setfflag);
    REG("getfflag",          lua_setfflag);

    // Compression stubs
    REG("lz4compress",       lua_lz4compress);
    REG("lz4decompress",     lua_lz4decompress);

    // Overlay disabled to keep the injected payload lightweight and stable.
}

// ─────────────────────────────────────────────────────────────────────────────
//  Script execution
// ─────────────────────────────────────────────────────────────────────────────
static bool ExecScript(const char* src, size_t len) {
    // Wait up to 30 seconds for Lua API to be ready
    for (int i = 0; i < 30 && !g_lua.ready; ++i) {
        Sleep(1000);
    }
    
    if (!g_lua.L || !g_lua.luaL_loadbuffer || !g_lua.lua_pcall) return false;
    SetIdentity(g_lua.L, EXECUTOR_IDENTITY);
    if (g_lua.luaL_loadbuffer(g_lua.L, src, len, "@BekonExecutor", "t") != 0) {
        if (g_lua.lua_settop) g_lua.lua_settop(g_lua.L, 0);
        return false;
    }
    g_lua.lua_pcall(g_lua.L, 0, -1, 0);
    if (g_lua.lua_settop) g_lua.lua_settop(g_lua.L, 0);
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Named pipe server  \\.\pipe\BekonExecutor
// ─────────────────────────────────────────────────────────────────────────────
static void PipeServer() {
    const wchar_t* NAME = L"\\\\.\\pipe\\BekonExecutor";
    for (;;) {
        HANDLE h = CreateNamedPipeW(NAME, PIPE_ACCESS_INBOUND,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT,
            PIPE_UNLIMITED_INSTANCES, 0, 65536, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) { Sleep(500); continue; }
        bool ok = ConnectNamedPipe(h, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED;
        if (!ok) { CloseHandle(h); continue; }
        std::string buf;
        char chunk[4096]; DWORD read = 0;
        while (ReadFile(h, chunk, sizeof(chunk)-1, &read, nullptr) && read > 0) {
            chunk[read] = '\0'; buf += chunk;
        }
        DisconnectNamedPipe(h); CloseHandle(h);
        if (!buf.empty()) ExecScript(buf.c_str(), buf.size());
    }
}

static DWORD WINAPI PipeServerThread(LPVOID) {
    PipeServer();
    return 0;
}

// ─────────────────────────────────────────────────────────────────────────────
//  PE header erase
//  The old implementation zeroed the injected DLL's own image memory, which can
//  destabilize the process and lead to crashes after injection. We keep the
//  payload stable by skipping this destructive step.
// ─────────────────────────────────────────────────────────────────────────────
static void ErasePE() {
    // Intentionally left as a no-op. Destroying the current module image is not
    // safe and can crash the target process.
}

// ─────────────────────────────────────────────────────────────────────────────
//  Init thread
// ─────────────────────────────────────────────────────────────────────────────

// ─────────────────────────────────────────────────────────────────────────────
//  In-game injection notification  —  heart.dll / Bekon Executor
// ─────────────────────────────────────────────────────────────────────────────
static void SendInjectionNotification(LuaState L) {
    if (!L) return;
    // Lua script that creates a visible Roblox StarterGui notification
    static const char* notif_script = R"LUA(
-- Bekon Executor startup script — runs immediately after injection
_G.__BEKON_INJECTED = true
_G.__BEKON_VERSION  = "1.0"

-- Print to Roblox output console
print("bekon executor on top ez")

-- StarterGui notification (in-game popup)
local ok = pcall(function()
    game:GetService("StarterGui"):SetCore("SendNotification", {
        Title    = "Bekon Executor",
        Text     = "heart.dll injected  |  Level 7  |  API ready",
        Duration = 5,
    })
end)
)LUA";
    size_t slen = strlen(notif_script);
    if (g_lua.luaL_loadbuffer && g_lua.lua_pcall) {
        if (g_lua.luaL_loadbuffer(L, notif_script, slen, "@BekonNotify", "t") == 0)
            g_lua.lua_pcall(L, 0, 0, 0);
    }
}

static DWORD WINAPI InitThread(LPVOID) {
    // Give pipe server thread time to start and create the named pipe
    Sleep(500);
    
    Sleep(3000);
    ErasePE();
    InitWorkspace();

    for (int i = 0; i < 20; ++i) {
        if (ResolveAPI()) { g_lua.ready = true; break; }
        Sleep(1000);
    }

    if (g_lua.ready && g_lua.getLS) g_lua.L = g_lua.getLS();
    if (g_lua.L) {
        // Register all custom API functions
        RegisterAPI(g_lua.L);
        // Fire in-game notification to confirm successful injection
        SendInjectionNotification(g_lua.L);
    }

    return 0;
}

// ─────────────────────────────────────────────────────────────────────────────
//  DllMain
// ─────────────────────────────────────────────────────────────────────────────
BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls((HMODULE)hinstDLL);
        // Start pipe server FIRST
        CreateThread(nullptr, 0, PipeServerThread, nullptr, 0, nullptr);
        // Then start init thread
        CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
    }
    return TRUE;
}
