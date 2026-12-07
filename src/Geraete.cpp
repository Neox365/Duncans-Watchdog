// Geraete.cpp – liest HKCU\...\CapabilityAccessManager\ConsentStore. LastUsedTimeStop == 0 heißt "läuft gerade".
#include "Geraete.h"
#include "Common.h"

#include <algorithm>

namespace wd {

namespace {

void Durchsuchen(const std::wstring& schluessel, bool nichtVerpackt, std::vector<std::wstring>& r) {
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
        std::wstring anzeige = name;
        if (nichtVerpackt) {
            std::replace(anzeige.begin(), anzeige.end(), L'#', L'\\');
            anzeige = DateiName(anzeige);
        } else {
            anzeige = anzeige.substr(0, anzeige.find(L'_'));
        }
        r.push_back(anzeige);
    }
    RegCloseKey(h);
}

} // namespace

std::vector<std::wstring> GeraetInBenutzung(const wchar_t* faehigkeit) {
    std::vector<std::wstring> r;
    Durchsuchen(std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\CapabilityAccessManager\\ConsentStore\\") + faehigkeit,
                false, r);
    return r;
}

} // namespace wd
