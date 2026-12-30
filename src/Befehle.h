// Befehle.h – beurteilt, was Windows-Werkzeugen wie PowerShell oder mshta aufgetragen wird
#pragma once

#include <string>

namespace wd {

// stufe 0 unauffällig, 1 kurz ansehen, 2 ernst
struct Befehlsbefund {
    int stufe = 0;
    std::wstring grund; // Klartext, enthält nie den Befehl selbst (darin können Passwörter stehen)
};

// programm: Dateiname oder Pfad. Rein rechnend, liest nichts vom System.
Befehlsbefund BefehlBeurteilen(const std::wstring& programm, const std::wstring& befehlszeile);

// Kurzer Fingerabdruck ohne Klartext; wechselnde Zahlen (Temp-Namen, Prozessnummern) zählen nicht mit
std::wstring BefehlsKennung(const std::wstring& programm, const std::wstring& befehlszeile);

} // namespace wd
