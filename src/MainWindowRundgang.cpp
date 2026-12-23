// MainWindowRundgang.cpp – Willkommens-Rundgang, Test-Bellen, Tagesbericht und die Sicherheitsliste der Statusseite
#include "MainWindow.h"
#include "MainWindowIntern.h"
#include "Statistik.h"

using namespace Gdiplus;

namespace wd {

using namespace intern;

namespace {

struct Seite {
    const wchar_t* titel;
    HundZustand hund;
    std::vector<const wchar_t*> zeilen;
};

const std::vector<Seite>& Seiten() {
    static const std::vector<Seite> s = {
        {L"Hallo, ich bin %s!", HundZustand::Wachsam,
         {L"Ich passe auf deinen PC auf: leise, im Hintergrund, nur auf deinem Rechner.",
          L"Wenn nichts passiert, ist alles gut. Genau so soll es sein.",
          L"Ich melde mich nur, wenn etwas Ungewöhnliches passiert.",
          L"Nichts verlässt deinen PC: keine Cloud, keine Telemetrie, kein Treiber."}},
        {L"Worauf ich achte", HundZustand::Aufmerksam,
         {L"Programme: neue, unsignierte oder aus Temp und Downloads gestartete.",
          L"Autostart: was sich heimlich beim Windows-Start einnistet.",
          L"Netzwerk: wer ins Internet funkt und wer auf Verbindungen wartet.",
          L"Kamera und Mikrofon, Fernzugriff (AnyDesk & Co.) und der Windows-Schutz.",
          L"Ich bin kein Virenscanner: Windows Defender bleibt dein Schutz."}},
        {L"Wenn ich knurre oder belle", HundZustand::Alarm,
         {L"Knurren heißt: kurz ansehen. Bellen heißt: bitte jetzt prüfen.",
          L"Du siehst, was, wo und warum. Ein Klick auf die Karte zeigt Details.",
          L"Vertrauen: du kennst es. Beenden: stoppt es. Quarantäne: sperrt es weg.",
          L"Ich verändere nie etwas von selbst. Du entscheidest."}},
        {L"Probier es gleich aus", HundZustand::Wachsam,
         {L"Test-Bellen zeigt dir einen harmlosen Übungsalarm im Alarm-Log.",
          L"Die Gassi-Runde prüft deinen PC auf einmal und gibt eine Schulnote.",
          L"Dateien ins Fenster ziehen: Ich beschnuppere sie, bevor du sie öffnest.",
          L"Fenster zu? Ich wache im Tray (neben der Uhr) weiter."}},
    };
    return s;
}

} // namespace

void MainWindow::RundgangPruefen() {
    if (m_rundgang || m_lernSuche || !m_lernen.empty()) return;
    if (!m_whitelist.HoleEinstellungen().rundgangGezeigt) m_rundgang = 1;
}

void MainWindow::RundgangBeenden() {
    m_rundgang = 0;
    Einstellungen e = m_whitelist.HoleEinstellungen();
    if (!e.rundgangGezeigt) {
        e.rundgangGezeigt = true;
        m_whitelist.SetzeEinstellungen(e);
    }
}

void MainWindow::RundgangZeichnen(Graphics& g, float breite, float hoehe) {
    m_bereiche.clear();
    m_daumen = RectF();
    SetRectEmpty(&m_hundRect);
    SolidBrush dunkel(GdiFarbe(0x000000, 190));
    g.FillRectangle(&dunkel, 0.0f, 0.0f, breite, hoehe);

    const Seite& seite = Seiten()[static_cast<size_t>(std::clamp(m_rundgang, 1, kRundgangSeiten) - 1)];
    const float b = std::min(S(800), breite - S(60));
    const float h = std::min(S(350), hoehe - S(30));
    RectF karte((breite - b) / 2, (hoehe - h) / 2, b, h);
    RundFuellen(g, karte, S(16), GdiFarbe(farbe::Karte));
    RundRahmen(g, karte, S(16), GdiFarbe(farbe::Akzent, 130), S(1.3f));

    HundZeichnen(g, RectF(karte.X + S(26), karte.Y + S(34), S(130), S(130)), seite.hund, false);

    std::wstring titel = seite.titel;
    if (const auto pos = titel.find(L"%s"); pos != std::wstring::npos)
        titel.replace(pos, 2, HundName().empty() ? std::wstring(L"dein Wachhund") : HundName());
    const float tx = karte.X + S(180), tb = b - S(180) - S(28);
    Text(g, titel, m_schrift.zustand.get(), farbe::Akzent, RectF(tx, karte.Y + S(26), tb, S(44)));
    float y = karte.Y + S(86);
    for (const wchar_t* z : seite.zeilen) {
        Text(g, z, m_schrift.normalText.get(), farbe::Text, RectF(tx, y, tb, S(28)));
        y += S(34);
    }

    // Seitenpunkte
    float px = karte.X + S(28);
    const float py = karte.GetBottom() - S(36);
    for (int i = 1; i <= kRundgangSeiten; ++i, px += S(18)) {
        SolidBrush punkt(GdiFarbe(i == m_rundgang ? farbe::Akzent : farbe::Rahmen));
        g.FillEllipse(&punkt, px, py + S(8), S(10), S(10));
    }

    const float ky = karte.GetBottom() - S(48);
    const bool letzte = m_rundgang >= kRundgangSeiten;
    float links = karte.GetRight() - S(24);
    if (letzte) {
        links = Knopf(g, links, ky, L"Fertig", Primaer, Aktion::RundgangEnde) - S(8);
        links = Knopf(g, links, ky, L"Gassi-Runde", Sekundaer, Aktion::GassiStarten, 1) - S(8);
        Knopf(g, links, ky, L"Test-Bellen", Erfolg, Aktion::TestBellen, 1);
    } else {
        links = Knopf(g, links, ky, L"Weiter", Primaer, Aktion::RundgangWeiter) - S(8);
        if (m_rundgang > 1) links = Knopf(g, links, ky, L"Zurück", Sekundaer, Aktion::RundgangZurueck) - S(8);
        KnopfLinks(g, karte.X + S(110), ky, L"Überspringen", Sekundaer, Aktion::RundgangEnde);
    }
}

// ---------------------------------------------------------------------------------------------
// Test-Bellen: ein harmloser Übungsalarm, damit man einmal sieht, wie ein Fund aussieht
// ---------------------------------------------------------------------------------------------
void MainWindow::TestBellen() {
    Ereignis e;
    e.id = ++m_uebungId;
    GetLocalTime(&e.zeit);
    e.kategorie = Kategorie::Prozess;
    e.schwere = Schwere::Alarm;
    e.titel = L"Übung: Unbekanntes Programm „test-programm.exe“ gestartet";
    e.detail = L"Das ist nur ein Test, mit deinem PC ist alles in Ordnung. So sieht ein echter Fund aus. "
               L"Bei echten Funden stehen hier Knöpfe zum Vertrauen, Beenden und Wegsperren (Quarantäne).";
    e.eltern = L"Duncan's Watchdog";
    e.ursache = L"Du hast „Test-Bellen“ gedrückt. So sieht ein echter Fund aus.";
    m_ereignisse.push_front(std::move(e));
    ++m_ereignisseGesamt;
    m_tab = 0;
    m_filter = 0; // sonst bliebe die Übung hinter Filter oder Suche verborgen
    m_suche.clear();
    m_scroll[0] = 0;
    ZustandAktualisieren();
    if (m_whitelist.HoleEinstellungen().benachrichtigungen)
        Benachrichtigen(L"Test-Bellen", L"Übung: So meldet sich der Wachhund bei einem echten Alarm.", true);
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

// ---------------------------------------------------------------------------------------------
// Tagesbericht: einmal pro Minute festhalten, wie lange der Hund auf Wache war und was er beobachtet hat
// ---------------------------------------------------------------------------------------------
void MainWindow::TagesberichtSchritt() {
    if (m_engine.IstPausiert()) return;
    if (++m_wachSekunden % 60 != 0) return;
    TatZaehlen(Tat::Wachminuten, 1);
    const uint64_t starts = m_engine.StartZaehler();
    if (starts > m_startStandGezaehlt) TatZaehlen(Tat::Programmstarts, static_cast<int>(std::min<uint64_t>(starts - m_startStandGezaehlt, 100000)));
    m_startStandGezaehlt = starts;
}

// ---------------------------------------------------------------------------------------------
// Statusseite: "Heute" und die Liste der Windows-Sicherheitseinstellungen
// ---------------------------------------------------------------------------------------------
void MainWindow::SicherheitZeichnen(Graphics& g, float x, float& y, float breite) {
    if (m_sicherheit.empty() || GetTickCount64() - m_sicherheitZeit > 30000) {
        m_sicherheit.clear();
        for (auto& p : SicherheitPruefen()) m_sicherheit.push_back({p.stufe, std::move(p.text)});
        std::stable_sort(m_sicherheit.begin(), m_sicherheit.end(), [](const Pruefpunkt& a, const Pruefpunkt& b) { return a.stufe > b.stufe; });
        m_sicherheitZeit = GetTickCount64();
    }
    Text(g, L"Windows-Sicherheit", m_schrift.ueberschrift.get(), farbe::Text, RectF(x, y, breite * 0.5f, S(28)));
    Knopf(g, x + breite, y, L"Alles prüfen", Sekundaer, Aktion::GassiStarten);
    y += S(38);
    const float zh = S(30);
    RectF karte(x, y, breite, zh * static_cast<float>(m_sicherheit.size()) + S(16));
    RundFuellen(g, karte, S(12), GdiFarbe(farbe::Karte));
    float zy = y + S(8);
    for (const auto& p : m_sicherheit) {
        const uint32_t f = p.stufe == 0 ? farbe::Sicher : p.stufe == 1 ? farbe::Warnung : farbe::Alarm;
        Text(g, p.stufe == 0 ? L"✓" : p.stufe == 1 ? L"!" : L"✕", m_schrift.fett.get(), f, RectF(x + S(18), zy, S(22), zh));
        Text(g, p.text, m_schrift.normalText.get(), p.stufe == 0 ? farbe::TextGedimmt : farbe::Text,
             RectF(x + S(46), zy, breite - S(64), zh));
        zy += zh;
    }
    y += karte.Height;
}

} // namespace wd
