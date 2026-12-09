// Schnueffler.h – beschnuppert eine Datei: Art, Signatur, Internet-Herkunft und Tarnungen. Liest nur.
#pragma once

#include <string>
#include <vector>

namespace wd {

struct Befund {
    std::wstring pfad, signatur, herkunft, groesse, sha;
    int stufe = 0;                    // 0 nichts Auffälliges, 1 Vorsicht, 2 nicht öffnen
    std::vector<std::wstring> gruende; // in Klartext
    bool ausfuehrbar = false;          // Programm, Installer oder Skript
};

Befund Beschnuppern(const std::wstring& pfad, bool mitPruefsumme);

} // namespace wd
