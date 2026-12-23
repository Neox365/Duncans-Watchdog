// MainWindowBausteine.cpp – Zeichen-Bausteine, Kopfzeile, Scrollleiste
#include "MainWindow.h"
#include "MainWindowIntern.h"

using namespace Gdiplus;

namespace wd {

using namespace intern;

// ===========================================================================
// Zeichen-Bausteine
// ===========================================================================
void MainWindow::BereichMerken(const RectF& r, Aktion a, uint64_t id, DWORD pid, const std::wstring& t) {
    RectF z = r;
    if (m_listeGeclippt && !z.Intersect(m_listenRect)) return;
    m_bereiche.push_back({z, a, id, pid, t});
}

bool MainWindow::Hover(const RectF& r) const {
    if (m_maus.x < 0 || m_daumenZiehen) return false;
    REAL x = static_cast<REAL>(m_maus.x), y = static_cast<REAL>(m_maus.y);
    if (m_listeGeclippt && !m_listenRect.Contains(x, y)) return false;
    return r.Contains(x, y);
}

void MainWindow::Text(Graphics& g, const std::wstring& t, const Font* f, uint32_t farbeRgb, const RectF& r,
                      bool pfadKuerzen, StringAlignment h) {
    if (t.empty() || r.Width <= 1) return;
    StringFormat fmt(StringFormat::GenericTypographic());
    fmt.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
    fmt.SetTrimming(pfadKuerzen ? StringTrimmingEllipsisPath : StringTrimmingEllipsisCharacter);
    fmt.SetLineAlignment(StringAlignmentCenter);
    fmt.SetAlignment(h);
    SolidBrush b(GdiFarbe(farbeRgb));
    g.DrawString(t.c_str(), static_cast<INT>(t.size()), f, r, &fmt, &b);
}

float MainWindow::TextBreite(Graphics& g, const std::wstring& t, const Font* f) {
    if (t.empty()) return 0;
    StringFormat fmt(StringFormat::GenericTypographic());
    fmt.SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
    RectF box;
    g.MeasureString(t.c_str(), static_cast<INT>(t.size()), f, PointF(0, 0), &fmt, &box);
    return std::ceil(box.Width);
}

float MainWindow::KnopfLinks(Graphics& g, float x, float y, const std::wstring& text, int stil, Aktion a, uint64_t id,
                             const std::wstring& daten) {
    float b = TextBreite(g, text, m_schrift.badge.get()) + S(24);
    RectF r(x, y, b, S(28));
    bool hover = Hover(r);
    uint32_t vorder = farbe::Text;
    switch (stil) {
    case Primaer:
        RundFuellen(g, r, S(7), GdiFarbe(hover ? Mischen(farbe::Akzent, 0xFFFFFF, 0.18f) : farbe::Akzent));
        vorder = farbe::Hintergrund;
        break;
    case Sekundaer:
        RundFuellen(g, r, S(7), GdiFarbe(hover ? Mischen(farbe::Rahmen, 0xFFFFFF, 0.08f) : farbe::Rahmen));
        break;
    case Gefahr:
    case Erfolg: {
        uint32_t c = stil == Gefahr ? farbe::Alarm : farbe::Sicher;
        RundFuellen(g, r, S(7), GdiFarbe(c, hover ? 60 : 26));
        RundRahmen(g, r, S(7), GdiFarbe(c, hover ? 200 : 110), S(1));
        vorder = c;
        break;
    }
    }
    Text(g, text, m_schrift.badge.get(), vorder, r, false, StringAlignmentCenter);
    BereichMerken(r, a, id, 0, daten);
    return x + b;
}

float MainWindow::Knopf(Graphics& g, float rechts, float y, const std::wstring& text, int stil, Aktion a, uint64_t id,
                        DWORD pid, const std::wstring& daten) {
    float b = TextBreite(g, text, m_schrift.badge.get()) + S(24);
    KnopfLinks(g, rechts - b, y, text, stil, a, id, daten);
    if (pid && !m_bereiche.empty()) m_bereiche.back().pid = pid;
    return rechts - b;
}

float MainWindow::Abzeichen(Graphics& g, float x, float y, const std::wstring& text, uint32_t farbeRgb) {
    float b = TextBreite(g, text, m_schrift.badge.get()) + S(18);
    RectF r(x, y, b, S(22));
    RundFuellen(g, r, S(11), GdiFarbe(farbeRgb, 34));
    Text(g, text, m_schrift.badge.get(), farbeRgb, r, false, StringAlignmentCenter);
    return b;
}

void MainWindow::Schalter(Graphics& g, float x, float y, bool an, Aktion a, uint64_t id) {
    RectF r(x, y, S(44), S(24));
    bool hover = Hover(r);
    uint32_t spur = an ? farbe::Akzent : farbe::Rahmen;
    if (hover) spur = Mischen(spur, 0xFFFFFF, 0.12f);
    RundFuellen(g, r, S(12), GdiFarbe(spur));
    float d = S(18);
    float kx = an ? r.GetRight() - d - S(3) : r.X + S(3);
    SolidBrush knauf(GdiFarbe(an ? farbe::Hintergrund : farbe::TextGedimmt));
    g.FillEllipse(&knauf, kx, r.Y + S(3), d, d);
    BereichMerken(r, a, id);
}

// ===========================================================================
// Zeichnen
// ===========================================================================
void MainWindow::BereichNeuZeichnen(int index) {
    if (index < 0 || index >= static_cast<int>(m_bereiche.size())) return;
    const RectF& r = m_bereiche[static_cast<size_t>(index)].r;
    const RECT z{static_cast<LONG>(r.X) - 3, static_cast<LONG>(r.Y) - 3, static_cast<LONG>(r.GetRight()) + 4,
                 static_cast<LONG>(r.GetBottom()) + 4};
    InvalidateRect(m_hwnd, &z, FALSE);
}

void MainWindow::Zeichnen(HDC hdc, const RECT& bereich) {
    RECT rc;
    GetClientRect(m_hwnd, &rc);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0 || IsRectEmpty(&bereich)) return;
    m_teilbild = bereich.left > 0 || bereich.top > 0 || bereich.right < w || bereich.bottom < h;

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ alt = SelectObject(mem, bmp);
    if (m_teilbild) IntersectClipRect(mem, bereich.left, bereich.top, bereich.right, bereich.bottom);
    {
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        g.Clear(GdiFarbe(farbe::Hintergrund));

        m_bereiche.clear();
        m_daumen = RectF();
        m_listeGeclippt = false;
        SetRectEmpty(&m_hundRect);

        float fw = static_cast<float>(w), fh = static_cast<float>(h);
        KopfzeileZeichnen(g, fw);
        switch (m_tab) {
        case 6: StatusZeichnen(g, fw, fh); break;
        case 0: AlarmLogZeichnen(g, fw, fh); break;
        case 1: NetzwerkZeichnen(g, fw, fh); break;
        case 2: AutostartZeichnen(g, fw, fh); break;
        case 4: StartsZeichnen(g, fw, fh); break;
        case 5: HilfeZeichnen(g, fw, fh); break;
        default: EinstellungenZeichnen(g, fw, fh); break;
        }
        ScrollleisteZeichnen(g);
        if (m_details) DetailsZeichnen(g, fw, fh);
        if (m_gassi) GassiZeichnen(g, fw, fh);
        if (!m_schnuefDatei.empty()) SchnueffelnZeichnen(g, fw, fh);
        if (m_lernSuche || !m_lernen.empty()) LernmodusZeichnen(g, fw, fh);
        if (m_rundgang) RundgangZeichnen(g, fw, fh);
    }
    BitBlt(hdc, bereich.left, bereich.top, bereich.right - bereich.left, bereich.bottom - bereich.top, mem, bereich.left, bereich.top,
           SRCCOPY);
    m_teilbild = false;
    SelectObject(mem, alt);
    DeleteObject(bmp);
    DeleteDC(mem);

