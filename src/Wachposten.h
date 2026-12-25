// Wachposten.h – Fernzugriff, Windows-Schutz, Konten, Stammzertifikate und der bewachte Knochen
#pragma once

#include "Verstecke.h"

#include <optional>
#include <string>
#include <vector>

namespace wd {

struct FernzugriffArt {
    const wchar_t* name;  // Anzeigename
    bool sitzung;         // Prozess läuft nur, während jemand zugreift bzw. Hilfe anbietet
};

// nullptr = kein bekanntes Fernwartungsprogramm (exeName ohne Pfad)
const FernzugriffArt* Fernzugriff(const std::wstring& exeName);

// "Echtzeitschutz" / "Firewall (…)" -> "an" oder "aus"; Defender-Ausnahmen nur, wenn lesbar
VersteckStand SchutzLesen();

// Ein Ergebnis des Sicherheitschecks: stufe 0 gut, 1 kurz ansehen, 2 ernst
struct Sicherheitspunkt {
    int stufe = 0;
    std::wstring text;
};

// Liest wichtige Windows-Sicherheitseinstellungen (nur lesen, ändert nichts). Aufrufer-Thread braucht COM.
std::vector<Sicherheitspunkt> SicherheitPruefen();

// Lokale Benutzerkonten und Mitglieder der Administratoren-Gruppe
std::optional<VersteckStand> KontenLesen();

// Selbst bzw. per Programm hinzugefügte Stammzertifikate (ohne die von Windows nachgeladenen)
std::optional<VersteckStand> ZertifikateLesen();

// Köderdateien in „Dokumente“. Verschlüsselungstrojaner greifen dort zuerst zu.
std::wstring KnochenOrdner();
bool KnochenAuslegen();
void KnochenEinsammeln(); // löscht nur unveränderte Köder
// Leer = alles unberührt, sonst was passiert ist
std::wstring KnochenPruefen();

// Können hier nur Administratoren etwas ablegen oder ändern? In C:\\Windows gibt es Unterordner, in die jedes
// Programm schreiben darf (etwa Tasks oder System32\\spool\\drivers\\color) – denen darf der Wachhund nicht blind trauen.
bool GeschuetzterOrt(const std::wstring& pfad);

} // namespace wd
