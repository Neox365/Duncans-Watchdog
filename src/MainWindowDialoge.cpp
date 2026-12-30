// MainWindowDialoge.cpp – Details, Lernmodus und Hunde-Animation
#include "MainWindow.h"
#include "MainWindowIntern.h"
#include "Erklaerung.h"
#include "Statistik.h"

using namespace Gdiplus;

namespace wd {

using namespace intern;

void MainWindow::HundBilderLeeren() {
    for (auto& b : m_hundBilder)
        if (b.bild) DeleteObject(b.bild);
    m_hundBilder.clear();
    m_hundBildNaechstes = 0;
}

void MainWindow::HintergrundMerken(HDC quelle) {
    HundBilderLeeren(); // enthalten den alten Hintergrund
    const int b = m_hundRect.right - m_hundRect.left, h = m_hundRect.bottom - m_hundRect.top;
    if (m_hundHintergrund) DeleteObject(m_hundHintergrund);
    HDC fenster = GetDC(m_hwnd);
    m_hundHintergrund = CreateCompatibleBitmap(fenster, b, h);
    HDC ziel = CreateCompatibleDC(fenster);
    HGDIOBJ alt = SelectObject(ziel, m_hundHintergrund);
    BitBlt(ziel, 0, 0, b, h, quelle, m_hundRect.left, m_hundRect.top, SRCCOPY);
    SelectObject(ziel, alt);
    DeleteDC(ziel);
    ReleaseDC(m_hwnd, fenster);
}

void MainWindow::HundTimerStoppen() {
    if (m_hundTakt) KillTimer(m_hwnd, intern::kTimerHund);
    m_hundTakt = 0;
    HundBilderLeeren();
}

HundPose MainWindow::AktuellerBiss() const {
    return BissPose(static_cast<float>(GetTickCount64() - m_bissStart) / kBissDauer);
}

void MainWindow::BissStarten(HundZustand vorher) {
    TatZaehlen(Tat::Gebissen);
    if (!IsWindowVisible(m_hwnd) || IsIconic(m_hwnd)) return;
    // Zubeißen in der Farbe von vorher; danach gilt der aktuelle Zustand
    m_bissZustand = vorher == HundZustand::Schlafend ? m_zustand : vorher;
    m_bissStart = GetTickCount64();
    HundTimerStoppen();
    SetTimer(m_hwnd, intern::kTimerBiss, 16, nullptr);
    InvalidateRect(m_hwnd, nullptr, FALSE);
    UpdateWindow(m_hwnd);
}

void MainWindow::BissSchritt() {
    if (!m_bissStart || GetTickCount64() - m_bissStart >= kBissDauer || !IsWindowVisible(m_hwnd)) {
        KillTimer(m_hwnd, intern::kTimerBiss);
        m_bissStart = 0;
        InvalidateRect(m_hwnd, nullptr, FALSE); // zurück zum aktuellen Zustand
        return;
    }
    // Nur den Hund neu zeichnen: groß in der Status-Karte, sonst klein in der Kopfzeile
    const bool gross = !IsRectEmpty(&m_hundRect) && m_hundHintergrund;
    RECT r = m_hundRect;
    if (!gross) r = {static_cast<LONG>(S(12)), static_cast<LONG>(S(4)), static_cast<LONG>(S(72)), static_cast<LONG>(S(64))};
    const int b = r.right - r.left, h = r.bottom - r.top;
    HDC fenster = GetDC(m_hwnd);
    HDC mem = CreateCompatibleDC(fenster);
    HBITMAP bild = CreateCompatibleBitmap(fenster, b, h);
    HGDIOBJ alt = SelectObject(mem, bild);
    if (gross) {
        HDC hg = CreateCompatibleDC(fenster);
        HGDIOBJ altHg = SelectObject(hg, m_hundHintergrund);
        BitBlt(mem, 0, 0, b, h, hg, 0, 0, SRCCOPY);
        SelectObject(hg, altHg);
        DeleteDC(hg);
    }
    {
        Graphics g(mem);
        if (gross) {
            HundZeichnen(g, RectF(S(10), S(6), S(140), S(140)), m_bissZustand, true, AktuellerBiss());
        } else {
            g.Clear(GdiFarbe(Mischen(farbe::Hintergrund, farbe::Karte, 0.45f)));
            HundZeichnen(g, RectF(S(8), S(8), S(44), S(44)), m_bissZustand, false, AktuellerBiss());
        }
    }
    BitBlt(fenster, r.left, r.top, b, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, alt);
    DeleteObject(bild);
    DeleteDC(mem);
    ReleaseDC(m_hwnd, fenster);
}

void MainWindow::HundTimerStellen() {
    if (m_bissStart) { // der Biss hat Vorrang vor Knurren und Bellen
        HundTimerStoppen();
        return;
    }
    // m_hundRect ist leer, wenn ein anderer Tab oder eine Überlagerung zu sehen ist
    if (IsRectEmpty(&m_hundRect) || !IsWindowVisible(m_hwnd) || IsIconic(m_hwnd) || m_zustand == HundZustand::Schlafend) {
        HundTimerStoppen();
        return;
    }
    UINT takt = 33; // Knurren und Bellen: rund 30 Bilder pro Sekunde
    if (m_zustand == HundZustand::Wachsam) { // nur zum Blinzeln kurz aufwachen
        const UINT phase = static_cast<UINT>(GetTickCount64() % 4200);
        takt = (phase < 150 ? 150 - phase : 4200 - phase) + 15;
    } else if (m_hundTakt == 33) {
        return; // läuft schon
    }
    SetTimer(m_hwnd, intern::kTimerHund, takt, nullptr);
    m_hundTakt = takt;
}

void MainWindow::HundAnimieren() {
    // Nur wenn der Hund wirklich zu sehen ist und sich etwas ändert
    if (m_tab != 0 || !m_hundHintergrund || IsRectEmpty(&m_hundRect) || !IsWindowVisible(m_hwnd) || IsIconic(m_hwnd)) return;
    HundPose pose = PoseBerechnen(m_zustand, GetTickCount64());
    // Auf Stufen runden, damit sich Bilder wiederholen (für das Auge kein Unterschied)
    auto stufe = [](float v, float n) { return v < 0 ? v : std::round(v * n) / n; };
    pose.maul = stufe(pose.maul, 12);
    pose.ruck = stufe(pose.ruck, 12);
    pose.welle = stufe(pose.welle, 20);
    pose.ohr = stufe(pose.ohr, 6);
    pose.traum = stufe(pose.traum, 8);
    if (pose == m_pose) return;
    m_pose = pose;

    const int b = m_hundRect.right - m_hundRect.left, h = m_hundRect.bottom - m_hundRect.top;
    HDC fenster = GetDC(m_hwnd);
    for (const auto& eintrag : m_hundBilder) {
        if (!(eintrag.pose == pose)) continue;
        HDC kopie = CreateCompatibleDC(fenster);
        HGDIOBJ altKopie = SelectObject(kopie, eintrag.bild);
        BitBlt(fenster, m_hundRect.left, m_hundRect.top, b, h, kopie, 0, 0, SRCCOPY);
        SelectObject(kopie, altKopie);
        DeleteDC(kopie);
        ReleaseDC(m_hwnd, fenster);
        return;
    }
    HDC mem = CreateCompatibleDC(fenster);
    HDC hg = CreateCompatibleDC(fenster);
    HBITMAP bild = CreateCompatibleBitmap(fenster, b, h);
    HGDIOBJ altMem = SelectObject(mem, bild);
    HGDIOBJ altHg = SelectObject(hg, m_hundHintergrund);
    BitBlt(mem, 0, 0, b, h, hg, 0, 0, SRCCOPY);
    {
        Graphics g(mem);
        HundZeichnen(g, RectF(S(10), S(6), S(140), S(140)), m_zustand, true, pose);
    }
    BitBlt(fenster, m_hundRect.left, m_hundRect.top, b, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, altMem);
    SelectObject(hg, altHg);
    constexpr size_t kMaxBilder = 96;
    if (m_hundBilder.size() < kMaxBilder) {
        m_hundBilder.push_back({pose, bild});
    } else { // voll: das älteste Bild ersetzen
        HundBild& platz = m_hundBilder[m_hundBildNaechstes++ % kMaxBilder];
        DeleteObject(platz.bild);
        platz = {pose, bild};
    }
    DeleteDC(mem);
    DeleteDC(hg);
    ReleaseDC(m_hwnd, fenster);
}

void MainWindow::DetailsOeffnen(uint64_t ereignisId) {
    auto it = std::find_if(m_ereignisse.begin(), m_ereignisse.end(), [&](const Ereignis& e) { return e.id == ereignisId; });
    if (it == m_ereignisse.end()) return;
    Details d;
    d.e = *it;
    WIN32_FILE_ATTRIBUTE_DATA f{};
    if (!d.e.pfad.empty() && GetFileAttributesExW(d.e.pfad.c_str(), GetFileExInfoStandard, &f)) {
        auto zeit = [](const FILETIME& ft) {
            FILETIME lokal;
            SYSTEMTIME st;
            FileTimeToLocalFileTime(&ft, &lokal);
            FileTimeToSystemTime(&lokal, &st);
            return ZeitText(st, true);
        };
        const ULONGLONG n = (static_cast<ULONGLONG>(f.nFileSizeHigh) << 32) | f.nFileSizeLow;
        d.groesse = std::to_wstring((n + 1023) / 1024) + L" KB";
        d.erstellt = zeit(f.ftCreationTime);
        d.geaendert = zeit(f.ftLastWriteTime);
        // Bei großen Dateien dauert beides Sekunden: im Hintergrund, damit das Fenster bedienbar bleibt
        m_detailLaeuft = true;
        const uint64_t auftrag = ++m_detailAuftrag;
        for (auto& [nr, a] : m_detailAuftraege) a.thread.request_stop();
        auto ergebnis = std::make_shared<DetailErgebnis>();
        auto& neu = m_detailAuftraege[auftrag];
        neu.ergebnis = ergebnis;
        neu.thread = std::jthread([ergebnis, auftrag, pfad = d.e.pfad, hwnd = m_hwnd](std::stop_token stop) {
            const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
            ergebnis->signatur = WatchdogEngine::SignaturPruefen(pfad);
            ergebnis->sha = Sha256(pfad, stop);
            if (com) CoUninitialize();
            PostMessageW(hwnd, WM_APP_DETAILS, static_cast<WPARAM>(auftrag), 0);
        });
    } else {
        m_detailLaeuft = false;
        ++m_detailAuftrag; // ein noch laufender älterer Auftrag zählt nicht mehr
    }
    m_details = std::move(d);
}

void MainWindow::DetailsFertig(uint64_t auftrag) {
    const auto it = m_detailAuftraege.find(auftrag);
    if (it == m_detailAuftraege.end()) return;
    it->second.thread.join(); // ist mit dem Absenden der Nachricht praktisch fertig
    const DetailErgebnis ergebnis = std::move(*it->second.ergebnis);
    m_detailAuftraege.erase(it);
    if (auftrag != m_detailAuftrag) return;
    m_detailLaeuft = false;
    if (!m_details) return;
    m_details->sha = ergebnis.sha;
    m_details->e.signatur = ergebnis.signatur;
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::DetailsZeichnen(Graphics& g, float breite, float hoehe) {
    m_bereiche.clear();
    m_daumen = RectF();
    SetRectEmpty(&m_hundRect);
    SolidBrush dunkel(GdiFarbe(0x000000, 170));
    g.FillRectangle(&dunkel, 0.0f, 0.0f, breite, hoehe);

    const Details& d = *m_details;
    const std::wstring unbekannt = L"–";
    std::wstring signatur = SignaturText(d.e.signatur);
    if (!d.e.signatur.herausgeber.empty()) signatur += L" von " + d.e.signatur.herausgeber;
    const std::pair<const wchar_t*, std::wstring> zeilen[] = {
        {L"Ist das schlimm?", Einschaetzung(d.e)},
        {L"Datei", d.e.pfad},
        {L"Signatur", m_detailLaeuft && d.e.signatur.status == SignaturStatus::Unbekannt ? std::wstring(L"wird geprüft …") : signatur},
        {d.e.nurBefehl ? L"Befehl" : L"Größe",
         !d.e.nurBefehl ? d.groesse : d.e.befehl.empty() ? std::wstring(L"wird nicht gespeichert, nur bis zum Neustart sichtbar") : d.e.befehl},
        {L"Erstellt", d.erstellt},
        {L"Geändert", d.geaendert},
        {L"Warum", d.e.ursache},
        {L"Startkette", d.e.kette},
        {L"Gestartet von", d.e.eltern},
        {L"SHA-256", m_detailLaeuft ? std::wstring(L"wird berechnet …") : d.sha},
        {L"Gefunden", d.e.anzahl > 1 ? std::to_wstring(d.e.anzahl) + L"-mal, zuletzt " + ZeitText(d.e.zeit, true) : ZeitText(d.e.zeit, true)},
    };
    const float b = std::min(S(860), breite - S(60)), h = S(160) + S(30) * static_cast<float>(std::size(zeilen));
    RectF karte((breite - b) / 2, (hoehe - h) / 2, b, h);
    RundFuellen(g, karte, S(14), GdiFarbe(farbe::Karte));
    RundRahmen(g, karte, S(14), GdiFarbe(farbe::Akzent, 120), S(1.2f));
    const float x = karte.X + S(24);
    Text(g, d.e.titel, m_schrift.ueberschrift.get(), farbe::Text, RectF(x, karte.Y + S(18), b - S(48), S(26)));
    Text(g, d.e.detail, m_schrift.klein.get(), farbe::TextGedimmt, RectF(x, karte.Y + S(46), b - S(48), S(20)));
    float y = karte.Y + S(78);
    for (const auto& [name, wert] : zeilen) {
        Text(g, name, m_schrift.klein.get(), farbe::TextGedimmt, RectF(x, y, S(110), S(26)));
        Text(g, wert.empty() ? unbekannt : wert, m_schrift.klein.get(), farbe::Text, RectF(x + S(120), y, b - S(168), S(26)), true);
        y += S(30);
    }
    const float ky = karte.GetBottom() - S(48);
    float l = Knopf(g, karte.GetRight() - S(20), ky, L"Schließen", Primaer, Aktion::DetailsSchliessen) - S(8);
    if (!d.sha.empty()) {
        l = Knopf(g, l, ky, L"SHA-256 kopieren", Sekundaer, Aktion::ShaKopieren, 0, 0, d.sha) - S(8);
        Knopf(g, l, ky, L"Bei VirusTotal nachschlagen", Sekundaer, Aktion::VirusTotal, 0, 0, d.sha);
    }
}

void MainWindow::LernmodusZeichnen(Graphics& g, float breite, float hoehe) {
    m_bereiche.clear(); // alles darunter ist gesperrt
    m_daumen = RectF();
    SetRectEmpty(&m_hundRect);
    SolidBrush dunkel(GdiFarbe(0x000000, 170));
    g.FillRectangle(&dunkel, 0.0f, 0.0f, breite, hoehe);

    if (m_lernSuche) {
        const float b = std::min(S(620), breite - S(60)), h = S(130);
        RectF karte((breite - b) / 2, (hoehe - h) / 2, b, h);
        RundFuellen(g, karte, S(14), GdiFarbe(farbe::Karte));
        RundRahmen(g, karte, S(14), GdiFarbe(farbe::Akzent, 120), S(1.2f));
        HundZeichnen(g, RectF(karte.X + S(22), karte.Y + S(25), S(80), S(80)), HundZustand::Aufmerksam, false);
        Text(g, L"Ich sehe mich kurz bei dir um …", m_schrift.titel.get(), farbe::Text,
             RectF(karte.X + S(122), karte.Y + S(34), b - S(140), S(28)));
        Text(g, L"Welche Programme kenne ich noch nicht? Das dauert nur ein paar Sekunden.", m_schrift.klein.get(),
             farbe::TextGedimmt, RectF(karte.X + S(122), karte.Y + S(66), b - S(140), S(22)));
        return;
    }

    const float zh = S(40);
    const size_t proSeite = static_cast<size_t>(std::max(1.0f, (hoehe - S(260)) / zh));
    const size_t seiten = (m_lernen.size() + proSeite - 1) / proSeite;
    m_lernSeite %= seiten;
    const size_t von = m_lernSeite * proSeite, bis = std::min(m_lernen.size(), von + proSeite);

    const float b = std::min(S(820), breite - S(60)), h = S(190) + zh * static_cast<float>(bis - von);
    RectF karte((breite - b) / 2, (hoehe - h) / 2, b, h);
    RundFuellen(g, karte, S(14), GdiFarbe(farbe::Karte));
    RundRahmen(g, karte, S(14), GdiFarbe(farbe::Akzent, 120), S(1.2f));
    HundZeichnen(g, RectF(karte.X + S(18), karte.Y + S(18), S(60), S(60)), HundZustand::Aufmerksam, false);
    Text(g, L"Erst mal beschnuppern: Wen kennst du davon?", m_schrift.titel.get(), farbe::Text,
         RectF(karte.X + S(92), karte.Y + S(22), b - S(110), S(26)));
    Text(g, L"Diese Programme sind nicht signiert. Hake nur an, was du selbst installiert hast.", m_schrift.klein.get(),
         farbe::TextGedimmt, RectF(karte.X + S(92), karte.Y + S(50), b - S(110), S(20)));

    float y = karte.Y + S(94);
    for (size_t i = von; i < bis; ++i, y += zh) {
        const auto& [pfad, an] = m_lernen[i];
        RectF zeile(karte.X + S(20), y, b - S(40), zh - S(6));
        RundFuellen(g, zeile, S(7), GdiFarbe(Hover(zeile) ? farbe::Rahmen : farbe::Hintergrund));
        RectF box(zeile.X + S(10), zeile.Y + S(8), S(18), S(18));
        RundFuellen(g, box, S(4), GdiFarbe(an ? farbe::Sicher : farbe::Rahmen));
        if (!an) RundRahmen(g, box, S(4), GdiFarbe(farbe::TextGedimmt), S(1));
        if (an) Text(g, L"✓", m_schrift.fett.get(), farbe::Hintergrund, box, false, StringAlignmentCenter);
        Text(g, pfad, m_schrift.klein.get(), farbe::Text, RectF(box.GetRight() + S(10), zeile.Y, zeile.Width - S(50), zeile.Height), true);
        BereichMerken(zeile, Aktion::LernHaken, i);
    }

    const float ky = karte.GetBottom() - S(48);
    float l = Knopf(g, karte.GetRight() - S(20), ky, L"Angehakten vertrauen", Primaer, Aktion::LernFertig) - S(8);
    Knopf(g, l, ky, L"Überspringen", Sekundaer, Aktion::LernAbbrechen);
    if (seiten > 1)
        KnopfLinks(g, karte.X + S(20), ky, L"Weitere ▸  (" + std::to_wstring(m_lernSeite + 1) + L"/" + std::to_wstring(seiten) + L")",
                   Sekundaer, Aktion::Blockiert);
}

} // namespace wd
