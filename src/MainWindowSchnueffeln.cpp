// MainWindowSchnueffeln.cpp – "Datei beschnuppern": Fenster mit schnüffelndem Hund und Befund
#include "MainWindow.h"
#include "MainWindowIntern.h"

#include <objbase.h>

using namespace Gdiplus;

namespace wd {

using namespace intern;

namespace {
constexpr ULONGLONG kSchnuefDauer = 1600;
}

void MainWindow::SchnueffelnStarten(const std::wstring& pfad) {
    if (pfad.empty()) return;
    if (m_schnuefStart) { // die vorige Datei wird noch gelesen
        MessageBeep(MB_ICONINFORMATION);
        return;
    }
    if (m_schnuefThread.joinable()) m_schnuefThread.join();
    m_gassi = false;
    m_details.reset();
    m_befund.reset();
    m_schnuefDatei = pfad;
    m_schnuefGeprueft = false;
    m_schnuefStart = GetTickCount64();
    m_schnuefThread = std::jthread([this, pfad] {
        const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
        m_threadBefund = Beschnuppern(pfad, true);
        if (com) CoUninitialize();
        m_schnuefGeprueft = true;
    });
    SetTimer(m_hwnd, kTimerSchnueffeln, 30, nullptr);
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::SchnueffelnSchritt() {
    if (m_schnuefStart && m_schnuefGeprueft && GetTickCount64() - m_schnuefStart >= kSchnuefDauer) {
        m_schnuefThread.join();
        m_befund = m_threadBefund;
        m_schnuefStart = 0;
    }
    if (!m_schnuefStart) KillTimer(m_hwnd, kTimerSchnueffeln);
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::SchnueffelnZeichnen(Graphics& g, float breite, float hoehe) {
    m_bereiche.clear();
    m_daumen = RectF();
    SetRectEmpty(&m_hundRect);
    SolidBrush dunkel(GdiFarbe(0x000000, 170));
    g.FillRectangle(&dunkel, 0.0f, 0.0f, breite, hoehe);

    const float b = std::min(S(820), breite - S(60));
    const float h = m_befund ? S(330) + S(28) * static_cast<float>(m_befund->gruende.size()) : S(260);
    RectF karte((breite - b) / 2, (hoehe - h) / 2, b, h);
    RundFuellen(g, karte, S(14), GdiFarbe(farbe::Karte));
    RundRahmen(g, karte, S(14), GdiFarbe(farbe::Akzent, 120), S(1.2f));
    const float x = karte.X + S(24);
    Text(g, DateiName(m_schnuefDatei), m_schrift.ueberschrift.get(), farbe::Text, RectF(x, karte.Y + S(18), b - S(48), S(26)), true);

    if (!m_befund) {
        const float t = static_cast<float>(GetTickCount64() - m_schnuefStart);
        const float mitte = karte.X + b / 2, dx = std::sin(t / 260.0f) * S(70), boden = karte.Y + S(150);
        // Die Datei, an der er schnuppert, mit aufsteigenden Duftwölkchen
        RectF blatt(mitte - S(22), boden, S(44), S(52));
        RundFuellen(g, blatt, S(5), GdiFarbe(farbe::Text, 200));
        for (int i = 0; i < 3; ++i) {
            const float p = std::fmod(t / 700.0f + static_cast<float>(i) / 3.0f, 1.0f);
            SolidBrush duft(GdiFarbe(farbe::Akzent, static_cast<BYTE>(150 * (1.0f - p))));
            const float gr = S(6) + S(8) * p;
            g.FillEllipse(&duft, mitte - gr / 2 + std::sin(p * 6.0f + static_cast<float>(i)) * S(12), boden - S(40) * p, gr, gr);
        }
        HundPose pose;
        pose.ohr = std::abs(std::sin(t / 120.0f));
        HundZeichnen(g, RectF(mitte - S(45) + dx, karte.Y + S(56) + std::abs(std::sin(t / 90.0f)) * S(7), S(90), S(90)),
                     HundZustand::Wachsam, false, pose);
        Text(g, L"Schnüff, schnüff …", m_schrift.normalText.get(), farbe::TextGedimmt, RectF(x, karte.Y + S(215), b - S(48), S(24)), false,
             StringAlignmentCenter);
        Knopf(g, karte.GetRight() - S(20), karte.GetBottom() - S(44), L"Abbrechen", Sekundaer, Aktion::SchnueffelnSchliessen);
        return;
    }

    const Befund& r = *m_befund;
    const uint32_t f = r.stufe == 2 ? farbe::Alarm : r.stufe == 1 ? farbe::Warnung : farbe::Sicher;
    HundZeichnen(g, RectF(x, karte.Y + S(54), S(70), S(70)),
                 r.stufe == 2 ? HundZustand::Alarm : r.stufe == 1 ? HundZustand::Aufmerksam : HundZustand::Wachsam, false);
    Text(g, r.stufe == 2 ? L"Nicht öffnen!" : r.stufe == 1 ? L"Riecht komisch" : L"Nichts Auffälliges", m_schrift.zustand.get(), f,
         RectF(x + S(86), karte.Y + S(56), b - S(130), S(38)));
    Text(g, r.stufe == 0 ? L"Das heißt nicht „sicher sauber“ – er ist kein Virenscanner." : L"Nur öffnen, wenn du genau weißt, woher sie ist.",
         m_schrift.normalText.get(), farbe::Text, RectF(x + S(86), karte.Y + S(96), b - S(130), S(22)));
    float y = karte.Y + S(138);
    for (const auto& gr : r.gruende) {
        Text(g, L"• " + gr, m_schrift.normalText.get(), f, RectF(x, y, b - S(48), S(26)));
        y += S(28);
    }
    y += S(8);
    const std::pair<const wchar_t*, std::wstring> zeilen[] = {
        {L"Herkunft", r.herkunft}, {L"Signatur", r.signatur}, {L"Größe", r.groesse}, {L"SHA-256", r.sha}, {L"Ort", OrdnerVon(r.pfad)}};
    for (const auto& [titel, wert] : zeilen) {
        Text(g, titel, m_schrift.klein.get(), farbe::TextGedimmt, RectF(x, y, S(100), S(24)));
        Text(g, wert.empty() ? std::wstring(L"–") : wert, m_schrift.klein.get(), farbe::Text, RectF(x + S(110), y, b - S(158), S(24)), true);
        y += S(25);
    }
    const float ky = karte.GetBottom() - S(46);
    float l = Knopf(g, karte.GetRight() - S(20), ky, L"Schließen", Primaer, Aktion::SchnueffelnSchliessen) - S(8);
    l = Knopf(g, l, ky, L"Ordner öffnen", Sekundaer, Aktion::OrdnerOeffnen, 0, 0, r.pfad) - S(8);
    if (!r.sha.empty()) l = Knopf(g, l, ky, L"SHA-256 kopieren", Sekundaer, Aktion::ShaKopieren, 0, 0, r.sha) - S(8);
    if (r.stufe > 0 && QuarantaeneErlaubt(r.pfad)) Knopf(g, l, ky, L"Quarantäne", Gefahr, Aktion::InQuarantaene, 0, 0, r.pfad);
}

} // namespace wd
