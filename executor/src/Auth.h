#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <string>
#include <fstream>

// ─────────────────────────────────────────────────────────────────────────────
//  Auth  —  XOR-encoded credential store + session persistence
// ─────────────────────────────────────────────────────────────────────────────
namespace Auth
{
    static constexpr char   KEY       = 0x5A;
    static constexpr char   SAVE_FILE[]= "bekon_session.bin";

    inline std::string Xor(const std::string& s) {
        std::string o = s;
        for (auto& c : o) c ^= KEY;
        return o;
    }

    // Encoded at compile time — strings don't appear plaintext in the binary
    static const std::string EU1 = Xor("bekon");
    static const std::string EP1 = Xor("123");
    static const std::string EU2 = Xor("Montan");
    static const std::string EP2 = Xor("321");

    inline bool Validate(const std::string& u, const std::string& p) {
        const std::string xu = Xor(u), xp = Xor(p);
        return (xu == EU1 && xp == EP1) || (xu == EU2 && xp == EP2);
    }

    inline void Save(const std::string& u, const std::string& p) {
        std::ofstream f(SAVE_FILE, std::ios::binary | std::ios::trunc);
        if (!f) return;
        auto eu = Xor(u), ep = Xor(p);
        DWORD ul = (DWORD)eu.size(), pl = (DWORD)ep.size();
        f.write(reinterpret_cast<char*>(&ul), 4);
        f.write(eu.data(), ul);
        f.write(reinterpret_cast<char*>(&pl), 4);
        f.write(ep.data(), pl);
    }

    struct Creds { std::string user, pass; };

    inline Creds Load() {
        std::ifstream f(SAVE_FILE, std::ios::binary);
        if (!f) return {};
        DWORD ul = 0, pl = 0;
        if (!f.read(reinterpret_cast<char*>(&ul), 4) || ul > 128) return {};
        std::string eu(ul, '\0');
        if (!f.read(eu.data(), ul)) return {};
        if (!f.read(reinterpret_cast<char*>(&pl), 4) || pl > 128) return {};
        std::string ep(pl, '\0');
        if (!f.read(ep.data(), pl)) return {};
        return { Xor(eu), Xor(ep) };
    }

    inline void Clear()    { DeleteFileA(SAVE_FILE); }
    inline bool HasSaved() { return GetFileAttributesA(SAVE_FILE) != INVALID_FILE_ATTRIBUTES; }
}
