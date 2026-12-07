// Log.cpp – Protokollierung in ./data/watchdog.log (UTF-8)
#include "Log.h"
#include "Common.h"

#include <mutex>

namespace wd::log {

namespace {
std::mutex g_mutex;
constexpr LONGLONG kMaxGroesse = 2LL * 1024 * 1024;
}

void Schreiben(std::wstring_view ebene, std::wstring_view text) {
    std::lock_guard lock(g_mutex);

    static const std::wstring pfad    = DatenOrdner() + L"\\watchdog.log";
    static const std::wstring altPfad = DatenOrdner() + L"\\watchdog.old.log";

    // Rotation, damit das Log nicht unbegrenzt wächst
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(pfad.c_str(), GetFileExInfoStandard, &fad)) {
        LARGE_INTEGER g{};
        g.LowPart = fad.nFileSizeLow;
        g.HighPart = static_cast<LONG>(fad.nFileSizeHigh);
        if (g.QuadPart > kMaxGroesse)
            MoveFileExW(pfad.c_str(), altPfad.c_str(), MOVEFILE_REPLACE_EXISTING);
    }

    HANDLE h = CreateFileW(pfad.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;

    // Neue Datei mit UTF-8-BOM beginnen, damit Editor und PowerShell Umlaute korrekt anzeigen
    LARGE_INTEGER groesse{};
    DWORD geschrieben = 0;
    if (GetFileSizeEx(h, &groesse) && groesse.QuadPart == 0) {
        static const unsigned char bom[] = {0xEF, 0xBB, 0xBF};
        WriteFile(h, bom, sizeof(bom), &geschrieben, nullptr);
    }

    SYSTEMTIME st;
    GetLocalTime(&st);
    std::wstring zeile = L"[" + ZeitText(st, true) + L"] " + std::wstring(ebene) + L"  " + std::wstring(text) + L"\r\n";
    std::string u = NachUtf8(zeile);
    WriteFile(h, u.data(), static_cast<DWORD>(u.size()), &geschrieben, nullptr);
    CloseHandle(h);
}

} // namespace wd::log
