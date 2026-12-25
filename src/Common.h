// Common.h – gemeinsame Hilfsfunktionen, Farben und Konstanten für Duncan's Watchdog.
#pragma once

#include <windows.h>
#include <string>
#include <string_view>
#include <cstdint>

#ifndef WATCHDOG_VERSION
#define WATCHDOG_VERSION L"0.4.5"
#endif

namespace wd {

// ---------------------------------------------------------------------------
// Farbpalette (identisch zu "Duncan's Suite"), als 0xRRGGBB
// ---------------------------------------------------------------------------
namespace farbe {
    inline constexpr uint32_t Hintergrund = 0x1E1E2E;
    inline constexpr uint32_t Karte       = 0x282A3E;
    inline constexpr uint32_t Rahmen      = 0x363852;
    inline constexpr uint32_t Akzent      = 0x74C7EC; // Wachsam / Aktiv
    inline constexpr uint32_t Sicher      = 0xA6E3A1; // Verifiziert / Freund
    inline constexpr uint32_t Warnung     = 0xF9E2AF; // Knurren
    inline constexpr uint32_t Alarm       = 0xF38BA8; // Bellen / Eindringling
    inline constexpr uint32_t Schlafend   = 0x6C7086; // Pausiert
    inline constexpr uint32_t Text        = 0xCDD6F4;
    inline constexpr uint32_t TextGedimmt = 0x9399B2;
    inline constexpr uint32_t KarteHover  = 0x313349;
}

// Interne Fenster-Nachrichten
inline constexpr UINT WM_APP_ENGINE_EVENTS = WM_APP + 1; // Engine hat neue Ereignisse
inline constexpr UINT WM_APP_NETZWERK      = WM_APP + 2; // Netzwerk-Liste aktualisiert
inline constexpr UINT WM_APP_TRAY          = WM_APP + 3; // Tray-Icon-Callback
inline constexpr UINT WM_APP_ZEIGEN        = WM_APP + 4; // Zweite Instanz: Fenster zeigen
inline constexpr UINT WM_APP_UPDATE        = WM_APP + 6; // Update-Thread ist fertig
inline constexpr UINT WM_APP_LERNEN        = WM_APP + 7; // Suche für den Lernmodus ist fertig
inline constexpr UINT WM_APP_DETAILS       = WM_APP + 8; // Prüfsumme für das Detailfenster ist fertig (wParam = Auftrag)

inline constexpr wchar_t kFensterKlasse[] = L"DuncansWatchdogFenster";
inline constexpr wchar_t kAutostartName[] = L"DuncansWatchdog";

// ---------------------------------------------------------------------------
// Zeichenketten
// ---------------------------------------------------------------------------
inline std::wstring Klein(std::wstring_view s) {
    std::wstring r(s);
    if (!r.empty())
        CharLowerBuffW(r.data(), static_cast<DWORD>(r.size()));
    return r;
}

inline bool BeginntMit(std::wstring_view s, std::wstring_view p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

inline bool Enthaelt(std::wstring_view s, std::wstring_view p) {
    return s.find(p) != std::wstring_view::npos;
}

inline std::string NachUtf8(std::wstring_view w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

inline std::wstring AusUtf8(std::string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// Dateiname aus einem vollständigen Pfad ("C:\a\b.exe" -> "b.exe")
inline std::wstring DateiName(std::wstring_view pfad) {
    size_t p = pfad.find_last_of(L"\\/");
    return std::wstring(p == std::wstring_view::npos ? pfad : pfad.substr(p + 1));
}

// Ordner aus einem vollständigen Pfad ("C:\a\b.exe" -> "C:\a")
inline std::wstring OrdnerVon(std::wstring_view pfad) {
    size_t p = pfad.find_last_of(L"\\/");
    return p == std::wstring_view::npos ? std::wstring() : std::wstring(pfad.substr(0, p));
}

// Löst alte Kurznamen auf ("C:\\Users\\BEISPI~1\\x.exe"), damit derselbe Ort immer gleich heißt.
// Fehlt die Datei schon, wird wenigstens der noch vorhandene Teil des Pfads aufgelöst.
inline std::wstring LangerPfad(const std::wstring& pfad) {
    if (pfad.find(L'~') == std::wstring::npos) return pfad;
    std::wstring vorn = pfad, rest;
    while (vorn.size() > 3) {
        wchar_t lang[2048];
        const DWORD n = GetLongPathNameW(vorn.c_str(), lang, static_cast<DWORD>(std::size(lang)));
        if (n && n < std::size(lang)) return lang + rest;
        const size_t p = vorn.find_last_of(L'\\');
        if (p == std::wstring::npos || p < 3) break;
        rest = vorn.substr(p) + rest;
        vorn.resize(p);
    }
    return pfad;
}

// Vollständiger Pfad der laufenden .exe
inline std::wstring EigenerExePfad() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n < buf.size()) { buf.resize(n); return buf; }
        buf.resize(buf.size() * 2);
    }
}

// Programmverzeichnis\data\ – hier liegen alle Konfigurationen und Logs (portabel)
inline std::wstring DatenOrdner() {
    std::wstring d = OrdnerVon(EigenerExePfad()) + L"\\data";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

inline std::wstring ZeitText(const SYSTEMTIME& st, bool mitDatum) {
    wchar_t b[64];
    if (mitDatum)
        swprintf_s(b, L"%02u.%02u.%04u %02u:%02u:%02u", st.wDay, st.wMonth, st.wYear, st.wHour, st.wMinute, st.wSecond);
    else
        swprintf_s(b, L"%02u:%02u:%02u", st.wHour, st.wMinute, st.wSecond);
    return b;
}

} // namespace wd
