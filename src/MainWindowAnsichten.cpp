// MainWindowAnsichten.cpp – die Tabs
#include "MainWindow.h"
#include "MainWindowIntern.h"
#include "Erklaerung.h"
#include "Quarantaene.h"

using namespace Gdiplus;

namespace wd {

using namespace intern;

namespace {
// Bekannte Ports in Klartext, damit „…:443“ nicht nach Geheimcode aussieht
const wchar_t* PortDienst(uint16_t port) {
    switch (port) {
    case 80: return L"Web";
    case 443: return L"Web, verschlüsselt";
    case 8080: case 8443: return L"Web";
    case 53: case 853: return L"Namensauflösung";
    case 22: return L"SSH";
    case 25: case 465: case 587: return L"Mail senden";
    case 110: case 995: case 143: case 993: return L"Mail abrufen";
    case 123: return L"Uhrzeit";
    case 3389: return L"Remotedesktop";
    case 445: case 139: return L"Dateifreigabe";
    case 5222: case 5228: return L"Push-Dienst";
    case 3478: case 3479: return L"Anruf/Video";
    case 1935: return L"Streaming";
    default: return nullptr;
    }
}
} // namespace

// ---------------------------------------------------------------------------
// Tab 1: Alarm-Log
// ---------------------------------------------------------------------------
void MainWindow::AlarmLogZeichnen(Graphics& g, float breite, float hoehe) {
    const float rand = S(24);
    const float kopf = S(68);

    // --- Status-Karte ----------------------------------------------------------
    RectF karte(rand, kopf + S(18), breite - 2 * rand, S(158));
    const uint32_t zf = ZustandsFarbe(m_zustand);
    RundFuellen(g, karte, S(14), GdiFarbe(farbe::Karte));
    {
        // Leichter Farbschein der aktuellen Stimmung hinter dem Emblem
        GraphicsPath schein;
        schein.AddEllipse(karte.X - S(30), karte.Y - S(40), S(240), S(240));
        PathGradientBrush pg(&schein);
        pg.SetCenterColor(GdiFarbe(zf, 46));
        Color aussen = GdiFarbe(zf, 0);
        INT anzahl = 1;
        pg.SetSurroundColors(&aussen, &anzahl);
        GraphicsPath kartePfad;
        RundPfad(kartePfad, karte, S(14));
        Region clip(&kartePfad);
        g.SetClip(&clip);
        g.FillPath(&pg, &schein);
        g.ResetClip();
    }
    RundRahmen(g, karte, S(14), GdiFarbe(zf, 90), S(1.2f));

    m_hundRect = {static_cast<LONG>(karte.X + S(6)), static_cast<LONG>(karte.Y + S(3)),
                  static_cast<LONG>(karte.X + S(166)), static_cast<LONG>(karte.GetBottom() - S(3))};
    if (!m_teilbild) { // ein Ausschnitt enthält den Hintergrund nicht vollständig
        g.Flush(FlushIntentionSync);
        HDC dc = g.GetHDC();
        HintergrundMerken(dc);
        g.ReleaseHDC(dc);
        m_pose = PoseBerechnen(m_zustand, GetTickCount64());
    }
    if (m_bissStart)
        HundZeichnen(g, RectF(karte.X + S(16), karte.Y + S(9), S(140), S(140)), m_bissZustand, true, AktuellerBiss());
    else
        HundZeichnen(g, RectF(karte.X + S(16), karte.Y + S(9), S(140), S(140)), m_zustand, true, m_pose);

    // Knöpfe rechts
    float knopfRechts = karte.GetRight() - S(22);
    bool pausiert = m_engine.IstPausiert();
    float l1 = Knopf(g, knopfRechts, karte.Y + S(44), pausiert ? L"Überwachung fortsetzen" : L"Überwachung pausieren",
                     Primaer, Aktion::PauseUmschalten);
    float l2 = Knopf(g, knopfRechts, karte.Y + S(84), L"Log leeren", Sekundaer, Aktion::Leeren);
    l2 = Knopf(g, l2 - S(8), karte.Y + S(84), L"Datei beschnuppern", Sekundaer, Aktion::DateiWaehlen);
    float l3 = Knopf(g, knopfRechts, karte.Y + S(120), L"Bericht exportieren", Sekundaer, Aktion::Exportieren);
    float l4 = Knopf(g, l3 - S(8), karte.Y + S(120), L"Gassi-Runde", Sekundaer, Aktion::GassiStarten);
    float textRechts = std::min({l1, l2, l4}) - S(20);

    float tx = karte.X + S(172);
    float tb = std::max(S(100), textRechts - tx);
    Text(g, HundName().empty() ? std::wstring(L"STATUS DES WACHHUNDS") : L"STATUS VON " + HundName(), m_schrift.badge.get(), farbe::TextGedimmt, RectF(tx, karte.Y + S(18), tb, S(18)));
    Text(g, ZustandsTitel(m_zustand), m_schrift.zustand.get(), zf, RectF(tx, karte.Y + S(38), tb, S(40)));
    const std::wstring ende = PauseEnde();
    Text(g, ZustandsText(m_zustand) + (ende.empty() ? L"" : L" " + ende), m_schrift.normalText.get(), farbe::Text, RectF(tx, karte.Y + S(80), tb, S(22)));

    size_t alarme = 0, warnungen = 0;
    for (const auto& e : m_ereignisse) {
        if (e.vertraut) continue;
        if (e.schwere == Schwere::Alarm) ++alarme;
        else if (e.schwere == Schwere::Warnung) ++warnungen;
    }
    float cx = tx;
    float cy = karte.Y + S(114);
    cx += Abzeichen(g, cx, cy, std::to_wstring(m_ereignisseGesamt) + (m_ereignisseGesamt == 1 ? L" Ereignis" : L" Ereignisse"),
                    farbe::Akzent) + S(8);
    cx += Abzeichen(g, cx, cy, std::to_wstring(alarme) + (alarme == 1 ? L" Alarm" : L" Alarme"), farbe::Alarm) + S(8);
    cx += Abzeichen(g, cx, cy, std::to_wstring(warnungen) + (warnungen == 1 ? L" Warnung" : L" Warnungen"), farbe::Warnung) + S(8);
    if (!m_geraete.empty() && textRechts - cx > S(80))
        Text(g, L"● " + m_geraete, m_schrift.badge.get(), farbe::Alarm, RectF(cx, cy, textRechts - cx, S(22)));

    // --- Liste der Funde --------------------------------------------------------
    float ly = karte.GetBottom() + S(22);
    Text(g, L"Funde", m_schrift.ueberschrift.get(), farbe::Text, RectF(rand, ly, S(200), S(24)));
    const wchar_t* const filterNamen[] = {L"Alle", L"Autostart", L"Prozesse", L"Netzwerk"};
    float fx = rand + S(70);
    for (int i = 0; i < 4; ++i)
        fx = KnopfLinks(g, fx, ly - S(2), filterNamen[i], m_filter == i ? Primaer : Sekundaer, Aktion::FilterSetzen,
                        static_cast<uint64_t>(i)) + S(6);

    RectF feld(std::max(fx + S(12), breite - rand - S(300)), ly - S(2), 0, S(28));
    feld.Width = breite - rand - feld.X;
    RundFuellen(g, feld, S(7), GdiFarbe(farbe::Karte));
    RundRahmen(g, feld, S(7), GdiFarbe(m_suche.empty() ? farbe::Rahmen : farbe::Akzent), S(1));
    Text(g, m_suche.empty() ? std::wstring(L"Zum Suchen einfach lostippen …") : m_suche + L"▏", m_schrift.klein.get(),
         m_suche.empty() ? farbe::TextGedimmt : farbe::Text, RectF(feld.X + S(10), feld.Y, feld.Width - S(44), feld.Height));
    if (!m_suche.empty()) {
        RectF x(feld.GetRight() - S(28), feld.Y, S(28), feld.Height);
        Text(g, L"✕", m_schrift.klein.get(), farbe::TextGedimmt, x, false, StringAlignmentCenter);
        BereichMerken(x, Aktion::SucheLeeren);
    }

    std::vector<const Ereignis*> sichtbar;
    const std::wstring such = Klein(m_suche);
    for (const auto& e : m_ereignisse) {
        if (m_filter != 0 && static_cast<int>(e.kategorie) != m_filter && e.auch != m_filter) continue;
        if (!such.empty() && !Enthaelt(Klein(e.titel + L" " + e.pfad + L" " + e.detail), such)) continue;
        sichtbar.push_back(&e);
    }

    m_listenRect = RectF(rand, ly + S(36), breite - 2 * rand, std::max(S(40), hoehe - (ly + S(36)) - S(18)));

    const float kh = S(144), abstand = S(10);
    m_inhaltHoehe = static_cast<float>(sichtbar.size()) * (kh + abstand);

    if (sichtbar.empty() && !m_ereignisse.empty()) {
        Text(g, L"Keine Funde passen zu Filter und Suche.", m_schrift.fett.get(), farbe::TextGedimmt,
             RectF(m_listenRect.X, m_listenRect.Y + S(24), m_listenRect.Width, S(22)), false, StringAlignmentCenter);
        return;
    }
    if (m_ereignisse.empty()) {
        RectF leer(m_listenRect.X, m_listenRect.Y, m_listenRect.Width, S(140));
        RundFuellen(g, leer, S(12), GdiFarbe(farbe::Karte, 120));
        HundZeichnen(g, RectF(leer.X + leer.Width / 2 - S(26), leer.Y + S(22), S(52), S(52)),
                     m_engine.IstPausiert() ? HundZustand::Schlafend : HundZustand::Wachsam, false);
        Text(g, m_engine.IstPausiert() ? L"Die Überwachung ist pausiert." : L"Keine Funde – der Wachhund hält Wache.",
             m_schrift.fett.get(), farbe::Text, RectF(leer.X, leer.Y + S(84), leer.Width, S(22)), false, StringAlignmentCenter);
        Text(g, L"Neue Autostart-Einträge, verdächtige Prozesse und unsignierte Netzwerkverbindungen erscheinen hier.",
             m_schrift.klein.get(), farbe::TextGedimmt, RectF(leer.X + S(20), leer.Y + S(108), leer.Width - S(40), S(20)),
             false, StringAlignmentCenter);
        return;
    }

    m_scroll[0] = std::clamp(m_scroll[0], 0.0f, std::max(0.0f, m_inhaltHoehe - m_listenRect.Height));
    g.SetClip(m_listenRect);
    m_listeGeclippt = true;
    size_t erster = static_cast<size_t>(m_scroll[0] / (kh + abstand));
    for (size_t i = erster; i < sichtbar.size(); ++i) {
        float y = m_listenRect.Y + static_cast<float>(i) * (kh + abstand) - m_scroll[0];
        if (y > m_listenRect.GetBottom()) break;
        EreignisKarteZeichnen(g, *sichtbar[i], RectF(m_listenRect.X, y, m_listenRect.Width - S(16), kh));
    }
    g.ResetClip();
    m_listeGeclippt = false;
}

void MainWindow::EreignisKarteZeichnen(Graphics& g, const Ereignis& e, const RectF& karte) {
    const uint32_t sf = SchwereFarbe(e);
    RundFuellen(g, karte, S(10), GdiFarbe(farbe::Karte));
    RundRahmen(g, karte, S(10), GdiFarbe(e.schwere == Schwere::Alarm && !e.vertraut ? Mischen(farbe::Rahmen, farbe::Alarm, 0.35f)
                                                                                      : farbe::Rahmen),
               S(1));
    RundFuellen(g, RectF(karte.X, karte.Y + S(14), S(4), karte.Height - S(28)), S(2), GdiFarbe(sf));

    const float x0 = karte.X + S(20);
    const float rechts = karte.GetRight() - S(16);
    const float zeile1 = karte.Y + S(14);

    // Klick auf die Karte öffnet die Details (Knöpfe liegen darüber und haben Vorrang)
    BereichMerken(karte, Aktion::DetailsZeigen, e.id);
    Text(g, L"Details ▸", m_schrift.klein.get(), Hover(karte) ? farbe::Akzent : farbe::TextGedimmt,
         RectF(rechts - S(80), karte.Y + S(46), S(80), S(22)), false, StringAlignmentFar);

    // Aktions-Knöpfe (rechts oben)
    float knopfLinks = Knopf(g, rechts, zeile1 - S(3), L"Gesehen", Sekundaer, Aktion::Gesehen, e.id) - S(8);
    if (e.pid && e.kategorie != Kategorie::Autostart && m_engine.ProzessLaeuft(e.pid))
        knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Prozess beenden", Gefahr, Aktion::ProzessBeenden, e.id, e.pid, e.pfad) - S(8);
    if (VertrauenHilft(e) && !e.vertraut && e.schwere != Schwere::Info)
        knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Vertrauen (Whitelist)", Erfolg, Aktion::Vertrauen, e.id, 0, e.pfad) - S(8);
    if (!e.vertraut && !e.nurBefehl && e.schwere != Schwere::Info && QuarantaeneErlaubt(e.pfad))
        knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Quarantäne", Gefahr, Aktion::InQuarantaene, e.id, 0, e.pfad) - S(8);
    // Bei signierten Programmen hält das Vertrauen in den Hersteller besser als das in den Ordner
    if (!e.vertraut && e.schwere != Schwere::Info && HerstellerZaehlt(e) && e.signatur.IstSigniert() &&
        WhitelistManager::HerausgeberErlaubt(e.signatur.herausgeber))
        knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Hersteller vertrauen", Erfolg, Aktion::HerstellerVertrauen, e.id, 0,
                           e.signatur.herausgeber) - S(8);
    else if (VertrauenHilft(e) && !e.vertraut && e.schwere != Schwere::Info && !OrdnerZuBreit(OrdnerVon(e.pfad)))
        knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Ordner vertrauen", Erfolg, Aktion::OrdnerVertrauen, e.id, 0,
                           OrdnerVon(e.pfad)) - S(8);
    if (e.nurBefehl && e.pfad.empty() && m_ablageNummer && GetClipboardSequenceNumber() == m_ablageNummer)
        knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Zwischenablage leeren", Gefahr, Aktion::ZwischenablageLeeren, e.id) - S(8);
    if (e.autostartOrt >= 0) {
        const bool aktiv = WatchdogEngine::AutostartIstAktiv(e.autostartOrt, e.autostartName);
        knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), aktiv ? L"Deaktivieren" : L"Wieder aktivieren",
                           aktiv ? Gefahr : Sekundaer, Aktion::AutostartUmschalten,
                           static_cast<uint64_t>(e.autostartOrt), 0, e.autostartName) - S(8);
    }
    if (!e.pfad.empty())
        knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Ordner öffnen", Sekundaer, Aktion::OrdnerOeffnen, e.id, 0, e.pfad) - S(8);

    // Zeitstempel + Abzeichen (links oben), nur so viele wie Platz haben
    float x = x0;
    std::wstring zeit = Zeitstempel(e.zeit);
    float zb = TextBreite(g, zeit, m_schrift.klein.get());
    Text(g, zeit, m_schrift.klein.get(), farbe::TextGedimmt, RectF(x, zeile1, zb + S(2), S(22)));
    x += zb + S(12);

    auto abzeichenWennPlatz = [&](const std::wstring& t, uint32_t c) {
        float b = TextBreite(g, t, m_schrift.badge.get()) + S(18);
        if (x + b > knopfLinks - S(4)) return;
        x += Abzeichen(g, x, zeile1, t, c) + S(6);
    };
    if (e.anzahl > 1) abzeichenWennPlatz(std::to_wstring(e.anzahl) + L"×", farbe::Akzent);
    abzeichenWennPlatz(KategorieText(e.kategorie), KategorieFarbe(e.kategorie));
    if (e.auch >= 0) abzeichenWennPlatz(KategorieText(static_cast<Kategorie>(e.auch)), KategorieFarbe(static_cast<Kategorie>(e.auch)));
    if (e.schwere == Schwere::Alarm && !e.vertraut) abzeichenWennPlatz(L"Alarm", farbe::Alarm);
    if (e.vertraut) abzeichenWennPlatz(L"Vertraut", farbe::Sicher);
    if (!e.pfad.empty() && e.kategorie != Kategorie::System && e.schwere != Schwere::Info)
        abzeichenWennPlatz(SignaturAbzeichen(e.signatur), SignaturFarbe(e.signatur));

    // Titel, Pfad, Details
    const float tb = rechts - x0;
    Text(g, e.titel, m_schrift.fett.get(), farbe::Text, RectF(x0, karte.Y + S(46), tb - S(90), S(22)));
    float y = karte.Y + S(72);
    if (!e.pfad.empty()) {
        Text(g, e.pfad, m_schrift.klein.get(), Mischen(farbe::Text, farbe::TextGedimmt, 0.45f), RectF(x0, y, tb, S(18)), true);
        y += S(22);
    }
    // Letzte Zeile: "Ist das schlimm?"
    const std::wstring urteil = Einschaetzung(e);
    const uint32_t urteilFarbe = BeginntMit(urteil, L"Ernst") ? farbe::Alarm : BeginntMit(urteil, L"Kurz") ? farbe::Warnung : farbe::Sicher;
    Text(g, urteil, m_schrift.badge.get(), urteilFarbe, RectF(x0, karte.Y + S(116), tb, S(18)));
    if (!e.ursache.empty() && !e.nurBefehl) // beim Befehl ist der Grund wichtiger als der Auslöser
        Text(g, L"Warum: " + e.ursache, m_schrift.klein.get(), farbe::Akzent, RectF(x0, y, tb, S(18)));
    else if (!e.detail.empty())
        Text(g, e.detail, m_schrift.klein.get(), farbe::TextGedimmt, RectF(x0, y, tb, S(18)));
}

