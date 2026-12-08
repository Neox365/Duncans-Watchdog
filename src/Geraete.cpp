// Geraete.cpp – liest HKCU\...\CapabilityAccessManager\ConsentStore. LastUsedTimeStop == 0 heißt "läuft gerade".
#include "Geraete.h"
#include "Common.h"

#include <tlhelp32.h>

#include <algorithm>

namespace wd {

namespace {

// Läuft gerade ein Prozess mit diesem Dateinamen? Windows vergisst bei Abstürzen und
// Deinstallationen manchmal das "Stopp" – solche Karteileichen dürfen nicht als aktiv gelten.
bool Laeuft(const std::wstring& datei) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return true;
    bool gefunden = false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !gefunden; ok = Process32NextW(snap, &pe))
        gefunden = _wcsicmp(pe.szExeFile, datei.c_str()) == 0;
    CloseHandle(snap);
    return gefunden;
}

void Durchsuchen(const std::wstring& schluessel, bool nichtVerpackt, std::vector<GeraetNutzer>& r) {
    HKEY h = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, schluessel.c_str(), 0, KEY_READ, &h) != ERROR_SUCCESS) return;
    for (DWORD i = 0;; ++i) {
        wchar_t name[512];
        DWORD n = static_cast<DWORD>(std::size(name));
        if (RegEnumKeyExW(h, i, name, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        if (std::wstring_view(name) == L"NonPackaged") {
            Durchsuchen(schluessel + L"\\NonPackaged", true, r);
            continue;
        }
        ULONGLONG start = 0, stopp = 1;
        DWORD g1 = sizeof(start), g2 = sizeof(stopp);
        if (RegGetValueW(h, name, L"LastUsedTimeStart", RRF_RT_REG_QWORD, nullptr, &start, &g1) != ERROR_SUCCESS ||
            RegGetValueW(h, name, L"LastUsedTimeStop", RRF_RT_REG_QWORD, nullptr, &stopp, &g2) != ERROR_SUCCESS)
            continue;
        if (start == 0 || stopp != 0) continue;
        std::wstring anzeige = name, pfad;
        if (nichtVerpackt) {
            std::replace(anzeige.begin(), anzeige.end(), L'#', L'\\');
            pfad = anzeige;
            anzeige = DateiName(anzeige);
            if (!Laeuft(anzeige)) continue;
        } else {
            anzeige = anzeige.substr(0, anzeige.find(L'_'));
        }
        r.push_back({anzeige, pfad});
    }
    RegCloseKey(h);
}

} // namespace

std::vector<GeraetNutzer> GeraetInBenutzung(const wchar_t* faehigkeit) {
    std::vector<GeraetNutzer> r;
    Durchsuchen(std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\") + faehigkeit,
                false, r);
    return r;
}

} // namespace wd
