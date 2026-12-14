// Verstecke.h – liest weitere Autostart-Verstecke: RunOnce, geplante Aufgaben, Dienste/Treiber
#pragma once

#include <map>
#include <optional>
#include <string>

namespace wd {

struct VersteckEintrag {
    std::wstring wert; // Befehl bzw. Startpfad (Vergleichswert)
    std::wstring ziel; // aufgelöster Dateipfad
};
using VersteckStand = std::map<std::wstring, VersteckEintrag>;

enum class Versteck { RunOnce, Aufgaben, Dienste, Netzeinstellungen, Erweiterungen, Geraete, Konten, Zertifikate, Schutz,
                       Fernzugang, Programmstarts, Wmi };

// std::nullopt = konnte nicht gelesen werden (dann nicht vergleichen)
std::optional<VersteckStand> VersteckLesen(Versteck v); // Aufrufer-Thread braucht COM

// Zieht den Programmpfad aus einer Befehlszeile und löst Umgebungsvariablen auf
std::wstring ProgrammAusBefehl(const std::wstring& befehl);

} // namespace wd