// ---------------------------------------------------------------------------
// Tab 2: Netzwerk-Monitor
// ---------------------------------------------------------------------------
void MainWindow::NetzwerkZeichnen(Graphics& g, float breite, float hoehe) {
    const float rand = S(24);
    const float kopf = S(68);

    size_t verbindungen = 0, auffaellig = 0;
    for (const auto& p : m_netz) {
        verbindungen += p.verbindungen.size();
        if (p.IstAuffaellig()) ++auffaellig;
    }

    float kr = Knopf(g, breite - rand, kopf + S(20), L"Lauschende Ports", m_zeigeLauscher ? Primaer : Sekundaer,
                     Aktion::NetzAnsicht, 1) - S(6);
    Knopf(g, kr, kopf + S(20), L"Verbindungen", m_zeigeLauscher ? Sekundaer : Primaer, Aktion::NetzAnsicht, 0);
    if (m_zeigeLauscher) {
        LauscherZeichnen(g, breite, hoehe);
        return;
    }
    Text(g, L"Programme mit Internetverbindungen", m_schrift.ueberschrift.get(), farbe::Text,
         RectF(rand, kopf + S(18), S(500), S(26)));

    std::wstring unter;
    uint32_t unterFarbe = farbe::TextGedimmt;
    if (m_engine.IstPausiert()) {
        unter = L"Die Überwachung ist pausiert – die Liste wird nicht aktualisiert.";
        unterFarbe = farbe::Schlafend;
    } else if (!m_engine.SensorAktiv(Sensor::Netzwerk)) {
        unter = L"Der Netzwerk-Wächter ist ausgeschaltet (Tab „Einstellungen“).";
        unterFarbe = farbe::Warnung;
    } else {
        unter = std::to_wstring(m_netz.size()) + (m_netz.size() == 1 ? L" Programm" : L" Programme") + L"  ·  " +
                std::to_wstring(verbindungen) + L" ausgehende Verbindungen  ·  " + std::to_wstring(auffaellig) +
                L" ohne Signatur  ·  Stand " + (m_netzZeit.wYear ? ZeitText(m_netzZeit, false) : std::wstring(L"–"));
    }
    Text(g, unter, m_schrift.klein.get(), unterFarbe, RectF(rand, kopf + S(46), breite - 2 * rand, S(20)));

    m_listenRect = RectF(rand, kopf + S(80), breite - 2 * rand, std::max(S(40), hoehe - kopf - S(80) - S(18)));
    const float kh = S(116), abstand = S(10);
    m_inhaltHoehe = static_cast<float>(m_netz.size()) * (kh + abstand);

    if (m_netz.empty()) {
        RectF leer(m_listenRect.X, m_listenRect.Y, m_listenRect.Width, S(96));
        RundFuellen(g, leer, S(12), GdiFarbe(farbe::Karte, 120));
        Text(g, L"Keine ausgehenden Internetverbindungen gefunden.", m_schrift.fett.get(), farbe::Text,
             RectF(leer.X, leer.Y + S(24), leer.Width, S(22)), false, StringAlignmentCenter);
        Text(g, L"Verbindungen zu 127.0.0.1 und ins lokale Netz werden bewusst ausgeblendet.", m_schrift.klein.get(),
             farbe::TextGedimmt, RectF(leer.X, leer.Y + S(52), leer.Width, S(20)), false, StringAlignmentCenter);
        return;
    }

    m_scroll[1] = std::clamp(m_scroll[1], 0.0f, std::max(0.0f, m_inhaltHoehe - m_listenRect.Height));
    g.SetClip(m_listenRect);
    m_listeGeclippt = true;
    size_t erster = static_cast<size_t>(m_scroll[1] / (kh + abstand));
    for (size_t i = erster; i < m_netz.size(); ++i) {
        float y = m_listenRect.Y + static_cast<float>(i) * (kh + abstand) - m_scroll[1];
        if (y > m_listenRect.GetBottom()) break;
        const NetzProzess& p = m_netz[i];
        RectF karte(m_listenRect.X, y, m_listenRect.Width - S(16), kh);
        bool auff = p.IstAuffaellig();
        uint32_t streifen = p.vertraut ? farbe::Sicher
                          : auff ? farbe::Warnung
                          : p.signatur.IstSigniert() ? farbe::Akzent : farbe::Schlafend;

        RundFuellen(g, karte, S(10), GdiFarbe(farbe::Karte));
        RundRahmen(g, karte, S(10), GdiFarbe(auff ? Mischen(farbe::Rahmen, farbe::Warnung, 0.35f) : farbe::Rahmen), S(1));
        RundFuellen(g, RectF(karte.X, karte.Y + S(14), S(4), karte.Height - S(28)), S(2), GdiFarbe(streifen));

        const float x0 = karte.X + S(20);
        const float rechts = karte.GetRight() - S(16);
        const float zeile1 = karte.Y + S(14);

        float knopfLinks = rechts;
        knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Beenden", Gefahr, Aktion::ProzessBeenden, 0, p.pid, p.pfad) - S(8);
        if (!p.vertraut && !p.pfad.empty())
            knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Vertrauen", Erfolg, Aktion::Vertrauen, 0, 0, p.pfad) - S(8);
        if (!p.vertraut && !p.pfad.empty() && !OrdnerZuBreit(OrdnerVon(p.pfad)))
            knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Ordner vertrauen", Erfolg, Aktion::OrdnerVertrauen, 0, 0,
                               OrdnerVon(p.pfad)) - S(8);
        if (!p.pfad.empty())
            knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Ordner öffnen", Sekundaer, Aktion::OrdnerOeffnen, 0, 0, p.pfad) - S(8);

        float x = x0;
        float nb = std::min(TextBreite(g, p.name, m_schrift.fett.get()) + S(2), std::max(S(60), knopfLinks - x0 - S(260)));
        Text(g, p.name, m_schrift.fett.get(), farbe::Text, RectF(x, zeile1, nb, S(22)));
        x += nb + S(8);
        std::wstring pidText = L"PID " + std::to_wstring(p.pid);
        float pb = TextBreite(g, pidText, m_schrift.klein.get());
        Text(g, pidText, m_schrift.klein.get(), farbe::TextGedimmt, RectF(x, zeile1, pb + S(2), S(22)));
        x += pb + S(12);
        auto abzeichenWennPlatz = [&](const std::wstring& t, uint32_t c) {
            float b = TextBreite(g, t, m_schrift.badge.get()) + S(18);
            if (x + b > knopfLinks - S(4)) return;
            x += Abzeichen(g, x, zeile1, t, c) + S(6);
        };
        if (p.vertraut) abzeichenWennPlatz(L"Vertraut", farbe::Sicher);
        abzeichenWennPlatz(SignaturAbzeichen(p.signatur), SignaturFarbe(p.signatur));

        Text(g, p.pfad.empty() ? std::wstring(L"Pfad nicht lesbar (geschützter Prozess)") : p.pfad, m_schrift.klein.get(),
             Mischen(farbe::Text, farbe::TextGedimmt, 0.45f), RectF(x0, karte.Y + S(46), rechts - x0, S(18)), true);

        // Verbindungen als Chips (gleiche Ziele zusammengefasst, z. B. "1.2.3.4:443 ×2")
        std::vector<std::pair<std::wstring, int>> ziele;
        for (const auto& v : p.verbindungen) {
            std::wstring t = v.zielIp + L":" + std::to_wstring(v.zielPort);
            auto it = std::find_if(ziele.begin(), ziele.end(), [&](const auto& z) { return z.first == t; });
            if (it != ziele.end()) ++it->second;
            else ziele.emplace_back(t, 1);
        }
        float cx = x0;
        float cy = karte.Y + S(76);
        size_t gezeigt = 0;
        for (const auto& [ziel, anzahl] : ziele) {
            std::wstring t = ziel;
            if (const wchar_t* dienst = PortDienst(static_cast<uint16_t>(_wtoi(ziel.substr(ziel.rfind(L':') + 1).c_str())))) t += std::wstring(L" (") + dienst + L")";
            if (anzahl > 1) t += L"  ×" + std::to_wstring(anzahl);
            float b = TextBreite(g, t, m_schrift.badge.get()) + S(18);
            float reserve = gezeigt + 1 < ziele.size() ? S(96) : 0;
            if (cx + b + reserve > rechts) break;
            cx += Abzeichen(g, cx, cy, t, farbe::TextGedimmt) + S(6);
            ++gezeigt;
        }
        if (gezeigt < ziele.size())
            Abzeichen(g, cx, cy, L"+" + std::to_wstring(ziele.size() - gezeigt) + L" weitere", farbe::Akzent);
    }
    g.ResetClip();
    m_listeGeclippt = false;
}