    HundTimerStellen(); // Tab, Zustand oder Sichtbarkeit können sich geändert haben

    // Hover-Index nach dem Neuaufbau der Klickbereiche aktualisieren
    m_hoverIndex = AktuellerBereich(m_maus);
}

void MainWindow::KopfzeileZeichnen(Graphics& g, float breite) {
    const float kopf = S(68);
    SolidBrush kopfHg(GdiFarbe(Mischen(farbe::Hintergrund, farbe::Karte, 0.45f)));
    g.FillRectangle(&kopfHg, 0.0f, 0.0f, breite, kopf);
    Pen linie(GdiFarbe(farbe::Rahmen), S(1));
    g.DrawLine(&linie, 0.0f, kopf, breite, kopf);

    // Logo + Titel
    if (m_bissStart && m_tab != 0)
        HundZeichnen(g, RectF(S(20), S(12), S(44), S(44)), m_bissZustand, false, AktuellerBiss());
    else
        HundZeichnen(g, RectF(S(20), S(12), S(44), S(44)), m_zustand, false);
    Text(g, L"Duncan's Watchdog", m_schrift.titel.get(), farbe::Text, RectF(S(74), S(13), S(260), S(24)));
    Text(g, L"v" WATCHDOG_VERSION L"  ·  100 % lokal  ·  ohne Telemetrie", m_schrift.klein.get(), farbe::TextGedimmt,
         RectF(S(74), S(37), S(300), S(18)));

    // Tabs oben rechts
    float x = breite - S(20);
    for (int platz = 6; platz >= 0; --platz) {
        const int i = kTabFolge[platz];
        std::wstring name = kTabNamen[i];
        float tb = TextBreite(g, name, m_schrift.fett.get()) + S(26);

        // Zähler offener Alarme/Warnungen am Alarm-Log-Tab
        size_t offen = 0;
        if (i == 0)
            for (const auto& e : m_ereignisse)
                if (!e.vertraut && e.schwere != Schwere::Info) ++offen;
        std::wstring zaehler = offen ? std::to_wstring(std::min<size_t>(offen, 999)) : L"";
        float zb = offen ? TextBreite(g, zaehler, m_schrift.badge.get()) + S(14) : 0;
        if (offen) tb += zb + S(8);

        x -= tb;
        RectF r(x, S(16), tb, S(36));
        bool aktiv = m_tab == i;
        bool hover = Hover(r);
        if (aktiv) RundFuellen(g, r, S(9), GdiFarbe(farbe::Karte));
        else if (hover) RundFuellen(g, r, S(9), GdiFarbe(farbe::Karte, 150));
        uint32_t tf = aktiv ? farbe::Akzent : (hover ? farbe::Text : farbe::TextGedimmt);
        Text(g, name, m_schrift.fett.get(), tf, RectF(r.X + S(13), r.Y, tb - S(26) - (offen ? zb + S(8) : 0), r.Height));
        if (offen) {
            uint32_t zf = farbe::Warnung;
            for (const auto& e : m_ereignisse)
                if (!e.vertraut && e.schwere == Schwere::Alarm) { zf = farbe::Alarm; break; }
            RectF zr(r.GetRight() - S(16) - zb, r.Y + S(8), zb, S(20));
            RundFuellen(g, zr, S(10), GdiFarbe(zf));
            Text(g, zaehler, m_schrift.badge.get(), farbe::Hintergrund, zr, false, StringAlignmentCenter);
        }
        if (aktiv) {
            SolidBrush strich(GdiFarbe(farbe::Akzent));
            g.FillRectangle(&strich, r.X + S(16), r.GetBottom() - S(3), tb - S(32), S(2));
        }
        BereichMerken(r, Aktion::Tab, static_cast<uint64_t>(i));
        x -= S(6);
    }
}

void MainWindow::ScrollleisteZeichnen(Graphics& g) {
    float sicht = m_listenRect.Height;
    if (m_inhaltHoehe <= sicht + 0.5f || sicht <= 0) return;
    float maxScroll = m_inhaltHoehe - sicht;
    m_scroll[m_tab] = std::clamp(m_scroll[m_tab], 0.0f, maxScroll);
    float dh = std::max(S(36), sicht * sicht / m_inhaltHoehe);
    float dy = m_listenRect.Y + (sicht - dh) * (m_scroll[m_tab] / maxScroll);
    RectF spur(m_listenRect.GetRight() - S(6), m_listenRect.Y, S(6), sicht);
    RundFuellen(g, spur, S(3), GdiFarbe(farbe::Karte));
    m_daumen = RectF(spur.X - S(4), dy, S(14), dh); // etwas breiter greifbar
    bool hover = Hover(m_daumen) || m_daumenZiehen;
    RundFuellen(g, RectF(spur.X, dy, S(6), dh), S(3), GdiFarbe(hover ? farbe::TextGedimmt : farbe::Rahmen));
}

} // namespace wd
