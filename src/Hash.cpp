// Hash.cpp – SHA-256 per BCrypt, liest die Datei in Blöcken
#include "Hash.h"

#include <windows.h>
#include <bcrypt.h>

#include <vector>

namespace wd {

std::wstring Sha256(const std::wstring& pfad, std::stop_token stop) {
    HANDLE datei = CreateFileW(pfad.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (datei == INVALID_HANDLE_VALUE) return {};
    std::wstring ergebnis;
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
        std::vector<BYTE> puffer(1 << 16);
        DWORD n = 0;
        bool ok = true;
        for (;;) {
            if (stop.stop_requested()) { ok = false; break; }
            if (!ReadFile(datei, puffer.data(), static_cast<DWORD>(puffer.size()), &n, nullptr)) { ok = false; break; }
            if (n == 0) break;
            if (BCryptHashData(hash, puffer.data(), n, 0) != 0) { ok = false; break; }
        }
        BYTE wert[32];
        if (ok && BCryptFinishHash(hash, wert, sizeof(wert), 0) == 0) {
            static const wchar_t* ziffern = L"0123456789abcdef";
            for (BYTE b : wert) { ergebnis += ziffern[b >> 4]; ergebnis += ziffern[b & 15]; }
        }
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(datei);
    return ergebnis;
}

} // namespace wd