void MainWindow::StartsZeichnen(Graphics& g, float breite, float hoehe) {
    const float rand = S(24), kopf = S(68);
    Text(g, L"Was wurde gestartet – und warum?", m_schrift.ueberschrift.get(), farbe::Text, RectF(rand, kopf + S(18), S(400), S(26)));
    Text(g, L"Alle Starts seit dem Wachhund läuft (max. 500, nicht gespeichert). Sehr kurze unter ½ Sekunde können fehlen.",
         m_schrift.klein.get(), farbe::TextGedimmt, RectF(rand, kopf + S(46), breite - 2 * rand, S(20)));

    float fx = breite - rand;
    const wchar_t* const namen[] = {L"Alle", L"Konsolen & Skripte", L"Unsigniert"};
    for (int i = 2; i >= 0; --i)
        fx = Knopf(g, fx, kopf + S(18), namen[i], m_startFilter == i ? Primaer : Sekundaer, Aktion::StartFilter,
                   static_cast<uint64_t>(i)) - S(6);

    std::vector<StartEintrag> liste = m_engine.StartProtokoll();
    std::erase_if(liste, [&](const StartEintrag& s) {
        if (m_startFilter == 1) return !s.konsole;
        if (m_startFilter == 2) return s.signatur.status != SignaturStatus::Unsigniert && s.signatur.status != SignaturStatus::Ungueltig;
        return false;
    });

    m_listenRect = RectF(rand, kopf + S(80), breite - 2 * rand, std::max(S(40), hoehe - kopf - S(80) - S(18)));
    const float kh = S(80), abstand = S(8);
    m_inhaltHoehe = static_cast<float>(liste.size()) * (kh + abstand);
    m_scroll[4] = std::clamp(m_scroll[4], 0.0f, std::max(0.0f, m_inhaltHoehe - m_listenRect.Height));
    if (liste.empty()) {
        Text(g, L"Noch nichts gestartet.", m_schrift.fett.get(), farbe::TextGedimmt,
             RectF(m_listenRect.X, m_listenRect.Y + S(24), m_listenRect.Width, S(22)), false, StringAlignmentCenter);
        return;
    }
    g.SetClip(m_listenRect);
    m_listeGeclippt = true;
    for (size_t i = static_cast<size_t>(m_scroll[4] / (kh + abstand)); i < liste.size(); ++i) {
        float y = m_listenRect.Y + static_cast<float>(i) * (kh + abstand) - m_scroll[4];
        if (y > m_listenRect.GetBottom()) break;
        const StartEintrag& s = liste[i];
        RectF karte(m_listenRect.X, y, m_listenRect.Width - S(16), kh);
        RundFuellen(g, karte, S(10), GdiFarbe(Hover(karte) ? farbe::KarteHover : farbe::Karte));
        RundFuellen(g, RectF(karte.X, karte.Y + S(12), S(4), karte.Height - S(24)), S(2), GdiFarbe(SignaturFarbe(s.signatur)));
        const float x0 = karte.X + S(20), rechts = karte.GetRight() - S(14);

        BereichMerken(karte, Aktion::StartDetails, 0, 0,
                      s.name + L"\n\nWarum: " + s.herkunft.ursache + L"\n\nStartkette: " + s.herkunft.kette + L"\n\nDatei: " +
                          (s.pfad.empty() ? std::wstring(L"–") : s.pfad) + L"\n\nBefehlszeile: " +
                          (s.herkunft.befehl.empty() ? std::wstring(L"–") : s.herkunft.befehl.substr(0, 900)));
        float kl = rechts;
        if (!s.pfad.empty()) kl = Knopf(g, rechts, karte.Y + S(8), L"Ordner öffnen", Sekundaer, Aktion::OrdnerOeffnen, 0, 0, s.pfad) - S(10);

        const std::wstring zeit = ZeitText(s.zeit, false);
        Text(g, zeit, m_schrift.klein.get(), farbe::TextGedimmt, RectF(x0, karte.Y + S(9), S(70), S(22)));
        const float nb = std::min(TextBreite(g, s.name, m_schrift.fett.get()) + S(2), S(280));
        Text(g, s.name, m_schrift.fett.get(), farbe::Text, RectF(x0 + S(72), karte.Y + S(9), nb, S(22)));
        float x = x0 + S(84) + nb;
        if (x + S(300) < kl) Abzeichen(g, x, karte.Y + S(9), SignaturAbzeichen(s.signatur), SignaturFarbe(s.signatur));
        Text(g, L"Warum: " + s.herkunft.ursache, m_schrift.klein.get(), farbe::Akzent, RectF(x0, karte.Y + S(35), kl - x0, S(18)));
        Text(g, s.herkunft.kette, m_schrift.klein.get(), farbe::TextGedimmt, RectF(x0, karte.Y + S(55), rechts - x0, S(18)));
    }
    g.ResetClip();
    m_listeGeclippt = false;
}

