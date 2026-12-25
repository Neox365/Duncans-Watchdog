// MainWindowStatus.cpp – Statusseite (Startbild): Lage auf einen Blick
#include "MainWindow.h"
#include "MainWindowIntern.h"
#include "Statistik.h"

using namespace Gdiplus;

namespace wd {

using namespace intern;

void MainWindow::StatusZeichnen(Graphics& g, float breite, float hoehe) {
    const float rand = S(24);
    const float kopf = S(68);
    const Einstellungen e = m_whitelist.HoleEinstellungen();

    std::vector<const Ereignis*> offen; // Alarme zuerst, dann Warnungen, jeweils neueste zuerst
    size_t alarme = 0, warnungen = 0;
    for (const Schwere s : {Schwere::Alarm, Schwere::Warnung})
        for (const auto& f : m_ereignisse) {
            if (f.vertraut || f.schwere != s) continue;
            ++(s == Schwere::Alarm ? alarme : warnungen);
            offen.push_back(&f);
        }

    const bool pausiert = m_engine.IstPausiert();
    const bool sensorAus = !e.autostartWaechter || !e.prozessSpuerhund || !e.netzwerkWaechter;

    m_listenRect = RectF(rand, kopf + S(1), breite - 2 * rand, std::max(S(40), hoehe - kopf - S(1)));
    m_scroll[6] = std::clamp(m_scroll[6], 0.0f, std::max(0.0f, m_inhaltHoehe - m_listenRect.Height));
    g.SetClip(m_listenRect);
    m_listeGeclippt = true;

    const float x0 = rand;
    const float b = breite - 2 * rand - S(16);
    float y = m_listenRect.Y + S(18) - m_scroll[6];

    // --- Gesamtlage ---------------------------------------------------------------
    std::wstring titel = L"Keine offenen Funde";
    std::wstring erklaerung = L"Alle Wächter laufen. Der Wachhund meldet, verhindert aber nichts.";
    uint32_t farbeLage = farbe::Sicher;
    if (pausiert) {
        titel = L"Überwachung pausiert";
        const std::wstring ende = PauseEnde();
        erklaerung = ende.empty() ? std::wstring(L"Gerade wird nichts geprüft. Das bleibt so, bis du ihn weckst.")
                                 : L"B" + ende.substr(1) + L" wird nichts geprüft. Dann wacht er von selbst auf.";
        farbeLage = farbe::Schlafend;
    } else if (alarme) {
        titel = L"Handlung nötig";
        erklaerung = std::to_wstring(alarme) + (alarme == 1 ? L" offener Alarm" : L" offene Alarme") +
                     L". Sieh dir die Funde an.";
        farbeLage = farbe::Alarm;
    } else if (warnungen || sensorAus) {
        titel = L"Bitte prüfen";
        erklaerung = sensorAus ? std::wstring(L"Mindestens ein Wächter ist ausgeschaltet.")
                               : std::to_wstring(warnungen) + (warnungen == 1 ? L" offene Warnung." : L" offene Warnungen.");
        farbeLage = farbe::Warnung;
    }

    RectF karte(x0, y, b, S(128));
    RundFuellen(g, karte, S(14), GdiFarbe(farbe::Karte));
    RundRahmen(g, karte, S(14), GdiFarbe(farbeLage, 140), S(1.5f));
    HundZeichnen(g, RectF(x0 + S(18), y + S(14), S(100), S(100)), m_zustand, false);
    const float tx = x0 + S(136);
    float links = Knopf(g, karte.GetRight() - S(20), y + S(48), L"Alles prüfen", Primaer, Aktion::GassiStarten) - S(8);
    links = Knopf(g, links, y + S(48), pausiert ? L"Fortsetzen" : L"Pausieren", Sekundaer, Aktion::PauseUmschalten);
    float links2 = Knopf(g, karte.GetRight() - S(20), y + S(86), L"Test-Bellen", Sekundaer, Aktion::TestBellen) - S(8);
    links2 = Knopf(g, links2, y + S(86), L"Rundgang", Sekundaer, Aktion::RundgangStart) - S(8);
    const float tb = std::max(S(100), std::min(links, links2) - tx - S(16));
    Text(g, titel, m_schrift.zustand.get(), farbeLage, RectF(tx, y + S(30), tb, S(40)));
    Text(g, erklaerung, m_schrift.normalText.get(), farbe::Text, RectF(tx, y + S(74), tb, S(22)));
    y += karte.Height + S(14);

    // --- Wächter ------------------------------------------------------------------
    const struct { const wchar_t* name; const wchar_t* was; bool an; } waechter[] = {
        {L"Autostart", L"Neue und geänderte Einträge", e.autostartWaechter},
        {L"Prozesse", L"Signatur und Startort", e.prozessSpuerhund},
        {L"Netzwerk", L"Ausgehende Verbindungen", e.netzwerkWaechter},
    };
    const float wb = (b - S(24)) / 3;
    for (int i = 0; i < 3; ++i) {
        const auto& w = waechter[i];
        const bool aktiv = w.an && !pausiert;
        const uint32_t f = aktiv ? farbe::Sicher : pausiert ? farbe::Schlafend : farbe::Warnung;
        RectF k(x0 + static_cast<float>(i) * (wb + S(12)), y, wb, S(92));
        RundFuellen(g, k, S(12), GdiFarbe(farbe::Karte));
        RundFuellen(g, RectF(k.X, k.Y + S(14), S(4), k.Height - S(28)), S(2), GdiFarbe(f));
        Text(g, w.name, m_schrift.ueberschrift.get(), farbe::Text, RectF(k.X + S(18), k.Y + S(12), wb - S(30), S(24)));
        Text(g, w.was, m_schrift.klein.get(), farbe::TextGedimmt, RectF(k.X + S(18), k.Y + S(38), wb - S(30), S(18)));
        Text(g, aktiv ? L"● Aktiv" : pausiert ? L"● Pausiert" : L"● Aus", m_schrift.badge.get(), f,
             RectF(k.X + S(18), k.Y + S(62), wb - S(30), S(18)));
        BereichMerken(k, Aktion::Tab, 3); // Klick führt zu den Einstellungen
    }
    y += S(92) + S(22);

    // --- Heute ---------------------------------------------------------------------
    {
        const Tagesbericht t = Heute();
        Text(g, L"Heute", m_schrift.ueberschrift.get(), farbe::Text, RectF(x0, y, b * 0.5f, S(28)));
        y += S(36);
        const std::wstring wache = t.wachminuten >= 60 ? std::to_wstring(t.wachminuten / 60) + L" h " + std::to_wstring(t.wachminuten % 60) + L" min"
                                                      : std::to_wstring(t.wachminuten) + L" min";
        const struct { std::wstring zahl; const wchar_t* was; uint32_t f; } kacheln[] = {
            {wache, L"auf Wache", farbe::Akzent},
            {std::to_wstring(t.programmstarts), L"Programmstarts beobachtet", farbe::Akzent},
            {std::to_wstring(t.geknurrt), L"mal geknurrt (Warnungen)", t.geknurrt ? farbe::Warnung : farbe::Sicher},
            {std::to_wstring(t.gebellt), L"mal gebellt (Alarme)", t.gebellt ? farbe::Alarm : farbe::Sicher},
        };
        const float kb = (b - S(36)) / 4;
        for (int i = 0; i < 4; ++i) {
            RectF k(x0 + static_cast<float>(i) * (kb + S(12)), y, kb, S(78));
            RundFuellen(g, k, S(12), GdiFarbe(farbe::Karte));
            Text(g, kacheln[i].zahl, m_schrift.zustand.get(), kacheln[i].f, RectF(k.X + S(18), k.Y + S(8), kb - S(30), S(40)));
            Text(g, kacheln[i].was, m_schrift.klein.get(), farbe::TextGedimmt, RectF(k.X + S(18), k.Y + S(48), kb - S(30), S(20)));
        }
        y += S(78) + S(10);
        const std::wstring wer = HundName().empty() ? std::wstring(L"Dein Wachhund") : HundName();
        Text(g, t.geknurrt + t.gebellt == 0 ? wer + L" hat heute nichts Auffälliges bemerkt. Ruhig ist gut."
                                           : wer + L" hat heute " + std::to_wstring(t.geknurrt + t.gebellt) + L"-mal angeschlagen. Sieh im Alarm-Log nach.",
             m_schrift.klein.get(), farbe::TextGedimmt, RectF(x0, y, b, S(20)));
        y += S(20) + S(18);
    }

    // --- Offene Funde ---------------------------------------------------------------
    Text(g, L"Offene Funde", m_schrift.ueberschrift.get(), farbe::Text, RectF(x0, y, b * 0.5f, S(28)));
    Knopf(g, x0 + b, y, L"Alle anzeigen", Sekundaer, Aktion::Tab, 0);
    y += S(38);
    if (offen.empty()) {
        RectF leer(x0, y, b, S(48));
        RundFuellen(g, leer, S(10), GdiFarbe(farbe::Karte, 120));
        Text(g, L"Nichts Offenes.", m_schrift.klein.get(), farbe::TextGedimmt, leer, false, StringAlignmentCenter);
        y += leer.Height;
    }
    for (size_t i = 0; i < offen.size() && i < 4; ++i) {
        const Ereignis& f = *offen[i];
        RectF zeile(x0, y, b, S(42));
        RundFuellen(g, zeile, S(8), GdiFarbe(Hover(zeile) ? farbe::Rahmen : farbe::Karte));
        RundFuellen(g, RectF(x0, y + S(9), S(4), S(24)), S(2), GdiFarbe(SchwereFarbe(f)));
        Text(g, Zeitstempel(f.zeit), m_schrift.klein.get(), farbe::TextGedimmt, RectF(x0 + S(18), y, S(110), zeile.Height));
        Text(g, f.titel, m_schrift.fett.get(), farbe::Text, RectF(x0 + S(132), y, b - S(150), zeile.Height));
        BereichMerken(zeile, Aktion::DetailsZeigen, f.id);
        y += zeile.Height + S(6);
    }

    y += S(22);
    SicherheitZeichnen(g, x0, y, b);

    if (e.entwicklermodus) {
        y += S(14);
        Text(g, L"Entwicklermodus ist an: Was Claude startet, wird nur still notiert.", m_schrift.klein.get(), farbe::Warnung,
             RectF(x0, y, b, S(20)));
        y += S(20);
    }

    m_inhaltHoehe = y + S(18) + m_scroll[6] - m_listenRect.Y;
    g.ResetClip();
    m_listeGeclippt = false;
}

} // namespace wd
