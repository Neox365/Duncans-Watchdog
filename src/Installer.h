// Installer.h – kopiert den Wachhund nach %LOCALAPPDATA%\Programs und legt eine Startmenü-Verknüpfung an
#pragma once

#include <string>

namespace wd {

std::wstring InstallationsPfad(); // vollständiger Zielpfad der .exe
bool IstInstalliert();            // läuft diese .exe bereits von dort?

// Kopiert Programm und (falls dort noch keine liegen) die Daten. Braucht keine Administratorrechte.
bool Installieren(bool autostartUmstellen, std::wstring& fehler); // Aufrufer-Thread braucht COM

} // namespace wd
