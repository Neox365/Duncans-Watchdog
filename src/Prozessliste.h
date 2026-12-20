// Prozessliste.h – Prozesse direkt vom System lesen
//
// CreateToolhelp32Snapshot braucht etwa 9 ms; dies hier rund die Hälfte und ohne Umweg. Beides läuft oft
// (alle 500 ms), darum teilen sich Prozess-Spürhund und Geräte-Prüfung diese Funktion.
#pragma once

#include <windows.h>

#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace wd {

using ProzessKarte = std::unordered_map<DWORD, std::pair<std::wstring, DWORD>>; // PID -> exe-Name, Eltern-PID

// Feste Lage im 64-Bit-Satz: nächster +0, Name +56/+64, Nummer +80, Eltern +88.
// false = hat nicht geklappt; der Aufrufer weicht dann auf Toolhelp aus.
inline bool ProzesseLesen(std::vector<BYTE>& puffer, ProzessKarte& ziel) {
    using Fn = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);
    static const auto abfrage = reinterpret_cast<Fn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
    static_assert(sizeof(void*) == 8);
    if (!abfrage) return false;
    if (puffer.empty()) puffer.resize(1 << 19);
    LONG status = -1;
    for (int versuch = 0; versuch < 4; ++versuch) {
        ULONG n = 0;
        status = abfrage(5 /* SystemProcessInformation */, puffer.data(), static_cast<ULONG>(puffer.size()), &n);
        if (status >= 0) break;
        if (status != static_cast<LONG>(0xC0000004)) return false; // etwas anderes als "Puffer zu klein"
        puffer.resize(static_cast<size_t>(n) + (1 << 16));
    }
    if (status < 0) return false;
    const auto basis = reinterpret_cast<ULONG_PTR>(puffer.data());
    for (size_t ab = 0; ab + 96 <= puffer.size();) {
        ULONG weiter = 0;
        USHORT namenLaenge = 0;
        ULONG_PTR namenZeiger = 0, pid = 0, eltern = 0;
        memcpy(&weiter, puffer.data() + ab, sizeof(weiter));
        memcpy(&namenLaenge, puffer.data() + ab + 56, sizeof(namenLaenge));
        memcpy(&namenZeiger, puffer.data() + ab + 64, sizeof(namenZeiger));
        memcpy(&pid, puffer.data() + ab + 80, sizeof(pid));
        memcpy(&eltern, puffer.data() + ab + 88, sizeof(eltern));
        std::wstring name = pid == 0 ? std::wstring(L"[System Process]") : std::wstring();
        // Der Name liegt im selben Puffer; vorsichtshalber Grenzen prüfen
        if (namenLaenge && namenZeiger >= basis && namenZeiger + namenLaenge <= basis + puffer.size())
            name.assign(reinterpret_cast<const wchar_t*>(namenZeiger), namenLaenge / sizeof(wchar_t));
        ziel.emplace(static_cast<DWORD>(pid), std::make_pair(std::move(name), static_cast<DWORD>(eltern)));
        if (!weiter) break;
        ab += weiter;
    }
    return true;
}

} // namespace wd
