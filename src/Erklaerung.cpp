// Erklaerung.cpp – vorsichtige Faustregeln. Lieber "kurz prüfen" als falsche Entwarnung.
#include "Erklaerung.h"
#include "Befehle.h"
#include "Common.h"
#include "WatchdogEngine.h"

namespace wd {

std::wstring Einschaetzung(const Ereignis& e) {
    const std::wstring p = Klein(e.pfad), t = Klein(e.titel);
    if (BeginntMit(e.titel, L"Übung:")) return L"Nur eine Übung: Es ist nichts passiert. Mit „Gesehen“ räumst du sie weg.";
    if (e.nurBefehl && Enthaelt(t, L"zwischenablage"))
        return e.schwere == Schwere::Info ? L"Aus Claude kopiert und deshalb nur notiert."
               : e.schwere == Schwere::Alarm
                   ? L"Ernst nehmen: Verlangt eine Webseite das, ist es Betrug. Nur einfügen, wenn du den Befehl selbst gesucht hast."
                   : L"Kurz prüfen: Weißt du, was dieser Befehl tut? Sonst nicht einfügen.";
    if (e.nurBefehl)
        return e.schwere == Schwere::Info ? L"Von Claude ausgeführt und deshalb nur notiert."
               : e.schwere == Schwere::Alarm
                   ? L"Ernst nehmen: Hat dich eine Webseite gebeten, etwas einzufügen? Dann beenden und Defender prüfen lassen."
                   : L"Kurz prüfen: Kennst du das Programm, das diesen Befehl gestartet hat?";
    if (e.vertraut) return L"Du hast diesem Programm oder seinem Hersteller vertraut.";
    if (BeginntMit(t, L"download:"))
        return Enthaelt(t, L"nicht öffnen") ? L"Ernst nehmen: Diese Datei tarnt sich oder wurde verändert."
                                            : L"Kurz prüfen: Hast du die Datei selbst geladen und erwartest du genau das?";
    if (BeginntMit(t, L"fernzugriff")) return L"Ernst nehmen, wenn du nicht gerade selbst jemandem Zugriff gibst, dem du vertraust.";
    if (Enthaelt(t, L"remotedesktop")) return L"Ernst nehmen, wenn du Remotedesktop nicht selbst eingeschaltet hast.";
    if (Enthaelt(t, L"netzwerkfreigabe")) return L"Kurz prüfen: Hast du diesen Ordner selbst im Netzwerk freigegeben?";
    if (Enthaelt(t, L"gekaperter programmstart"))
        return L"Ernst nehmen: Statt des Programms startet ein anderes. Entwicklerwerkzeuge wie Process Explorer tun das auch.";
    if (Enthaelt(t, L"wmi-autostart")) return L"Ernst nehmen: Ein beliebtes Versteck, das normale Programme selten nutzen.";
    if (Enthaelt(t, L"knochen")) return L"Ernst nehmen, wenn du die Datei nicht selbst angefasst hast.";
    if (BeginntMit(t, L"schutz abgeschaltet") || Enthaelt(t, L"defender-ausnahme")) return L"Ernst nehmen, wenn du das nicht selbst eingestellt hast.";
    if (Enthaelt(t, L"stammzertifikat")) return L"Kurz prüfen: Hast du gerade einen Virenscanner, ein VPN oder Firmen-Software installiert?";
    if (Enthaelt(t, L"auf diesem pc") || Enthaelt(t, L"konto geändert")) return L"Ernst nehmen, wenn du kein Konto angelegt oder geändert hast.";
    if (Enthaelt(t, L"verändert") && Enthaelt(t, L"vertrautes"))
        return L"Ernst nehmen: Nur in Ordnung, wenn du das Programm gerade selbst aktualisiert hast.";
    if (Enthaelt(t, L"entfernt:")) return L"Harmlos: Hier wurde etwas weggenommen, nicht hinzugefügt.";
    if (Enthaelt(t, L"whitelist")) return L"Ernst nehmen, wenn du die Datei nicht selbst bearbeitet hast.";
    if (Enthaelt(t, L"erweiterung")) return L"Kurz prüfen: Hast du diese Browser-Erweiterung selbst installiert?";
    if (Enthaelt(t, L"tastatur")) return L"Kurz prüfen: Hast du gerade ein Gerät angesteckt? Unbekannte „Tastaturen“ können selbst tippen.";
    if (Enthaelt(t, L"usb-speicher")) return L"Normal, wenn du gerade einen Stick oder eine Platte angesteckt hast.";
    if (e.kategorie == Kategorie::Geraet) return L"Kurz prüfen: Erwartest du, dass dieses Programm gerade zuhört oder filmt?";
    if (Enthaelt(t, L"netzwerk-einstellung")) return L"Kurz prüfen: Änderungen an hosts oder Proxy lenken deinen Internetverkehr um.";

    const bool signiert = e.signatur.IstSigniert();
    const std::wstring wer = e.signatur.herausgeber.empty() ? std::wstring(L"einem bekannten Herausgeber") : e.signatur.herausgeber;
    if (e.kategorie == Kategorie::Autostart) {
        if (IstBefehlsWerkzeug(e.pfad)) {
            const size_t ab = e.detail.find(L"Befehl: ");
            if (ab != std::wstring::npos && IstOneDriveAufraeumen(e.detail.substr(ab + 8)))
                return L"Harmlos: OneDrive räumt nach einem Update seine alten Dateien weg.";
            return L"Kurz prüfen: Hier startet ein Werkzeug, das Befehle ausführt. Entscheidend ist der Befehl dahinter, "
                   L"deshalb zählt die Whitelist hier nicht.";
        }
        if (signiert) return L"Meist harmlos: signiert von " + wer + L". Hast du dort gerade etwas installiert oder aktualisiert?";
        return L"Ernst nehmen: Ein unsigniertes Programm will bei jedem Start dabei sein.";
    }
    if (signiert) return L"Wahrscheinlich harmlos: signiert von " + wer + L".";
    if (Enthaelt(p, L"\\temp\\") || Enthaelt(p, L"\\downloads\\") || Enthaelt(p, L"\\appdata\\roaming\\"))
        return L"Ernst nehmen, wenn du es nicht selbst gestartet hast: unsigniert und aus einem Sammelordner.";
    if (p.find(L":\\windows\\") == 1) return L"Ernst nehmen: ohne Signatur in einem Windows-Ordner, in den jedes Programm schreiben darf.";
    if (BeginntMit(p, L"c:\\program files")) return L"Meist harmlos: installiertes Programm ohne Signatur.";
    return L"Kurz prüfen: ohne Signatur. Bei eigenen Programmen und Mods ist das normal.";
}

} // namespace wd
