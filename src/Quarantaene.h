// Quarantaene.h – verschiebt verdächtige Dateien unschädlich nach data\quarantaene (wiederherstellbar)
#pragma once

#include <string>
#include <vector>

namespace wd {

struct QuarantaeneEintrag {
    std::wstring datei;    // Name in data\quarantaene
    std::wstring original; // ursprünglicher Pfad
    std::wstring zeit;
};

// Nur ausführbare Dateien außerhalb von Windows, Program Files und dem eigenen Ordner
bool QuarantaeneErlaubt(const std::wstring& pfad);

// Beendet laufende Prozesse dieser Datei und verschiebt sie.
bool QuarantaeneAufnehmen(const std::wstring& pfad, std::wstring& fehler);
bool QuarantaeneWiederherstellen(const std::wstring& datei, std::wstring& fehler); // überschreibt nie
bool QuarantaeneLoeschen(const std::wstring& datei, std::wstring& fehler);          // endgültig
std::vector<QuarantaeneEintrag> QuarantaeneListe(bool* lesbar = nullptr); // lesbar = false: Verzeichnis ist gerade gesperrt

} // namespace wd
