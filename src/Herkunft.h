// Herkunft.h – findet heraus, wer einen Prozess gestartet hat und warum
#pragma once

#include <windows.h>

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace wd {

struct Herkunft {
    std::wstring ursache; // Klartext, z. B. "Geplante Aufgabe „ZoomUpdateTask“"
    std::wstring kette;   // "explorer.exe → cmd.exe → bash.exe"
    std::wstring befehl;  // Befehlszeile (wird nie auf die Festplatte geschrieben)
    std::vector<DWORD> vorfahren; // Prozessnummern der Elternkette, nächste zuerst
};

// Nicht thread-sicher: gehört dem Prozess-Thread (der COM initialisiert haben muss).
class HerkunftErmittler {
public:
    // Jeden gesehenen Prozess melden, damit auch bereits beendete Eltern noch bekannt sind
    void Merken(DWORD pid, const std::wstring& name, DWORD elternPid);
    Herkunft Ermitteln(DWORD pid, const std::wstring& name, DWORD elternPid, const std::wstring& pfad);

private:
    std::wstring AufgabeFinden(const std::wstring& pfad, const std::wstring& befehl);
    struct Bekannt {
        std::wstring name;
        DWORD eltern = 0;
        ULONGLONG start = 0; // Startzeit – entlarvt wiederverwendete Prozessnummern
    };
    ULONGLONG Startzeit(DWORD pid, bool neuLesen);
    std::unordered_map<DWORD, Bekannt> m_bekannt;
    std::unordered_map<DWORD, ULONGLONG> m_startzeiten;
    ULONGLONG m_startzeitenStand = 0;
    std::map<std::wstring, std::wstring> m_aufgaben; // Name -> "programm argumente"
    ULONGLONG m_aufgabenStand = 0;
};

} // namespace wd