void MainWindow::LauscherZeichnen(Graphics& g, float breite, float hoehe) {
    const float rand = S(24), kopf = S(68);
    const auto liste = m_engine.LauscherSchnappschuss();
    Text(g, L"Wer wartet auf Verbindungen?", m_schrift.ueberschrift.get(), farbe::Text, RectF(rand, kopf + S(18), S(500), S(26)));
    Text(g, std::to_wstring(liste.size()) + L" offene TCP-Ports  ·  nur auf 127.0.0.1 lauschende sind ausgeblendet",
         m_schrift.klein.get(), farbe::TextGedimmt, RectF(rand, kopf + S(46), breite - 2 * rand, S(20)));

    m_listenRect = RectF(rand, kopf + S(80), breite - 2 * rand, std::max(S(40), hoehe - kopf - S(80) - S(18)));
    const float kh = S(62), abstand = S(8);
    m_inhaltHoehe = static_cast<float>(liste.size()) * (kh + abstand);
    m_scroll[1] = std::clamp(m_scroll[1], 0.0f, std::max(0.0f, m_inhaltHoehe - m_listenRect.Height));
    g.SetClip(m_listenRect);
    m_listeGeclippt = true;
    for (size_t i = static_cast<size_t>(m_scroll[1] / (kh + abstand)); i < liste.size(); ++i) {
        float y = m_listenRect.Y + static_cast<float>(i) * (kh + abstand) - m_scroll[1];
        if (y > m_listenRect.GetBottom()) break;
        const Lauscher& l = liste[i];
        RectF karte(m_listenRect.X, y, m_listenRect.Width - S(16), kh);
        const uint32_t streifen = l.vertraut ? farbe::Sicher : l.signatur.IstSigniert() ? farbe::Akzent : farbe::Warnung;
        RundFuellen(g, karte, S(10), GdiFarbe(farbe::Karte));
        RundFuellen(g, RectF(karte.X, karte.Y + S(12), S(4), karte.Height - S(24)), S(2), GdiFarbe(streifen));
        const float x0 = karte.X + S(20);
        float knopfLinks = karte.GetRight() - S(14);
        if (!l.pfad.empty())
            knopfLinks = Knopf(g, knopfLinks, karte.Y + S(17), L"Ordner öffnen", Sekundaer, Aktion::OrdnerOeffnen, 0, 0, l.pfad) - S(10);
        Text(g, std::to_wstring(l.port), m_schrift.ueberschrift.get(), farbe::Akzent, RectF(x0, karte.Y, S(70), kh));
        Text(g, l.name, m_schrift.fett.get(), farbe::Text, RectF(x0 + S(80), karte.Y + S(9), knopfLinks - x0 - S(80), S(22)));
        Text(g, l.pfad.empty() ? L"PID " + std::to_wstring(l.pid) : l.pfad, m_schrift.klein.get(), farbe::TextGedimmt,
             RectF(x0 + S(80), karte.Y + S(33), knopfLinks - x0 - S(80), S(20)), true);
    }
    g.ResetClip();
    m_listeGeclippt = false;
}

