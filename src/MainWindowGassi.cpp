// MainWindowGassi.cpp – "Gassi-Runde": der Hund läuft das Revier ab und gibt eine Schulnote
#include "MainWindow.h"
#include "MainWindowIntern.h"

#include <objbase.h>
#include <tlhelp32.h>

using namespace Gdiplus;

namespace wd {

using namespace intern;

namespace {
constexpr ULONGLONG kGassiDauer = 3600; // so lange läuft er mindestens, sonst sieht man nichts
const wchar_t* const kStationen[] = {L"Er schnüffelt an der Haustür (Firewall) …", L"Er prüft den Garten (Autostart) …",
                                     L"Er lauscht am Zaun (Netzwerk) …", L"Er sucht Fremde (Fernzugriff) …",
                                     L"Er zählt seine Knochen …"};
} // namespace

void MainWindow::GassiStarten() {
    if (m_gassi && m_gassiStart) return;
    if (m_gassiThread.joinable()) m_gassiThread.join();
    m_gassi = true;
    m_gassiPunkte.clear();
    m_gassiThreadPunkte.clear();
    m_gassiGeprueft = false;
    m_gassiStart = GetTickCount64();
    const bool knochen = m_whitelist.HoleEinstellungen().knochen;
    m_gassiThread = std::jthread([this, knochen] {
        const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
        auto& p = m_gassiThreadPunkte;
        auto zahl = [](size_t n, const wchar_t* eins, const wchar_t* viele) { return std::to_wstring(n) + L" " + (n == 1 ? eins : viele); };

        std::wstring aus;
        for (const auto& [name, e] : SchutzLesen())
            if (e.wert == L"aus") aus += (aus.empty() ? L"" : L", ") + name;
        p.push_back(aus.empty() ? Pruefpunkt{0, L"Echtzeitschutz und Firewall sind an."} : Pruefpunkt{2, L"Abgeschaltet: " + aus});

        size_t unsigniert = 0;
        for (const auto& a : WatchdogEngine::AutostartListe())
            if (a.aktiv && !a.signatur.IstSigniert() && !m_whitelist.IstVertraut(a.ziel)) ++unsigniert;
        p.push_back(unsigniert ? Pruefpunkt{1, zahl(unsigniert, L"Autostart-Eintrag", L"Autostart-Einträge") + L" ohne Signatur."}
                               : Pruefpunkt{0, L"Im Autostart steht nichts Unsigniertes, dem du nicht vertraust."});

        size_t netz = 0;
        for (const auto& n : m_engine.NetzwerkSchnappschuss())
            if (n.IstAuffaellig()) ++netz;
        if (m_engine.IstPausiert() || !m_engine.SensorAktiv(Sensor::Netzwerk))
            p.push_back({1, L"Netzwerk nicht geprüft: Der Netzwerk-Wächter ist aus oder pausiert."});
        else p.push_back(netz ? Pruefpunkt{1, zahl(netz, L"unsigniertes Programm ist", L"unsignierte Programme sind") + L" gerade im Netz."}
                         : Pruefpunkt{0, L"Kein unbekanntes Programm ist gerade im Netz."});

        std::wstring fern;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
                if (const FernzugriffArt* art = Fernzugriff(pe.szExeFile); art && fern.find(art->name) == std::wstring::npos)
                    fern += (fern.empty() ? L"" : L", ") + std::wstring(art->name);
            CloseHandle(snap);
        }
        p.push_back(fern.empty() ? Pruefpunkt{0, L"Kein Fernwartungsprogramm läuft."} : Pruefpunkt{1, L"Fernzugriff möglich: " + fern});

        if (const auto n = VersteckLesen(Versteck::Netzeinstellungen)) {
            const auto proxy = n->find(L"Proxy aktiv");
            const bool an = proxy != n->end() && proxy->second.wert == L"ja";
            p.push_back(an ? Pruefpunkt{1, L"Ein Proxy ist eingeschaltet – dein Internetverkehr läuft darüber."}
                           : Pruefpunkt{0, L"Kein Proxy eingeschaltet."});
        }
        if (knochen) {
            const std::wstring was = KnochenPruefen();
            p.push_back(was.empty() ? Pruefpunkt{0, L"Alle Knochen liegen unberührt."} : Pruefpunkt{2, L"Knochen: " + was});
        } else {
            p.push_back({0, L"Knochen nicht ausgelegt (unter „Einstellungen“ möglich)."});
        }
        size_t inOrdnung = 0;
        for (auto& s : SicherheitPruefen()) {
            if (s.stufe == 0) ++inOrdnung;
            else p.push_back({s.stufe, std::move(s.text)});
        }
        if (inOrdnung)
            p.push_back({0, std::to_wstring(inOrdnung) + (inOrdnung == 1 ? L" weitere Sicherheitseinstellung ist" : L" weitere Sicherheitseinstellungen sind") +
                                L" in Ordnung."});
        if (com) CoUninitialize();
        m_gassiGeprueft = true;
    });
    SetTimer(m_hwnd, kTimerGassi, 30, nullptr);
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::GassiSchritt() {
    if (!m_gassi) {
        KillTimer(m_hwnd, kTimerGassi);
        return;
    }
    if (m_gassiGeprueft && GetTickCount64() - m_gassiStart >= kGassiDauer) {
        KillTimer(m_hwnd, kTimerGassi);
        m_gassiThread.join();
        m_gassiPunkte = m_gassiThreadPunkte;
        size_t alarme = 0;
        for (const auto& e : m_ereignisse)
            if (!e.vertraut && e.schwere == Schwere::Alarm && !BeginntMit(e.titel, L"Übung:")) ++alarme;
        m_gassiPunkte.push_back(alarme ? Pruefpunkt{2, std::to_wstring(alarme) + L" offene Alarme im Log."}
                                       : Pruefpunkt{0, L"Keine offenen Alarme."});
        std::stable_sort(m_gassiPunkte.begin(), m_gassiPunkte.end(), [](const Pruefpunkt& a, const Pruefpunkt& b) { return a.stufe > b.stufe; });
        m_gassiStart = 0;
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::GassiZeichnen(Graphics& g, float breite, float hoehe) {
    m_bereiche.clear();
    m_daumen = RectF();
    SetRectEmpty(&m_hundRect);
    SolidBrush dunkel(GdiFarbe(0x000000, 170));
    g.FillRectangle(&dunkel, 0.0f, 0.0f, breite, hoehe);

    const float b = std::min(S(760), breite - S(60));
    // Passt nicht alles ins Fenster, bleibt der Rest als "… und N weitere" stehen
    const size_t platz = static_cast<size_t>(std::max(3.0f, (hoehe - S(190) - S(20)) / S(32)));
    const size_t zeilen = std::min(m_gassiPunkte.size(), platz);
    const float h = m_gassiStart ? S(270) : S(190) + S(32) * static_cast<float>(zeilen);
    RectF karte((breite - b) / 2, (hoehe - h) / 2, b, h);
    RundFuellen(g, karte, S(14), GdiFarbe(farbe::Karte));
    RundRahmen(g, karte, S(14), GdiFarbe(farbe::Akzent, 120), S(1.2f));
    const float x = karte.X + S(24);
    Text(g, L"Gassi-Runde", m_schrift.ueberschrift.get(), farbe::Text, RectF(x, karte.Y + S(18), b - S(48), S(26)));

    if (m_gassiStart) {
        const ULONGLONG ms = GetTickCount64() - m_gassiStart;
        const float t = std::min(1.0f, static_cast<float>(ms) / static_cast<float>(kGassiDauer));
        const float weg = b - S(48) - S(90), hx = x + weg * t, boden = karte.Y + S(170);
        // Pfotenspur hinter dem Hund, abwechselnd links und rechts
        SolidBrush spur(GdiFarbe(farbe::Akzent, 90));
        int i = 0;
        for (float px = x; px < hx; px += S(34), ++i) {
            const float py = boden + (i % 2 ? S(10) : S(0));
            g.FillEllipse(&spur, px + S(3), py + S(5), S(10), S(9));
            for (int z = 0; z < 3; ++z) g.FillEllipse(&spur, px + S(1) + S(5) * static_cast<float>(z), py, S(4), S(4.5f));
        }
        const float hopsen = std::abs(std::sin(static_cast<float>(ms) / 130.0f)) * S(10);
        HundPose pose;
        pose.ohr = std::abs(std::sin(static_cast<float>(ms) / 200.0f));
        HundZeichnen(g, RectF(hx, boden - S(94) - hopsen, S(90), S(90)), HundZustand::Wachsam, false, pose);
        const size_t station = std::min(std::size(kStationen) - 1, static_cast<size_t>(t * static_cast<float>(std::size(kStationen))));
        Text(g, kStationen[station], m_schrift.normalText.get(), farbe::TextGedimmt, RectF(x, karte.Y + S(196), b - S(48), S(24)), false,
             StringAlignmentCenter);
    } else {
        int ernst = 0, hinweise = 0;
        for (const auto& p : m_gassiPunkte) {
            if (p.stufe == 2) ++ernst;
            if (p.stufe == 1) ++hinweise;
        }
        const int note = ernst ? std::min(6, 3 + ernst) : hinweise == 0 ? 1 : hinweise <= 2 ? 2 : 3;
        const uint32_t f = ernst ? farbe::Alarm : hinweise ? farbe::Warnung : farbe::Sicher;
        HundZeichnen(g, RectF(x, karte.Y + S(52), S(70), S(70)),
                     ernst ? HundZustand::Alarm : hinweise ? HundZustand::Aufmerksam : HundZustand::Wachsam, false);
        Text(g, L"Note " + std::to_wstring(note), m_schrift.zustand.get(), f, RectF(x + S(86), karte.Y + S(56), b - S(130), S(38)));
        Text(g, ernst ? L"Hier solltest du nachsehen." : hinweise ? L"Alles im Rahmen, ein paar Dinge zum Ansehen." : L"Das Revier ist sauber.",
             m_schrift.normalText.get(), farbe::Text, RectF(x + S(86), karte.Y + S(96), b - S(130), S(22)));
        float y = karte.Y + S(136);
        size_t gezeichnet = 0;
        for (const auto& p : m_gassiPunkte) {
            if (++gezeichnet == zeilen && zeilen < m_gassiPunkte.size()) {
                Text(g, L"… und " + std::to_wstring(m_gassiPunkte.size() - zeilen + 1) + L" weitere Punkte", m_schrift.normalText.get(),
                     farbe::TextGedimmt, RectF(x + S(28), y, b - S(76), S(26)));
                break;
            }
            Text(g, p.stufe == 0 ? L"✓" : p.stufe == 1 ? L"!" : L"✕", m_schrift.fett.get(),
                 p.stufe == 0 ? farbe::Sicher : p.stufe == 1 ? farbe::Warnung : farbe::Alarm, RectF(x, y, S(22), S(26)));
            Text(g, p.text, m_schrift.normalText.get(), farbe::Text, RectF(x + S(28), y, b - S(76), S(26)));
            y += S(32);
        }
    }
    Knopf(g, karte.GetRight() - S(20), karte.GetBottom() - S(44), m_gassiStart ? L"Abbrechen" : L"Fertig", Primaer,
          Aktion::GassiSchliessen);
}

} // namespace wd
