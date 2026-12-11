// Herkunft.cpp – Elternkette, Befehlszeile, Dienste, geplante Aufgaben und Autostart
#include "Herkunft.h"
#include "Common.h"
#include "Verstecke.h"
#include "WatchdogEngine.h"

#include <winsvc.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace wd {

namespace {

// Startzeiten aller Prozesse, auch der geschützten (die sich nicht öffnen lassen)
std::unordered_map<DWORD, ULONGLONG> AlleStartzeiten() {
    using Fn = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);
    static const auto abfrage = reinterpret_cast<Fn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
    std::unordered_map<DWORD, ULONGLONG> r;
    if (!abfrage) return r;
    std::vector<BYTE> puffer(1 << 20);
    ULONG n = 0;
    constexpr ULONG SystemProcessInformation = 5;
    LONG status = 0;
    for (int versuch = 0; versuch < 4; ++versuch) {
        status = abfrage(SystemProcessInformation, puffer.data(), static_cast<ULONG>(puffer.size()), &n);
        if (status >= 0) break;
        puffer.resize(static_cast<size_t>(n) + (1 << 16));
    }
    if (status < 0) return r;
    // Feste Lage im 64-Bit-Satz: nächster Satz +0, Startzeit +32, Prozessnummer +80
    static_assert(sizeof(void*) == 8);
    for (size_t ab = 0; ab + 88 <= puffer.size();) {
        ULONG weiter = 0;
        ULONGLONG start = 0, pid = 0;
        memcpy(&weiter, puffer.data() + ab, sizeof(weiter));
        memcpy(&start, puffer.data() + ab + 32, sizeof(start));
        memcpy(&pid, puffer.data() + ab + 80, sizeof(pid));
        r[static_cast<DWORD>(pid)] = start;
        if (!weiter) break;
        ab += weiter;
    }
    return r;
}

// Deren Elternprozess ist längst beendet – die gemerkte Nummer gehört dann jemand anderem
bool IstWurzel(const std::wstring& name) {
    const std::wstring n = Klein(name);
    return n == L"wininit.exe" || n == L"winlogon.exe" || n == L"explorer.exe" || n == L"smss.exe" || n == L"csrss.exe";
}

std::wstring Befehlszeile(DWORD pid) {
    using Fn = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    static const auto abfrage = reinterpret_cast<Fn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess")));
    if (!abfrage) return {};
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return {};
    struct UnicodeText { USHORT laenge, maxLaenge; PWSTR puffer; };
    std::vector<BYTE> puffer(66000);
    ULONG n = 0;
    std::wstring r;
    constexpr ULONG ProcessCommandLineInformation = 60;
    if (abfrage(h, ProcessCommandLineInformation, puffer.data(), static_cast<ULONG>(puffer.size()), &n) == 0) {
        auto* t = reinterpret_cast<UnicodeText*>(puffer.data());
        if (t->puffer) r.assign(t->puffer, t->laenge / sizeof(wchar_t));
    }
    CloseHandle(h);
    return r;
}

// Name des Dienstes, der in diesem Prozess läuft (leer = keiner). Mehrere: "Schedule" hat Vorrang.
std::wstring DienstIn(DWORD pid) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
    if (!scm) return {};
    DWORD noetig = 0, anzahl = 0, weiter = 0;
    EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE, nullptr, 0, &noetig, &anzahl, &weiter, nullptr);
    std::vector<BYTE> puffer(noetig + 4096);
    std::wstring r;
    weiter = 0;
    if (EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE, puffer.data(),
                              static_cast<DWORD>(puffer.size()), &noetig, &anzahl, &weiter, nullptr)) {
        auto* d = reinterpret_cast<ENUM_SERVICE_STATUS_PROCESSW*>(puffer.data());
        for (DWORD i = 0; i < anzahl; ++i) {
            if (d[i].ServiceStatusProcess.dwProcessId != pid) continue;
            const std::wstring_view kurz = d[i].lpServiceName;
            if (kurz == L"Schedule" || kurz == L"DcomLaunch") { r = kurz; break; }
            if (r.empty()) r = d[i].lpDisplayName;
        }
    }
    CloseServiceHandle(scm);
    return r;
}

} // namespace

void HerkunftErmittler::Merken(DWORD pid, const std::wstring& name, DWORD elternPid) {
    if (m_bekannt.size() > 8000) m_bekannt.clear();
    Bekannt& b = m_bekannt[pid];
    if (b.name == name && b.eltern == elternPid && b.start) return; // schon bekannt
    b = {name, elternPid, Startzeit(pid, false)};
}

ULONGLONG HerkunftErmittler::Startzeit(DWORD pid, bool neuLesen) {
    auto it = m_startzeiten.find(pid);
    const ULONGLONG alter = GetTickCount64() - m_startzeitenStand;
    if (neuLesen || !m_startzeitenStand || alter > 2000 || (it == m_startzeiten.end() && alter > 200)) {
        m_startzeiten = AlleStartzeiten();
        m_startzeitenStand = GetTickCount64();
        it = m_startzeiten.find(pid);
    }
    return it == m_startzeiten.end() ? 0 : it->second;
}