// ---------------------------------------------------------------------------
// Tab 3: Autostart-Übersicht
// ---------------------------------------------------------------------------
void MainWindow::AutostartZeichnen(Graphics& g, float breite, float hoehe) {
    const float rand = S(24);
    const float kopf = S(68);
    size_t aktive = 0;
    for (const auto& a : m_autostart) aktive += a.aktiv ? 1 : 0;

    Text(g, L"Programme, die mit Windows starten", m_schrift.ueberschrift.get(), farbe::Text,
         RectF(rand, kopf + S(18), breite - 2 * rand, S(26)));
    Text(g, std::to_wstring(m_autostart.size()) + (m_autostart.size() == 1 ? L" Eintrag  ·  " : L" Einträge  ·  ") +
                std::to_wstring(aktive) + L" aktiv  ·  Deaktivieren löscht nichts und ist jederzeit umkehrbar",
         m_schrift.klein.get(), farbe::TextGedimmt, RectF(rand, kopf + S(46), breite - 2 * rand, S(20)));

    m_listenRect = RectF(rand, kopf + S(80), breite - 2 * rand, std::max(S(40), hoehe - kopf - S(80) - S(18)));
    const float kh = S(96), abstand = S(10);
    m_inhaltHoehe = static_cast<float>(m_autostart.size()) * (kh + abstand);
    m_scroll[2] = std::clamp(m_scroll[2], 0.0f, std::max(0.0f, m_inhaltHoehe - m_listenRect.Height));

    static const wchar_t* const orte[] = {L"Nur du", L"Alle Benutzer", L"Alle Benutzer (32-Bit)", L"Dein Autostart-Ordner",
                                          L"Gemeinsamer Autostart-Ordner"};
    g.SetClip(m_listenRect);
    m_listeGeclippt = true;
    for (size_t i = static_cast<size_t>(m_scroll[2] / (kh + abstand)); i < m_autostart.size(); ++i) {
        float y = m_listenRect.Y + static_cast<float>(i) * (kh + abstand) - m_scroll[2];
        if (y > m_listenRect.GetBottom()) break;
        const AutostartEintrag& a = m_autostart[i];
        RectF karte(m_listenRect.X, y, m_listenRect.Width - S(16), kh);
        const bool vertraut = !a.ziel.empty() && !IstBefehlsWerkzeug(a.ziel) && (m_whitelist.IstVertraut(a.ziel) || m_whitelist.HerausgeberVertraut(a.ziel, a.signatur));
        const uint32_t streifen = !a.aktiv ? farbe::Schlafend
                                : vertraut || a.signatur.IstSigniert() ? farbe::Sicher : farbe::Warnung;
        RundFuellen(g, karte, S(10), GdiFarbe(farbe::Karte));
        RundRahmen(g, karte, S(10), GdiFarbe(farbe::Rahmen), S(1));
        RundFuellen(g, RectF(karte.X, karte.Y + S(14), S(4), karte.Height - S(28)), S(2), GdiFarbe(streifen));

        const float x0 = karte.X + S(20), rechts = karte.GetRight() - S(16), zeile1 = karte.Y + S(14);
        float knopfLinks = Knopf(g, rechts, zeile1 - S(3), a.aktiv ? L"Deaktivieren" : L"Wieder aktivieren",
                                 a.aktiv ? Gefahr : Sekundaer, Aktion::AutostartUmschalten,
                                 static_cast<uint64_t>(a.ort), 0, a.name) - S(8);
        if (!a.ziel.empty())
            knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Ordner öffnen", Sekundaer, Aktion::OrdnerOeffnen, 0, 0, a.ziel) - S(8);

        float x = x0;
        const float nb = std::min(TextBreite(g, a.name, m_schrift.fett.get()) + S(2), std::max(S(60), knopfLinks - x0 - S(200)));
        Text(g, a.name, m_schrift.fett.get(), a.aktiv ? farbe::Text : farbe::TextGedimmt, RectF(x, zeile1, nb, S(22)));
        x += nb + S(12);
        auto abzeichenWennPlatz = [&](const std::wstring& t, uint32_t f) {
            if (x + TextBreite(g, t, m_schrift.badge.get()) + S(18) > knopfLinks - S(4)) return;
            x += Abzeichen(g, x, zeile1, t, f) + S(6);
        };
        if (!a.aktiv) abzeichenWennPlatz(L"Deaktiviert", farbe::Schlafend);
        abzeichenWennPlatz(SignaturAbzeichen(a.signatur), SignaturFarbe(a.signatur));

        Text(g, a.befehl, m_schrift.klein.get(), Mischen(farbe::Text, farbe::TextGedimmt, 0.45f),
             RectF(x0, karte.Y + S(44), rechts - x0, S(18)), true);
        std::wstring ort = orte[a.ort];
        if (a.ort == 1 || a.ort == 2 || a.ort == 4) ort += L"  ·  Ändern braucht Administratorrechte";
        Text(g, ort, m_schrift.klein.get(), farbe::TextGedimmt, RectF(x0, karte.Y + S(66), rechts - x0, S(18)));
    }
    g.ResetClip();
    m_listeGeclippt = false;
}

