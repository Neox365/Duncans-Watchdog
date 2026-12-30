// MainWindowHilfe.cpp – Tab "Hilfe": Wofür, Kurzanleitung, Hundezustände und Update-Knopf
#include "MainWindow.h"
#include "MainWindowIntern.h"
#include "Statistik.h"

using namespace Gdiplus;

namespace wd {

using namespace intern;

namespace {

// Pfote: ein Ballen und vier Zehen
void Pfote(Graphics& g, float x, float y, float s, uint32_t f) {
    SolidBrush p(GdiFarbe(f));
    g.FillEllipse(&p, x + s * 0.24f, y + s * 0.48f, s * 0.52f, s * 0.46f);
    const float zehen[][2] = {{0.00f, 0.34f}, {0.20f, 0.08f}, {0.55f, 0.08f}, {0.76f, 0.34f}};
    for (const auto& z : zehen) g.FillEllipse(&p, x + s * z[0], y + s * z[1], s * 0.24f, s * 0.30f);
}

} // namespace

void MainWindow::HilfeZeichnen(Graphics& g, float breite, float hoehe) {
    const float rand = S(24), kopf = S(68);
    m_listenRect = RectF(rand, kopf + S(1), breite - 2 * rand, hoehe - kopf - S(1));
    m_scroll[5] = std::clamp(m_scroll[5], 0.0f, std::max(0.0f, m_inhaltHoehe - m_listenRect.Height));
    g.SetClip(m_listenRect);
    m_listeGeclippt = true;
    const float b = m_listenRect.Width - S(16), x0 = m_listenRect.X;
    float y = m_listenRect.Y + S(18) - m_scroll[5];

    // --- Update-Knopf im Hundedesign -------------------------------------------------
    RectF karte(x0, y, b, S(86));
    RundFuellen(g, karte, S(12), GdiFarbe(farbe::Karte));
    Text(g, L"Duncan's Watchdog " WATCHDOG_VERSION, m_schrift.ueberschrift.get(), farbe::Text,
         RectF(x0 + S(20), y + S(16), b * 0.5f, S(26)));
    Text(g, m_updateMeldung.empty() ? std::wstring(L"Nach Updates wird nur gesucht, wenn du auf den Knopf klickst.") : m_updateMeldung,
         m_schrift.klein.get(), m_update.neuer ? farbe::Sicher : farbe::TextGedimmt, RectF(x0 + S(20), y + S(46), b - S(360), S(20)));

    const std::wstring titel = m_updateLaeuft ? L"Spürt gerade …"
                             : m_update.neuer ? L"Neues Update (v" + m_update.version + L") holen"
                                              : std::wstring(L"Fährte prüfen");
    const float kb = std::max(S(230), TextBreite(g, titel, m_schrift.fett.get()) + S(100));
    RectF knopf(x0 + b - kb - S(16), y + S(17), kb, S(52));
    const bool hover = Hover(knopf) && !m_updateLaeuft;
    const uint32_t f = m_update.neuer ? farbe::Sicher : farbe::Akzent;
    RundFuellen(g, knopf, S(26), GdiFarbe(f, hover ? 70 : m_update.neuer ? 46 : 26));
    RundRahmen(g, knopf, S(26), GdiFarbe(f, hover ? 255 : 160), S(1.5f));
    HundZeichnen(g, RectF(knopf.X + S(10), knopf.Y + S(7), S(38), S(38)),
                 m_updateLaeuft ? HundZustand::Aufmerksam : HundZustand::Wachsam, false);
    Text(g, titel, m_schrift.fett.get(), f, RectF(knopf.X + S(54), knopf.Y, kb - S(92), knopf.Height), false, StringAlignmentCenter);
    Pfote(g, knopf.GetRight() - S(36), knopf.Y + S(16), S(20), f);
    if (!m_updateLaeuft) BereichMerken(knopf, m_update.neuer ? Aktion::UpdateHolen : Aktion::UpdatePruefen);
    y += karte.Height + S(24);

    auto ueberschrift = [&](const wchar_t* t) {
        Text(g, t, m_schrift.ueberschrift.get(), farbe::Text, RectF(x0, y, b, S(24)));
        y += S(34);
    };
    auto absatz = [&](std::initializer_list<const wchar_t*> zeilen) {
        RectF r(x0, y, b, S(24) * static_cast<float>(zeilen.size()) + S(24));
        RundFuellen(g, r, S(12), GdiFarbe(farbe::Karte));
        float zy = y + S(12);
        for (const wchar_t* z : zeilen) {
            Text(g, z, m_schrift.normalText.get(), farbe::Text, RectF(x0 + S(20), zy, b - S(40), S(24)));
            zy += S(24);
        }
        y += r.Height + S(24);
    };

    {
        RectF r(x0, y, b, S(66));
        RundFuellen(g, r, S(12), GdiFarbe(farbe::Karte));
        Text(g, L"Neu hier? Der Rundgang erklärt in 4 Schritten, was dein Wachhund tut.", m_schrift.normalText.get(), farbe::Text,
             RectF(x0 + S(20), y, b - S(330), r.Height));
        float l = Knopf(g, r.GetRight() - S(16), y + S(19), L"Test-Bellen", Sekundaer, Aktion::TestBellen) - S(8);
        Knopf(g, l, y + S(19), L"Rundgang starten", Primaer, Aktion::RundgangStart);
        y += r.Height + S(24);
    }

    ueberschrift(L"Die letzten 7 Tage");
    const Wochenbericht wb = LetzteSiebenTage();
    const std::wstring bericht = (HundName().empty() ? std::wstring(L"Dein Wachhund") : HundName()) + L" hat " +
                                 std::to_wstring(wb.geknurrt) + L"-mal geknurrt, " + std::to_wstring(wb.gebellt) + L"-mal gebellt und " +
                                 std::to_wstring(wb.gebissen) + L"-mal zugebissen.";
    absatz({bericht.c_str()});

    ueberschrift(L"Wofür ist der Wachhund da?");
    absatz({L"Er zeigt dir in Echtzeit, was auf deinem PC startet, sich einnistet oder ins Netz geht.",
            L"100 % lokal, keine Telemetrie, kein Treiber. Er meldet – entscheiden tust du.",
            L"Er ist kein Virenscanner: Windows Defender bleibt dein Schutz."});

    ueberschrift(L"Was der Hund dir sagt");
    const struct { HundZustand z; bool biss; const wchar_t* name; const wchar_t* text; } zustaende[] = {
        {HundZustand::Wachsam, false, L"Wachsam", L"Alles ruhig im Revier. Er blinzelt nur."},
        {HundZustand::Aufmerksam, false, L"Aufmerksam (Knurren)", L"Etwas Unbekanntes, zum Beispiel ein unsigniertes Programm. Kurz ansehen."},
        {HundZustand::Alarm, false, L"Alarm (Bellen)", L"Neuer Autostart oder Unsigniertes aus Temp/Downloads. Bitte prüfen."},
        {HundZustand::Alarm, true, L"Zuschnappen", L"Du hast etwas weggeräumt, beendet oder in Quarantäne geschickt."},
        {HundZustand::Schlafend, false, L"Schlafend", L"Die Überwachung ist pausiert. Nach der gewählten Zeit wacht er von selbst auf."},
    };
    for (const auto& z : zustaende) {
        RectF r(x0, y, b, S(66));
        RundFuellen(g, r, S(10), GdiFarbe(farbe::Karte));
        HundZeichnen(g, RectF(x0 + S(14), y + S(8), S(50), S(50)), z.z, false, z.biss ? BissPose(0.33f) : HundPose{});
        Text(g, z.name, m_schrift.fett.get(), ZustandsFarbe(z.z), RectF(x0 + S(80), y + S(10), b - S(100), S(22)));
        Text(g, z.text, m_schrift.klein.get(), farbe::TextGedimmt, RectF(x0 + S(80), y + S(36), b - S(100), S(20)));
        y += S(74);
    }
    y += S(16);

    ueberschrift(L"Worauf er außerdem achtet");
    absatz({L"Fernzugriff: AnyDesk, TeamViewer, Remotehilfe & Co. Am Telefon gedrängt? Auflegen und beenden.",
            L"Schutz: Defender-Echtzeitschutz und Firewall, neue Konten, Admins und Stammzertifikate.",
            L"Befehle: PowerShell & Co., die etwas nachladen, den Defender schwächen oder Sicherungen löschen.",
            L"Zwischenablage: Er warnt, wenn du einen gefährlichen Befehl kopiert hast, noch bevor du ihn einfügst.",
            L"Verstecke: gekaperte Programmstarts und WMI-Autostarts.",
            L"Offene Türen: eingeschalteter Remotedesktop und neue Netzwerkfreigaben.",
            L"Bewachter Knochen (einschalten): Köderdateien gegen Verschlüsselungstrojaner. Er meldet, verhindert aber nicht.",
            L"Sicherheitscheck (Status): UAC, SmartScreen, Remotedesktop, Freigaben, Virendefinitionen und mehr.",
            L"Gassi-Runde (Status): alles auf einmal prüfen, mit Schulnote.",
            L"Beschnuppern: Datei ins Fenster ziehen, bevor du sie öffnest. Neue Downloads schnüffelt er selbst ab."});

    ueberschrift(L"Umgang mit Funden");
    absatz({L"Ordner öffnen – nachsehen, wo die Datei liegt. Ein Klick auf die Karte zeigt Details und „Warum“.",
            L"Vertrauen (Whitelist) – du kennst das Programm. Ändert sich die Datei, meldet er sich wieder.",
            L"Hersteller vertrauen – gilt für alle signierten Programme dieses Herstellers, auch nach Updates.",
            L"Beenden – stoppt den laufenden Prozess (nicht Gespeichertes geht verloren).",
            L"Quarantäne – sperrt die Datei weg. Unter „Einstellungen“ holst du sie zurück.",
            L"Gesehen – Fund abhaken, ohne etwas zu ändern.",
            L"„5×“ an einem Fund heißt: fünfmal gemeldet. Ähnliches fasst er zusammen, statt jedes Mal zu bellen."});

    ueberschrift(L"Tipp für Dev-, Mod- und Spieleordner");
    absatz({L"Selbst gebaute Programme und Mods sind meist unsigniert. Trage deren Ordner unter",
            L"„Einstellungen → Ordner hinzufügen“ ein, dann bleibt der Hund dort still.",
            L"Nimm nur Ordner, in die nichts Fremdes gelangt – nie ganz Downloads oder Temp."});

    m_inhaltHoehe = y + m_scroll[5] - m_listenRect.Y;
    g.ResetClip();
    m_listeGeclippt = false;
}

} // namespace wd