std::wstring HerkunftErmittler::AufgabeFinden(const std::wstring& pfad, const std::wstring& befehl) {
    if (!m_aufgabenStand || GetTickCount64() - m_aufgabenStand > 30000) {
        if (auto a = VersteckLesen(Versteck::Aufgaben)) {
            m_aufgaben.clear();
            for (const auto& [name, e] : *a) m_aufgaben[name] = e.wert;
        }
        m_aufgabenStand = GetTickCount64();
    }
    auto ohneZeichen = [](const std::wstring& s) {
        std::wstring r;
        for (wchar_t c : Klein(s))
            if (c != L'"' && c != L' ') r += c;
        return r;
    };
    const std::wstring datei = Klein(DateiName(pfad)), zeile = ohneZeichen(befehl);
    std::wstring beste;
    size_t besteLaenge = 0;
    for (const auto& [name, wert] : m_aufgaben) {
        const std::wstring programm = ProgrammAusBefehl(wert);
        if (Klein(DateiName(programm)) != datei) continue;
        // Je mehr der Argumente in der echten Befehlszeile stehen, desto sicherer
        const size_t ab = Klein(wert).find(datei);
        const std::wstring argumente = ab == std::wstring::npos ? std::wstring() : ohneZeichen(wert.substr(ab + datei.size()));
        if (!argumente.empty() && !zeile.empty() && !Enthaelt(zeile, argumente)) continue;
        if (beste.empty() || argumente.size() > besteLaenge) {
            beste = name.substr(name.find_last_of(L'\\') + 1);
            besteLaenge = argumente.size();
        }
    }
    return beste;
}

Herkunft HerkunftErmittler::Ermitteln(DWORD pid, const std::wstring& name, DWORD elternPid, const std::wstring& pfad) {
    Herkunft h;
    h.befehl = Befehlszeile(pid);

    // Elternkette nach oben verfolgen
    std::vector<std::wstring> kette{name};
    std::wstring elternName;
    DWORD kind = pid, eltern = elternPid;
    std::wstring kindName = name;
    ULONGLONG zeitKind = Startzeit(pid, true);
    for (int i = 0; i < 12 && eltern > 4 && eltern != kind && !IstWurzel(kindName); ++i) {
        auto it = m_bekannt.find(eltern);
        if (it == m_bekannt.end()) break;
        const ULONGLONG zeitEltern = it->second.start;
        if (zeitKind && zeitEltern && zeitEltern > zeitKind) break; // PID wurde wiederverwendet
        kette.push_back(it->second.name);
        h.vorfahren.push_back(eltern);
        if (i == 0) elternName = it->second.name;
        kind = eltern;
        kindName = it->second.name;
        zeitKind = zeitEltern;
        eltern = it->second.eltern;
    }
    std::reverse(kette.begin(), kette.end());
    for (size_t i = 0; i < kette.size(); ++i) h.kette += (i ? L" → " : L"") + kette[i];

    if (elternName.empty()) {
        h.ursache = L"Auslöser nicht mehr feststellbar (das startende Programm war schon beendet)";
        return h;
    }
    const std::wstring dienst = DienstIn(elternPid);
    if (dienst == L"Schedule") {
        const std::wstring aufgabe = pfad.empty() ? std::wstring() : AufgabeFinden(pfad, h.befehl);
        h.ursache = aufgabe.empty() ? std::wstring(L"Die Windows-Aufgabenplanung (Aufgabe nicht eindeutig)")
                                    : L"Geplante Aufgabe „" + aufgabe + L"“";
        return h;
    }
    if (dienst == L"DcomLaunch") {
        h.ursache = L"Von Windows im Hintergrund angefordert (DCOM) – welches Programm darum bat, ist nicht sichtbar";
        return h;
    }
    const std::wstring eKlein = Klein(elternName);
    if (eKlein == L"explorer.exe") {
        for (const auto& a : WatchdogEngine::AutostartListe())
            if (a.aktiv && !pfad.empty() && Klein(a.ziel) == Klein(pfad) && GetTickCount64() < 10 * 60 * 1000) {
                h.ursache = L"Autostart-Eintrag „" + a.name + L"“ nach der Anmeldung";
                return h;
            }
        h.ursache = L"Über Explorer, Desktop, Startmenü oder Taskleiste geöffnet";
    } else if (eKlein == L"services.exe") {
        const std::wstring selbst = DienstIn(pid);
        h.ursache = selbst.empty() ? std::wstring(L"Als Windows-Dienst gestartet") : L"Windows-Dienst „" + selbst + L"“";
    } else if (!dienst.empty()) {
        h.ursache = L"Vom Windows-Dienst „" + dienst + L"“ gestartet";
    } else {
        // Hinter Konsolen den eigentlichen Auftraggeber nennen
        std::wstring auftraggeber = elternName;
        for (auto it = kette.rbegin() + 1; it != kette.rend(); ++it) {
            const std::wstring k = Klein(*it);
            if (k != L"cmd.exe" && k != L"bash.exe" && k != L"sh.exe" && k != L"conhost.exe" && k != L"powershell.exe") {
                auftraggeber = *it;
                break;
            }
        }
        h.ursache = L"Gestartet von " + elternName;
        if (auftraggeber != elternName) h.ursache += L" im Auftrag von " + auftraggeber;
    }
    return h;
}

} // namespace wd
