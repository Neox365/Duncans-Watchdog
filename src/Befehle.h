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

// Führt das Programm beliebige Befehle oder Skripte aus (Konsole, Skript-Programm, rundll32 …)?
// Dann sagt Vertrauen in die Datei nichts darüber, was sie gerade tut: es zählt der Befehl dahinter.
bool IstBefehlsWerkzeug(const std::wstring& pfad);

// Löscht der Befehl nur alte Dateien im eigenen OneDrive-Programmordner? Das trägt OneDrive nach jedem Update in RunOnce ein.
bool IstOneDriveAufraeumen(const std::wstring& befehlszeile);

// Sucht in einem kopierten Text nach Angriffsbefehlen. zeile = die auffällige Stelle.
// Nur Zeilen, die wie ein Befehl beginnen, zählen: Artikel und Quelltext über solche Befehle bleiben still.
Befehlsbefund TextBeurteilen(const std::wstring& text, std::wstring& zeile);

// Kurzer Fingerabdruck ohne Klartext; wechselnde Zahlen (Temp-Namen, Prozessnummern) zählen nicht mit
std::wstring BefehlsKennung(const std::wstring& programm, const std::wstring& befehlszeile);

} // namespace wd