// ---------------------------------------------------------------------------
// Tab 4: Sensoren & Whitelist
// ---------------------------------------------------------------------------
void MainWindow::EinstellungenZeichnen(Graphics& g, float breite, float hoehe) {
    const float rand = S(24);
    const float kopf = S(68);
    m_listenRect = RectF(rand, kopf + S(1), breite - 2 * rand, hoehe - kopf - S(1));
    m_scroll[3] = std::clamp(m_scroll[3], 0.0f, std::max(0.0f, m_inhaltHoehe - m_listenRect.Height));
    g.SetClip(m_listenRect);
    m_listeGeclippt = true;

    const float b = m_listenRect.Width - S(16);
    const float x0 = m_listenRect.X;
    float y = m_listenRect.Y + S(18) - m_scroll[3];
    const Einstellungen e = m_whitelist.HoleEinstellungen();

    struct Zeile { const wchar_t* titel; const wchar_t* text; bool an; Aktion a; uint64_t id; };
    auto zeilenKarte = [&](const Zeile* zeilen, size_t n) {
        const float zh = S(70);
        RectF karte(x0, y, b, zh * static_cast<float>(n));
        RundFuellen(g, karte, S(12), GdiFarbe(farbe::Karte));
        Pen trenner(GdiFarbe(farbe::Rahmen), S(1));
        for (size_t i = 0; i < n; ++i) {
            float zy = y + zh * static_cast<float>(i);
            if (i > 0) g.DrawLine(&trenner, x0 + S(20), zy, karte.GetRight() - S(20), zy);
            float tb = b - S(110);
            Text(g, zeilen[i].titel, m_schrift.fett.get(), farbe::Text, RectF(x0 + S(20), zy + S(13), tb, S(22)));
            Text(g, zeilen[i].text, m_schrift.klein.get(), farbe::TextGedimmt, RectF(x0 + S(20), zy + S(37), tb, S(20)));
            Schalter(g, karte.GetRight() - S(20) - S(44), zy + (zh - S(24)) / 2, zeilen[i].an, zeilen[i].a, zeilen[i].id);
        }
        y += karte.Height;
    };

    // --- Sensoren ---------------------------------------------------------------
    Text(g, L"Sensoren", m_schrift.ueberschrift.get(), farbe::Text, RectF(x0, y, b, S(24)));
    if (e.pausiert)
        Text(g, L"Gesamte Überwachung ist pausiert " + PauseEnde(), m_schrift.badge.get(), farbe::Schlafend, RectF(x0, y, b, S(24)), false,
             StringAlignmentFar);
    y += S(34);
    const Zeile sensoren[] = {
        {L"Revier- & Autostart-Wächter",
         L"Überwacht die Run-Schlüssel in HKCU/HKLM und die Autostart-Ordner in Echtzeit.", e.autostartWaechter,
         Aktion::SensorUmschalten, 0},
        {L"Prozess- & Signatur-Spürhund",
         L"Prüft jeden neuen Prozess auf kritische Startorte (Temp, Downloads, AppData) und digitale Signatur.",
         e.prozessSpuerhund, Aktion::SensorUmschalten, 1},
        {L"Netzwerk-Wächter", L"Ordnet ausgehende Internetverbindungen Programmen zu und hebt unsignierte hervor.",
         e.netzwerkWaechter, Aktion::SensorUmschalten, 2},
    };
    zeilenKarte(sensoren, 3);

    // --- Programm ---------------------------------------------------------------
    y += S(28);
    Text(g, L"Programm", m_schrift.ueberschrift.get(), farbe::Text, RectF(x0, y, b, S(24)));
    y += S(34);
    const Zeile optionen[] = {
        {L"Mit Windows starten", L"Startet den Wachhund nach der Anmeldung unauffällig im System-Tray.", e.mitWindowsStarten,
         Aktion::OptionUmschalten, 0},
        {L"Benachrichtigungen bei Alarm", L"Dringendes sofort. Ähnliches fasst er zusammen und meldet es höchstens alle fünf Minuten.",
         e.benachrichtigungen, Aktion::OptionUmschalten, 1},
        {L"Beim Start nach Updates suchen", L"Fragt einmal bei GitHub nach. Sonst geht nichts ins Netz.", e.updateHinweis,
         Aktion::OptionUmschalten, 2},
        {L"Spielmodus", L"Bei Vollbild stören nur echte Alarme. Den Rest meldet er danach.", e.spielmodus, Aktion::OptionUmschalten, 3},
        {L"Bewachter Knochen", L"Legt vier Köderdateien in „Dokumente“ und bellt, wenn sich jemand daran vergreift.", e.knochen,
         Aktion::OptionUmschalten, 4},
        {L"Entwicklermodus", L"Was Claude startet, wird nur still notiert. Autostart-Einträge melden sich weiterhin.",
         e.entwicklermodus, Aktion::OptionUmschalten, 5},
        {L"Zwischenablage-Wächter", L"Warnt, wenn du einen gefährlichen Befehl kopiert hast. Der Inhalt bleibt auf deinem PC und wird nie gespeichert.",
         e.zwischenablage, Aktion::OptionUmschalten, 6},
    };
    zeilenKarte(optionen, std::size(optionen));

    // --- Dein Hund ------------------------------------------------------------------
    y += S(28);
    Text(g, L"Dein Hund", m_schrift.ueberschrift.get(), farbe::Text, RectF(x0, y, b, S(24)));
    y += S(34);
    {
        RectF karte(x0, y, b, S(150));
        RundFuellen(g, karte, S(12), GdiFarbe(farbe::Karte));
        HundZeichnen(g, RectF(x0 + b - S(140), y + S(14), S(120), S(120)), HundZustand::Wachsam, false);
        Text(g, L"Name", m_schrift.fett.get(), farbe::Text, RectF(x0 + S(20), y + S(16), S(80), S(28)));
        RectF feld(x0 + S(110), y + S(16), S(260), S(28));
        RundFuellen(g, feld, S(7), GdiFarbe(farbe::Hintergrund));
        RundRahmen(g, feld, S(7), GdiFarbe(m_nameBearbeiten ? farbe::Akzent : farbe::Rahmen), S(1));
        std::wstring name = e.hundeName + (m_nameBearbeiten ? L"▏" : L"");
        Text(g, name.empty() ? std::wstring(L"Anklicken und tippen …") : name, m_schrift.normalText.get(),
             name.empty() ? farbe::TextGedimmt : farbe::Text, RectF(feld.X + S(10), feld.Y, feld.Width - S(20), feld.Height));
        BereichMerken(feld, Aktion::NameBearbeiten);
        Text(g, L"Rasse", m_schrift.fett.get(), farbe::Text, RectF(x0 + S(20), y + S(60), S(80), S(28)));
        float kx = x0 + S(110);
        const wchar_t* const rassen[] = {L"Dobermann", L"Beagle"};
        for (int i = 0; i < 2; ++i)
            kx = KnopfLinks(g, kx, y + S(60), rassen[i], e.rasse == i ? Primaer : Sekundaer, Aktion::RasseWaehlen,
                            static_cast<uint64_t>(i)) + S(8);
        Text(g, L"Fell", m_schrift.fett.get(), farbe::Text, RectF(x0 + S(20), y + S(104), S(80), S(28)));
        kx = x0 + S(110);
        for (int i = 0; i < 4; ++i)
            kx = KnopfLinks(g, kx, y + S(104), kFellNamen[i], e.fell == i ? Primaer : Sekundaer, Aktion::FellWaehlen,
                            static_cast<uint64_t>(i)) + S(8);
        y += karte.Height;
    }

    // --- Rudel-Whitelist ----------------------------------------------------------
    y += S(28);
    Text(g, L"Rudel-Whitelist", m_schrift.ueberschrift.get(), farbe::Text, RectF(x0, y, b * 0.5f, S(28)));
    float kr = Knopf(g, x0 + b, y, L"Programm hinzufügen", Sekundaer, Aktion::ProgrammHinzufuegen) - S(8);
    kr = Knopf(g, kr, y, L"Ordner hinzufügen", Primaer, Aktion::OrdnerHinzufuegen) - S(8);
    Knopf(g, kr, y, L"Aufräumen", Sekundaer, Aktion::WhitelistAufraeumen);
    y += S(36);
    Text(g, L"Diese Programme, Ordner und Hersteller lässt der Wachhund stillschweigend passieren. "
            L"Windows-Systempfade sind immer vertraut.",
         m_schrift.klein.get(), farbe::TextGedimmt, RectF(x0, y, b, S(20)));
    y += S(30);

    auto ordner = m_whitelist.Ordner();
    auto programme = m_whitelist.Programme();
    const auto hersteller = m_whitelist.Herausgeber();
    const float zh = S(52);
    size_t n = ordner.size() + programme.size() + hersteller.size();
    RectF liste(x0, y, b, n ? zh * static_cast<float>(n) : S(64));
    RundFuellen(g, liste, S(12), GdiFarbe(farbe::Karte));
    if (n == 0) {
        Text(g, L"Noch keine vertrauenswürdigen Einträge. Nutze „Vertrauen“ an einem Fund oder füge oben Ordner hinzu.",
             m_schrift.normalText.get(), farbe::TextGedimmt, RectF(x0 + S(20), y, b - S(40), S(64)));
    } else {
        Pen trenner(GdiFarbe(farbe::Rahmen), S(1));
        size_t i = 0;
        auto eintrag = [&](const std::wstring& pfad, bool istOrdner, bool istHersteller = false) {
            float zy = y + zh * static_cast<float>(i);
            if (i > 0) g.DrawLine(&trenner, x0 + S(20), zy, x0 + b - S(20), zy);
            float ax = x0 + S(20);
            const bool riskant = istOrdner && OrdnerRiskant(pfad);
            float ab = Abzeichen(g, ax, zy + (zh - S(22)) / 2, riskant ? L"Riskant" : istHersteller ? L"Hersteller" : istOrdner ? L"Ordner" : L"Programm",
                                 riskant ? farbe::Warnung : istOrdner ? farbe::Akzent : farbe::Sicher);
            float kl = Knopf(g, x0 + b - S(20), zy + (zh - S(28)) / 2, L"Entfernen", Gefahr, Aktion::WhitelistEntfernen, 0, 0, pfad);
            float tx = ax + std::max(ab, S(84)) + S(12);
            Text(g, pfad, m_schrift.normalText.get(), farbe::Text, RectF(tx, zy, kl - S(12) - tx, zh), true);
            ++i;
        };
        for (const auto& h : hersteller) eintrag(h, false, true);
        for (const auto& o : ordner) eintrag(o, true);
        for (const auto& p : programme) eintrag(p, false);
    }
    y += liste.Height;

    // --- Quarantäne -----------------------------------------------------------------
    y += S(28);
    Text(g, L"Quarantäne", m_schrift.ueberschrift.get(), farbe::Text, RectF(x0, y, b * 0.5f, S(28)));
    y += S(36);
    const auto gefangen = QuarantaeneListe();
    if (gefangen.empty()) {
        Text(g, L"Leer. Verdächtige Dateien kannst du direkt an einem Fund hierher verschieben.", m_schrift.klein.get(),
             farbe::TextGedimmt, RectF(x0, y, b, S(20)));
        y += S(24);
    } else {
        for (const auto& q : gefangen) {
            RectF zeile(x0, y, b, S(54));
            RundFuellen(g, zeile, S(10), GdiFarbe(farbe::Karte));
            float kl = Knopf(g, x0 + b - S(14), y + S(13), L"Endgültig löschen", Gefahr, Aktion::EndgueltigLoeschen, 0, 0, q.datei) - S(8);
            kl = Knopf(g, kl, y + S(13), L"Wiederherstellen", Sekundaer, Aktion::Wiederherstellen, 0, 0, q.datei) - S(12);
            Text(g, q.original, m_schrift.normalText.get(), farbe::Text, RectF(x0 + S(18), y + S(7), kl - x0 - S(18), S(22)), true);
            Text(g, L"Gefangen am " + q.zeit, m_schrift.klein.get(), farbe::TextGedimmt, RectF(x0 + S(18), y + S(30), kl - x0 - S(18), S(18)));
            y += S(62);
        }
    }

    // --- Installation -------------------------------------------------------------
    y += S(28);
    Text(g, L"Installation", m_schrift.ueberschrift.get(), farbe::Text, RectF(x0, y, b * 0.5f, S(28)));
    if (!IstInstalliert()) Knopf(g, x0 + b, y, L"Installieren", Primaer, Aktion::Installieren);
    y += S(36);
    Text(g, IstInstalliert() ? std::wstring(L"Der Wachhund ist installiert und läuft aus seinem festen Zuhause.")
                             : L"Gibt dem Wachhund ein festes Zuhause mit Startmenü-Eintrag: " + OrdnerVon(InstallationsPfad()),
         m_schrift.klein.get(), farbe::TextGedimmt, RectF(x0, y, b, S(20)), true);
    y += S(24);

    // --- Datenspeicher ------------------------------------------------------------
    y += S(28);
    Text(g, L"Datenspeicher", m_schrift.ueberschrift.get(), farbe::Text, RectF(x0, y, b * 0.5f, S(28)));
    Knopf(g, x0 + b, y, L"Datenordner öffnen", Sekundaer, Aktion::DatenordnerOeffnen);
    y += S(36);
    Text(g, L"Alle Einstellungen, die Whitelist und das Log liegen portabel in: " + DatenOrdner(), m_schrift.klein.get(),
         farbe::TextGedimmt, RectF(x0, y, b, S(20)), true);
    y += S(40);

    m_inhaltHoehe = y + m_scroll[3] - m_listenRect.Y;
    g.ResetClip();
    m_listeGeclippt = false;
}

} // namespace wd
