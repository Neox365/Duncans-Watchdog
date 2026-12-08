// Erklaerung.cpp – vorsichtige Faustregeln. Lieber "kurz prüfen" als falsche Entwarnung.
#include "Erklaerung.h"
#include "Common.h"
#include "WatchdogEngine.h"

namespace wd {

std::wstring Einschaetzung(const Ereignis& e) {
    const std::wstring p = Klein(e.pfad), t = Klein(e.titel);
    if (e.vertraut) return L"Du hast diesem Programm vertraut.";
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
        const std::wstring datei = Klein(DateiName(e.pfad));
        if (datei == L"cmd.exe" || datei == L"powershell.exe" || datei == L"wscript.exe" || datei == L"conhost.exe" || datei == L"mshta.exe")
            return L"Kurz prüfen: Hier startet ein Windows-Werkzeug – entscheidend ist der Befehl dahinter.";
        if (signiert) return L"Meist harmlos: signiert von " + wer + L". Hast du dort gerade etwas installiert oder aktualisiert?";
        return L"Ernst nehmen: Ein unsigniertes Programm will bei jedem Start dabei sein.";
    }
    if (signiert) return L"Wahrscheinlich harmlos: signiert von " + wer + L".";
    if (Enthaelt(p, L"\\temp\\") || Enthaelt(p, L"\\downloads\\") || Enthaelt(p, L"\\appdata\\roaming\\"))
        return L"Ernst nehmen, wenn du es nicht selbst gestartet hast: unsigniert und aus einem Sammelordner.";
    if (BeginntMit(p, L"c:\\program files")) return L"Meist harmlos: installiertes Programm ohne Signatur.";
    return L"Kurz prüfen: ohne Signatur. Bei eigenen Programmen und Mods ist das normal.";
}

} // namespace wd
