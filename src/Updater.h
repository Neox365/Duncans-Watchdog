// Updater.h – Update über GitHub-Releases. Netzwerkzugriff NUR, wenn der Nutzer den Knopf klickt.
#pragma once

#include <string>

namespace wd {

struct UpdateInfo {
    bool erfolgreich = false;  // Abfrage geklappt
    bool neuer = false;        // es gibt eine neuere Version
    std::wstring version;      // z. B. "0.3.0"
    std::wstring url;          // Download der DuncansWatchdog.exe
    std::wstring sha256;       // von GitHub gemeldete Prüfsumme
    std::wstring signaturUrl;  // Download der Signatur (.sig)
    std::wstring meldung;      // verständlicher Text für den Nutzer
};

bool VersionNeuer(const std::wstring& neu, const std::wstring& alt); // "0.10.0" > "0.9.9"

UpdateInfo UpdateSuchen(); // blockiert – in einem eigenen Thread aufrufen

// Lädt neben die laufende .exe, prüft Prüfsumme und Version und tauscht die Datei aus.
// data\ bleibt unberührt. Danach muss das Programm neu gestartet werden.
bool UpdateInstallieren(const UpdateInfo& info, std::wstring& fehler);

// Passt die Signatur (64 Byte) zu den Daten? Geprüft gegen den eingebauten öffentlichen Schlüssel.
bool SignaturGueltig(const std::string& daten, const std::string& signatur);

// Tauscht ziel gegen neu (auch während ziel läuft); bei Fehler bleibt alles beim Alten
bool ExeAustauschen(const std::wstring& ziel, const std::wstring& neu, std::wstring& fehler);

void AlteVersionAufraeumen(); // entfernt die beiseitegelegte .alt beim Start

} // namespace wd
