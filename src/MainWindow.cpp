// MainWindow.cpp – Fenster, Eingaben, Logik und System-Tray
#include "MainWindow.h"
#include "MainWindowIntern.h"
#include "Quarantaene.h"
#include "Statistik.h"

using namespace Gdiplus;
#include <ctime>

namespace wd {

using namespace intern;

// ===========================================================================
// Aufbau
// ===========================================================================
MainWindow::MainWindow(HINSTANCE instanz, WhitelistManager& whitelist, WatchdogEngine& engine)
    : m_instanz(instanz), m_whitelist(whitelist), m_engine(engine) {}

MainWindow::~MainWindow() {
    if (m_nid.hWnd) Shell_NotifyIconW(NIM_DELETE, &m_nid);
    IconsFreigeben();
    HundBilderLeeren();
    if (m_hundHintergrund) DeleteObject(m_hundHintergrund);
    if (m_taskleiste) m_taskleiste->Release();
}

bool MainWindow::Erstellen(bool imTrayStarten) {
    m_taskbarErstellt = RegisterWindowMessageW(L"TaskbarCreated");
    m_knopfErstellt = RegisterWindowMessageW(L"TaskbarButtonCreated");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = FensterProzedur;
    wc.hInstance = m_instanz;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kFensterKlasse;
    if (!RegisterClassExW(&wc)) return false;

    m_hwnd = CreateWindowExW(0, kFensterKlasse, L"Duncan's Watchdog", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                             1000, 720, nullptr, nullptr, m_instanz, this);
    if (!m_hwnd) return false;

    // Dunkle Titelleiste passend zur Palette (Windows 10 20H1+ / Windows 11)
    BOOL dunkel = TRUE;
    DwmSetWindowAttribute(m_hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dunkel, sizeof(dunkel));
    COLORREF titel = RGB(0x1E, 0x1E, 0x2E), rand = RGB(0x36, 0x38, 0x52);
    DwmSetWindowAttribute(m_hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &titel, sizeof(titel));
    DwmSetWindowAttribute(m_hwnd, 34 /*DWMWA_BORDER_COLOR*/, &rand, sizeof(rand));

    DpiAnwenden(GetDpiForWindow(m_hwnd));

    // Mittig auf dem Arbeitsbereich platzieren
    int b = static_cast<int>(S(1140)), h = static_cast<int>(S(740));
    HMONITOR mon = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    const RECT& a = mi.rcWork;
    b = std::min(b, static_cast<int>(a.right - a.left));
    h = std::min(h, static_cast<int>(a.bottom - a.top));
    SetWindowPos(m_hwnd, nullptr, a.left + (a.right - a.left - b) / 2, a.top + (a.bottom - a.top - h) / 2, b, h,
                 SWP_NOZORDER | SWP_NOACTIVATE);

    const Einstellungen e = m_whitelist.HoleEinstellungen();
    EinstellungenAnwenden();
    DragAcceptFiles(m_hwnd, TRUE);
    AddClipboardFormatListener(m_hwnd);

    VerlaufLaden();
    GemeldeteLaden();
    m_pauseErinnerung = GetTickCount64() + 10000; // eine vergessene Pause gleich nach dem Start ansprechen
    m_zustand = ZustandBerechnen();
    IconsErzeugen();
    TrayHinzufuegen();
    ZustandAktualisieren();
    SetTimer(m_hwnd, kTimerSekunde, 1000, nullptr);
    if (e.updateHinweis) UpdateStarten(false);

    if (!imTrayStarten && !e.einrichtungErledigt && !m_whitelist.NachladenNoetig()) LernmodusSuchen();

    if (!imTrayStarten) {
        RundgangPruefen();
        ShowWindow(m_hwnd, SW_SHOWNORMAL);
        UpdateWindow(m_hwnd);
    }
    return true;
}

void MainWindow::EinstellungenAnwenden() {
    Einstellungen e = m_whitelist.HoleEinstellungen();
    if (e.pausiert && e.pauseBis && PauseVorbei(e.pauseBis)) { // abgelaufen, während der Wachhund aus war
        e.pausiert = false;
        e.pauseBis = 0;
        m_whitelist.SetzeEinstellungen(e);
    }
    m_engine.SetzePausiert(e.pausiert);
    m_engine.SetzeSensor(Sensor::Autostart, e.autostartWaechter);
    m_engine.SetzeSensor(Sensor::Prozess, e.prozessSpuerhund);
    m_engine.SetzeSensor(Sensor::Netzwerk, e.netzwerkWaechter);
    m_engine.SetzeKnochen(e.knochen);
    m_engine.SetzeEntwicklermodus(e.entwicklermodus);
    HundStilSetzen(e.hundeName, e.rasse, e.fell);
}

bool MainWindow::UeberlagerungOffen() const {
    return m_details || m_gassi || !m_schnuefDatei.empty() || m_lernSuche || !m_lernen.empty() || m_rundgang;
}

void MainWindow::LernmodusSuchen() {
    m_lernSuche = true;
    m_lernThread = std::jthread([this, hwnd = m_hwnd](std::stop_token stop) {
        const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
        m_lernFunde = m_engine.UnbekannteProgramme(stop);
        if (com) CoUninitialize();
        PostMessageW(hwnd, WM_APP_LERNEN, 0, 0);
    });
}

void MainWindow::LernmodusGefunden() {
    if (!m_lernSuche) return;
    if (m_lernThread.joinable()) m_lernThread.join();
    m_lernSuche = false;
    for (const auto& p : m_lernFunde) m_lernen.emplace_back(p, false);
    m_lernFunde.clear();
    if (m_lernen.empty()) {
        Einstellungen e = m_whitelist.HoleEinstellungen();
        e.einrichtungErledigt = true;
        m_whitelist.SetzeEinstellungen(e);
        RundgangPruefen();
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::DpiAnwenden(UINT dpi) {
    m_dpi = dpi ? dpi : 96;
    m_schrift = {};
    m_schrift.normal = std::make_unique<FontFamily>(L"Segoe UI");
    m_schrift.halbfett = std::make_unique<FontFamily>(L"Segoe UI Semibold");
    FontFamily* hf = m_schrift.halbfett->GetLastStatus() == Ok ? m_schrift.halbfett.get() : m_schrift.normal.get();
    INT hfStil = hf == m_schrift.normal.get() ? FontStyleBold : FontStyleRegular;
    m_schrift.titel        = std::make_unique<Font>(hf, S(18), hfStil, UnitPixel);
    m_schrift.zustand      = std::make_unique<Font>(m_schrift.normal.get(), S(28), FontStyleBold, UnitPixel);
    m_schrift.ueberschrift = std::make_unique<Font>(hf, S(16), hfStil, UnitPixel);
    m_schrift.fett         = std::make_unique<Font>(hf, S(14.5f), hfStil, UnitPixel);
    m_schrift.normalText   = std::make_unique<Font>(m_schrift.normal.get(), S(14), FontStyleRegular, UnitPixel);
    m_schrift.klein        = std::make_unique<Font>(m_schrift.normal.get(), S(12.5f), FontStyleRegular, UnitPixel);
    m_schrift.badge        = std::make_unique<Font>(hf, S(12), hfStil, UnitPixel);
}

void MainWindow::IconsErzeugen() {
    IconsFreigeben();
    int klein = GetSystemMetricsForDpi(SM_CXSMICON, m_dpi);
    int gross = GetSystemMetricsForDpi(SM_CXICON, m_dpi);
    for (int i = 0; i < 4; ++i) {
        m_trayIcons[i] = HundIconErzeugen(static_cast<HundZustand>(i), std::max(klein, 16));
        m_grosseIcons[i] = HundIconErzeugen(static_cast<HundZustand>(i), std::max(gross, 32));
    }
    m_ballonIcon = HundIconErzeugen(HundZustand::Alarm, std::max(gross * 2, 64));
    m_bellIcon = HundIconErzeugen(HundZustand::Alarm, std::max(klein, 16), true);
    m_bellIconGross = HundIconErzeugen(HundZustand::Alarm, std::max(gross, 32), true);
    m_punktWarnung = PunktIconErzeugen(farbe::Warnung, std::max(klein, 16), false);
    m_punktAlarm = PunktIconErzeugen(0xE5173F, std::max(klein, 16), false);
    m_punktBellen = PunktIconErzeugen(0xE5173F, std::max(klein, 16), true);
}

void MainWindow::IconsFreigeben() {
    for (int i = 0; i < 4; ++i) {
        if (m_trayIcons[i]) DestroyIcon(m_trayIcons[i]);
        if (m_grosseIcons[i]) DestroyIcon(m_grosseIcons[i]);
        m_trayIcons[i] = m_grosseIcons[i] = nullptr;
    }
    if (m_ballonIcon) DestroyIcon(m_ballonIcon);
    if (m_bellIcon) DestroyIcon(m_bellIcon);
    if (m_bellIconGross) DestroyIcon(m_bellIconGross);
    m_ballonIcon = m_bellIcon = m_bellIconGross = nullptr;
    for (HICON* punkt : {&m_punktWarnung, &m_punktAlarm, &m_punktBellen}) {
        if (*punkt) DestroyIcon(*punkt);
        *punkt = nullptr;
    }
}

// ===========================================================================
// Fensterprozedur
// ===========================================================================
LRESULT CALLBACK MainWindow::FensterProzedur(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        self = static_cast<MainWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->m_hwnd = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->Behandeln(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT MainWindow::Behandeln(UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == m_taskbarErstellt && m_taskbarErstellt) { // Explorer wurde neu gestartet
        TrayHinzufuegen();
        return 0;
    }

    // Taskleisten-Knopf (neu) vorhanden: Icons und Overlay erneut anwenden
    if (msg == m_knopfErstellt && m_knopfErstellt) {
        if (!m_taskleiste &&
            SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m_taskleiste))) &&
            FAILED(m_taskleiste->HrInit())) {
            m_taskleiste->Release();
            m_taskleiste = nullptr;
        }
        IconZeigen(m_bellt);
        return 0;
    }

    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(m_hwnd, &ps);
        Zeichnen(hdc, ps.rcPaint);
        EndPaint(m_hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;

    case WM_SHOWWINDOW:
        if (!wp) HundTimerStoppen(); // im Tray läuft keine Animation
        break;

    case WM_SIZE:
        if (wp == SIZE_MINIMIZED) HundTimerStoppen();
        InvalidateRect(m_hwnd, nullptr, FALSE);
        return 0;

    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        mmi->ptMinTrackSize.x = static_cast<LONG>(S(1140));
        mmi->ptMinTrackSize.y = static_cast<LONG>(S(600));
        return 0;
    }

    case WM_DPICHANGED: {
        DpiAnwenden(HIWORD(wp));
        IconsErzeugen();
        ZustandAktualisieren();
        TrayAktualisieren();
        const RECT* r = reinterpret_cast<const RECT*>(lp);
        SetWindowPos(m_hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }

    case WM_MOUSEMOVE: {
        m_maus = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (!m_mausVerfolgt) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, m_hwnd, 0};
            TrackMouseEvent(&tme);
            m_mausVerfolgt = true;
        }
        if (m_daumenZiehen) {
            float sicht = m_listenRect.Height;
            float spiel = sicht - m_daumen.Height;
            if (spiel > 1 && m_inhaltHoehe > sicht) {
                float neu = m_ziehStartScroll + (static_cast<float>(m_maus.y) - m_ziehStartY) * (m_inhaltHoehe - sicht) / spiel;
                m_scroll[m_tab] = std::clamp(neu, 0.0f, m_inhaltHoehe - sicht);
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return 0;
        }
        int idx = AktuellerBereich(m_maus);
        if (idx != m_hoverIndex) { // nur die verlassene und die neue Fläche neu zeichnen
            BereichNeuZeichnen(m_hoverIndex);
            BereichNeuZeichnen(idx);
            m_hoverIndex = idx;
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        m_mausVerfolgt = false;
        m_maus = {-1, -1};
        BereichNeuZeichnen(m_hoverIndex);
        m_hoverIndex = -1;
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(m_hwnd, &p);
            SetCursor(LoadCursorW(nullptr, AktuellerBereich(p) >= 0 ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;

    case WM_LBUTTONDOWN: {
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (m_daumen.Width > 0 && m_daumen.Contains(static_cast<REAL>(p.x), static_cast<REAL>(p.y))) {
            m_daumenZiehen = true;
            m_ziehStartY = static_cast<float>(p.y);
            m_ziehStartScroll = m_scroll[m_tab];
            SetCapture(m_hwnd);
            return 0;
        }
        m_gedruecktIndex = AktuellerBereich(p);
        if (m_gedruecktIndex >= 0) SetCapture(m_hwnd);
        return 0;
    }
    case WM_LBUTTONUP: {
        if (m_daumenZiehen) {
            m_daumenZiehen = false;
            ReleaseCapture();
            return 0;
        }
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        int idx = AktuellerBereich(p);
        int gedrueckt = m_gedruecktIndex;
        m_gedruecktIndex = -1;
        if (GetCapture() == m_hwnd) ReleaseCapture();
        if (idx >= 0 && idx == gedrueckt) {
            Klickbereich b = m_bereiche[static_cast<size_t>(idx)]; // Kopie: Klicken() zeichnet ggf. neu
            Klicken(b);
        }
        return 0;
    }
    case WM_MOUSEWHEEL:
        Scrollen(-static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA * S(72));
        return 0;

    case WM_CHAR:
        if (m_nameBearbeiten && m_tab == 3 && !UeberlagerungOffen()) {
            Einstellungen e = m_whitelist.HoleEinstellungen();
            if (wp == 13 || wp == 27) m_nameBearbeiten = false;
            else if (wp == 8) { if (!e.hundeName.empty()) e.hundeName.pop_back(); }
            else if (wp >= 32 && wp != 127 && e.hundeName.size() < 20) e.hundeName += static_cast<wchar_t>(wp);
            m_whitelist.SetzeEinstellungen(e);
            StilAnwenden();
            return 0;
        }
        if (m_rundgang) {
            if (wp == 27) RundgangBeenden();
            else if (wp == 13 || wp == 32) {
                if (m_rundgang >= kRundgangSeiten) RundgangBeenden();
                else ++m_rundgang;
            }
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;
        }
        if (!m_schnuefDatei.empty()) {
            if (wp == 27) m_schnuefDatei.clear();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;
        }
        if (m_gassi) {
            if (wp == 27) m_gassi = false;
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;
        }
        if (wp == 27 && m_details) {
            m_details.reset();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;
        }
        if (m_tab != 0 || UeberlagerungOffen()) return 0;
        if (wp == 27) m_suche.clear();                       // Esc
        else if (wp == 8) { if (!m_suche.empty()) m_suche.pop_back(); }
        else if (wp >= 32 && wp != 127 && m_suche.size() < 60) m_suche += static_cast<wchar_t>(wp);
        else return 0;
        m_scroll[0] = 0;
        InvalidateRect(m_hwnd, nullptr, FALSE);
        return 0;

    case WM_KEYDOWN:
        if (wp == VK_NEXT) Scrollen(m_listenRect.Height * 0.9f);
        else if (wp == VK_PRIOR) Scrollen(-m_listenRect.Height * 0.9f);
        else if (wp == VK_HOME) Scrollen(-1e9f);
        else if (wp == VK_END) Scrollen(1e9f);
        else if (wp == VK_TAB && (GetKeyState(VK_CONTROL) & 0x8000) && !UeberlagerungOffen()) {
            m_tab = (m_tab + ((GetKeyState(VK_SHIFT) & 0x8000) ? 6 : 1)) % 7;
            if (m_tab == 2) AutostartListeLaden();
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_DROPFILES: {
        const HDROP drop = reinterpret_cast<HDROP>(wp);
        wchar_t pfad[MAX_PATH * 4] = {};
        const bool ok = DragQueryFileW(drop, 0, pfad, static_cast<UINT>(std::size(pfad))) != 0; // nur die erste Datei
        DragFinish(drop);
        if (ok && !m_lernSuche && m_lernen.empty()) {
            if (m_rundgang) RundgangBeenden(); // die letzte Seite lädt ja gerade dazu ein
            SchnueffelnStarten(pfad);
        }
        return 0;
    }

    case WM_TIMER:
        if (wp == kTimerAblage) {
            ZwischenablageLesen();
            return 0;
        }
        if (wp == kTimerSchnueffeln) {
            SchnueffelnSchritt();
            return 0;
        }
        if (wp == kTimerGassi) {
            GassiSchritt();
            return 0;
        }
        if (wp == kTimerSekunde) {
            if (m_whitelist.NachladenNoetig() && m_whitelist.Nachladen()) {
                const Einstellungen e = m_whitelist.HoleEinstellungen();
                EinstellungenAnwenden();
                if (e.rundgangGezeigt) m_rundgang = 0;
                StilAnwenden();
                VertrauenHinzufuegen({});
            }
            PauseSchritt();
            AlarmeBuendeln();
            NachholenPruefen();
            TagesberichtSchritt();
        }
        if (wp == kTimerBiss) {
            BissSchritt();
            return 0;
        }
        if (wp == kTimerIcon) {
            const bool soll = BelltGerade(GetTickCount64());
            if (soll != m_bellt) IconZeigen(soll);
            IconTimerStellen();
            return 0;
        }
        if (wp == kTimerHund) {
            HundAnimieren();
            HundTimerStellen();
        }
        if (wp == kTimerSekunde && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd)) {
            m_geraete.clear();
            for (const auto& [art, name] : {std::pair{L"microphone", L"Mikrofon: "}, std::pair{L"webcam", L"Kamera: "}}) {
                auto apps = GeraetInBenutzung(art);
                // Vertraute Programme belegen die Statuszeile nicht
                std::erase_if(apps, [&](const GeraetNutzer& n) { return !n.pfad.empty() && m_whitelist.IstVertraut(n.pfad); });
                if (apps.empty()) continue;
                if (!m_geraete.empty()) m_geraete += L"   ";
                m_geraete += name + apps.front().name;
                if (apps.size() > 1) m_geraete += L" +" + std::to_wstring(apps.size() - 1);
            }
        }
        if (wp == kTimerSekunde && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd)) {
            // Nur neu zeichnen, wenn sich etwas Sichtbares geändert haben kann. Ein volles Neuzeichnen
            // kostet rund 25 ms; jede Sekunde ohne Grund waren das Dauerlast.
            const uint64_t stand = AnzeigeStand();
            if (stand != m_anzeigeStand) {
                m_anzeigeStand = stand;
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case WM_CLOSE:
        // X minimiert in den Tray – beendet wird nur über das Tray-Menü
        ShowWindow(m_hwnd, SW_HIDE);
        if (!m_trayHinweisGezeigt) {
            m_trayHinweisGezeigt = true;
            Benachrichtigen(L"Der Wachhund wacht weiter",
                            L"Duncan's Watchdog läuft im Hintergrund. Rechtsklick auf das Hunde-Symbol im Tray für das Menü.", false);
        }
        return 0;

    case WM_QUERYENDSESSION:
        return TRUE;
    case WM_ENDSESSION:
        if (wp) Beenden();
        return 0;

    case WM_CLIPBOARDUPDATE:
        // Kurz warten: das kopierende Programm ist oft noch beschäftigt, und manche schreiben mehrmals hintereinander
        m_ablageVersuche = 0;
        SetTimer(m_hwnd, kTimerAblage, 150, nullptr);
        if (m_ablageNummer) InvalidateRect(m_hwnd, nullptr, FALSE); // „Zwischenablage leeren“ passt vielleicht nicht mehr
        return 0;

    case WM_DESTROY:
        RemoveClipboardFormatListener(m_hwnd);
        KillTimer(m_hwnd, kTimerAblage);
        KillTimer(m_hwnd, kTimerSekunde);
        KillTimer(m_hwnd, kTimerHund);
        KillTimer(m_hwnd, kTimerIcon);
        PostQuitMessage(0);
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case kMenueOeffnen: Zeigen(); break;
        case kMenuePause:
        case kMenuePause15:
        case kMenuePause60:
        case kMenuePauseMorgen: PauseBefehl(LOWORD(wp)); break;
        case kMenueBeenden: Beenden(); break;
        }
        return 0;

    default:
        break;
    }

    if (msg == WM_APP_ENGINE_EVENTS) {
        EreignisseAbholen();
        return 0;
    }
    if (msg == WM_APP_NETZWERK) {
        m_netz = m_engine.NetzwerkSchnappschuss();
        GetLocalTime(&m_netzZeit);
        if (m_tab == 1) InvalidateRect(m_hwnd, nullptr, FALSE);
        return 0;
    }
    if (msg == WM_APP_UPDATE) {
        UpdateFertig();
        return 0;
    }
    if (msg == WM_APP_LERNEN) {
        LernmodusGefunden();
        return 0;
    }
    if (msg == WM_APP_DETAILS) {
        DetailsFertig(static_cast<uint64_t>(wp));
        return 0;
    }
    if (msg == WM_APP_ZEIGEN) {
        Zeigen();
        return 0;
    }
    if (msg == WM_APP_TAB) {
        Zeigen(static_cast<int>(wp) % 7);
        return 0;
    }
    if (msg == WM_APP_TRAY) {
        switch (LOWORD(lp)) {
        case NIN_SELECT:
        case NIN_KEYSELECT:
        case WM_LBUTTONDBLCLK:
            Zeigen();
            break;
        case WM_CONTEXTMENU:
            TrayMenue();
            break;
        case NIN_BALLOONUSERCLICK:
            Zeigen(0);
            break;
        }
        return 0;
    }
    return DefWindowProcW(m_hwnd, msg, wp, lp);
}

int MainWindow::AktuellerBereich(POINT p) const {
    for (size_t i = m_bereiche.size(); i-- > 0;)
        if (m_bereiche[i].r.Contains(static_cast<REAL>(p.x), static_cast<REAL>(p.y))) return static_cast<int>(i);
    return -1;
}

void MainWindow::Scrollen(float delta) {
    if (UeberlagerungOffen()) return;
    float maxScroll = std::max(0.0f, m_inhaltHoehe - m_listenRect.Height);
    float neu = std::clamp(m_scroll[m_tab] + delta, 0.0f, maxScroll);
    if (neu != m_scroll[m_tab]) {
        m_scroll[m_tab] = neu;
        m_hoverIndex = -1;
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

// ===========================================================================
// Logik
// ===========================================================================
void MainWindow::Klicken(const Klickbereich& b) {
    switch (b.aktion) {
    case Aktion::Tab:
        m_tab = static_cast<int>(b.id);
        m_nameBearbeiten = false;
        if (m_tab == 1) m_netz = m_engine.NetzwerkSchnappschuss();
        if (m_tab == 2) AutostartListeLaden();
        break;
    case Aktion::PauseUmschalten:
        if (m_engine.IstPausiert()) PauseSetzen(false);
        else PauseMenue();
        break;
    case Aktion::Leeren: {
        const HundZustand vorher = m_zustand;
        const bool hatteFunde = !m_ereignisse.empty();
        m_ereignisse.clear();
        m_ereignisseGesamt = 0;
        m_scroll[0] = 0;
        m_engine.GemeldeteZuruecksetzen();
        VerlaufSpeichern();
        ZustandAktualisieren();
        log::Info(L"Alarm-Log geleert.");
        if (hatteFunde) BissStarten(vorher);
        break;
    }
    case Aktion::AutostartUmschalten:
        AutostartUmschalten(static_cast<int>(b.id), b.text);
        break;
    case Aktion::OrdnerOeffnen:
        ImExplorerZeigen(b.text);
        break;
    case Aktion::Vertrauen:
        DateiVertrauen(b.text);
        break;
    case Aktion::NameBearbeiten:
        m_nameBearbeiten = !m_nameBearbeiten;
        break;
    case Aktion::RasseWaehlen:
    case Aktion::FellWaehlen: {
        Einstellungen e = m_whitelist.HoleEinstellungen();
        (b.aktion == Aktion::RasseWaehlen ? e.rasse : e.fell) = static_cast<int>(b.id);
        m_whitelist.SetzeEinstellungen(e);
        StilAnwenden();
        break;
    }
    case Aktion::UpdatePruefen:
        UpdateStarten(false);
        break;
    case Aktion::UpdateHolen: {
        const std::wstring frage = L"Version " + m_update.version +
                                   L" von GitHub laden, einsetzen und den Wachhund neu starten?\n\nWhitelist, Einstellungen und Log bleiben erhalten.";
        if (MessageBoxW(m_hwnd, frage.c_str(), L"Update installieren", MB_YESNO | MB_ICONQUESTION) == IDYES) UpdateStarten(true);
        break;
    }
    case Aktion::InQuarantaene:
        QuarantaeneFragen(b.text);
        break;
    case Aktion::Wiederherstellen: {
        std::wstring fehler;
        if (!QuarantaeneWiederherstellen(b.text, fehler)) MessageBoxW(m_hwnd, fehler.c_str(), L"Quarantäne", MB_ICONERROR);
        break;
    }
    case Aktion::EndgueltigLoeschen: {
        const std::wstring datei = b.text;
        if (MessageBoxW(m_hwnd, L"Diese Datei endgültig löschen? Das lässt sich nicht rückgängig machen.", L"Quarantäne",
                        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
            break;
        std::wstring fehler;
        if (!QuarantaeneLoeschen(datei, fehler)) MessageBoxW(m_hwnd, fehler.c_str(), L"Quarantäne", MB_ICONERROR);
        else BissStarten(m_zustand);
        break;
    }
    case Aktion::Exportieren:
        BerichtExportieren();
        break;
    case Aktion::Installieren: {
        const std::wstring frage = L"Duncan's Watchdog hierhin installieren und von dort neu starten?\n\n" +
                                   OrdnerVon(InstallationsPfad());
        if (MessageBoxW(m_hwnd, frage.c_str(), L"Installieren", MB_YESNO | MB_ICONQUESTION) != IDYES) break;
        std::wstring fehler;
        if (!wd::Installieren(m_whitelist.HoleEinstellungen().mitWindowsStarten, fehler)) {
            MessageBoxW(m_hwnd, fehler.c_str(), L"Installieren", MB_ICONERROR);
            break;
        }
        ShellExecuteW(nullptr, L"open", InstallationsPfad().c_str(), L"--nach-installation", nullptr, SW_SHOWNORMAL);
        Beenden();
        return;
    }
    case Aktion::Gesehen: {
        const HundZustand vorher = m_zustand;
        const auto weg = std::erase_if(m_ereignisse, [&](const Ereignis& e) { return e.id == b.id; });
        ZustandAktualisieren();
        VerlaufSpeichern();
        if (weg) BissStarten(vorher);
        break;
    }
    case Aktion::StartFilter:
        m_startFilter = static_cast<int>(b.id);
        m_scroll[4] = 0;
        break;
    case Aktion::StartDetails: {
        std::wstring text = b.text + L"\n\n(Mit Strg+C kopierst du diesen Text.)";
        MessageBoxW(m_hwnd, text.c_str(), L"Start im Detail", MB_ICONINFORMATION);
        break;
    }
    case Aktion::NetzAnsicht:
        m_zeigeLauscher = b.id == 1;
        m_scroll[1] = 0;
        break;
    case Aktion::DetailsZeigen:
        DetailsOeffnen(b.id);
        break;
    case Aktion::DetailsSchliessen:
        m_details.reset();
        for (auto& [nr, a] : m_detailAuftraege) a.thread.request_stop(); // die Ergebnisse braucht niemand mehr
        break;
    case Aktion::VirusTotal: // nur die Prüfsumme geht an den Browser, nie die Datei
        ShellExecuteW(m_hwnd, L"open", (L"https://www.virustotal.com/gui/file/" + b.text).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    case Aktion::ShaKopieren:
        if (OpenClipboard(m_hwnd)) {
            EmptyClipboard();
            const size_t bytes = (b.text.size() + 1) * sizeof(wchar_t);
            if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                bool uebergeben = false;
                if (void* ziel = GlobalLock(mem)) {
                    memcpy(ziel, b.text.c_str(), bytes);
                    GlobalUnlock(mem);
                    uebergeben = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
                }
                if (!uebergeben) GlobalFree(mem);
            }
            CloseClipboard();
        }
        break;
    case Aktion::LernHaken:
        if (b.id < m_lernen.size()) m_lernen[b.id].second = !m_lernen[b.id].second;
        break;
    case Aktion::Blockiert: // "Weitere"
        ++m_lernSeite;
        break;
    case Aktion::LernFertig:
    case Aktion::LernAbbrechen: {
        if (b.aktion == Aktion::LernFertig)
            for (const auto& [pfad, an] : m_lernen)
                if (an) m_whitelist.ProgrammHinzufuegen(pfad);
        m_lernen.clear();
        Einstellungen e = m_whitelist.HoleEinstellungen();
        e.einrichtungErledigt = true;
        m_whitelist.SetzeEinstellungen(e);
        VertrauenHinzufuegen({});
        RundgangPruefen();
        break;
    }
    case Aktion::OrdnerVertrauen:
        OrdnerVertrauen(b.text);
        break;
    case Aktion::HerstellerVertrauen:
        HerstellerVertrauen(b.text);
        break;
    case Aktion::ZwischenablageLeeren:
        // Inzwischen etwas anderes kopiert? Dann gehört es nicht zum Fund und bleibt.
        if (m_ablageNummer && GetClipboardSequenceNumber() == m_ablageNummer && OpenClipboard(m_hwnd)) {
            EmptyClipboard();
            CloseClipboard();
            BissStarten(m_zustand);
        }
        m_ablageNummer = 0;
        break;
    case Aktion::FilterSetzen:
        m_filter = static_cast<int>(b.id);
        m_scroll[0] = 0;
        break;
    case Aktion::SucheLeeren:
        m_suche.clear();
        m_scroll[0] = 0;
        break;
    case Aktion::ProzessBeenden:
        ProzessBeendenFragen(b.pid, b.text);
        break;
    case Aktion::SensorUmschalten: {
        Einstellungen e = m_whitelist.HoleEinstellungen();
        bool* wert = b.id == 0 ? &e.autostartWaechter : b.id == 1 ? &e.prozessSpuerhund : &e.netzwerkWaechter;
        *wert = !*wert;
        m_whitelist.SetzeEinstellungen(e);
        m_engine.SetzeSensor(static_cast<Sensor>(b.id), *wert);
        break;
    }
    case Aktion::OptionUmschalten: {
        Einstellungen e = m_whitelist.HoleEinstellungen();
        if (b.id == 0) {
            if (!WhitelistManager::MitWindowsStartenAnwenden(!e.mitWindowsStarten))
                MessageBoxW(m_hwnd, L"Der Autostart-Eintrag konnte nicht geändert werden.", L"Duncan's Watchdog", MB_ICONWARNING);
            e.mitWindowsStarten = WhitelistManager::MitWindowsStartenAktiv();
        } else if (b.id == 1) {
            e.benachrichtigungen = !e.benachrichtigungen;
        } else if (b.id == 2) {
            e.updateHinweis = !e.updateHinweis;
        } else if (b.id == 3) {
            e.spielmodus = !e.spielmodus;
        } else if (b.id == 5) {
            e.entwicklermodus = !e.entwicklermodus;
            m_engine.SetzeEntwicklermodus(e.entwicklermodus);
        } else if (b.id == 6) {
            e.zwischenablage = !e.zwischenablage;
        } else {
            e.knochen = !e.knochen;
            if (e.knochen && !KnochenAuslegen()) {
                e.knochen = false;
                const std::wstring was = KnochenPruefen(); // vor dem Einsammeln fragen
                KnochenEinsammeln();
                const std::wstring text =
                    was.empty() ? L"Die Köderdateien konnten nicht angelegt werden:\n" + KnochenOrdner()
                                : was + L".\n\nVeränderte Dateien überschreibt der Wachhund nie. Sieh sie dir im Ordner an, "
                                        L"lösche sie und schalte den Knochen dann wieder ein.";
                MessageBoxW(m_hwnd, text.c_str(), L"Bewachter Knochen", MB_ICONWARNING);
                if (!was.empty()) ShellExecuteW(m_hwnd, L"open", KnochenOrdner().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            }
            m_engine.SetzeKnochen(e.knochen);
            if (!e.knochen) KnochenEinsammeln();
        }
        m_whitelist.SetzeEinstellungen(e);
        break;
    }
    case Aktion::DateiWaehlen:
        SchnueffelnStarten(DialogAuswahl(m_hwnd, false, true));
        break;
    case Aktion::SchnueffelnSchliessen:
        m_schnuefDatei.clear();
        break;
    case Aktion::GassiStarten:
        if (m_rundgang) RundgangBeenden();
        GassiStarten();
        break;
    case Aktion::TestBellen:
        if (m_rundgang) RundgangBeenden();
        TestBellen();
        break;
    case Aktion::RundgangStart:
        m_rundgang = 1;
        break;
    case Aktion::RundgangWeiter:
        ++m_rundgang;
        break;
    case Aktion::RundgangZurueck:
        if (m_rundgang > 1) --m_rundgang;
        break;
    case Aktion::RundgangEnde:
        RundgangBeenden();
        break;
    case Aktion::GassiSchliessen:
        m_gassi = false;
        break;
    case Aktion::WhitelistAufraeumen:
        WhitelistAufraeumen();
        break;
    case Aktion::OrdnerHinzufuegen: {
        std::wstring o = DialogAuswahl(m_hwnd, true);
        if (!o.empty() && m_whitelist.OrdnerHinzufuegen(o)) VertrauenHinzufuegen({});
        break;
    }
    case Aktion::ProgrammHinzufuegen: {
        std::wstring p = DialogAuswahl(m_hwnd, false);
        if (!p.empty()) VertrauenHinzufuegen(p);
        break;
    }
    case Aktion::WhitelistEntfernen:
        if (m_whitelist.Entfernen(b.text)) {
            for (auto& e : m_ereignisse)
                if (!e.pfad.empty() && !e.nurBefehl) e.vertraut = FundVertraut(e);
            m_engine.NetzwerkJetztAktualisieren();
            ZustandAktualisieren();
            VerlaufSpeichern();
        }
        break;
    case Aktion::DatenordnerOeffnen:
        ShellExecuteW(m_hwnd, L"open", DatenOrdner().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        break;
    default:
        break;
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::VertrauenHinzufuegen(const std::wstring& pfad) {
    if (!pfad.empty()) m_whitelist.ProgrammHinzufuegen(pfad);
    // Alle passenden Funde als vertraut markieren – sie zählen nicht mehr zur Stimmung
    for (auto& e : m_ereignisse)
        if (FundVertraut(e)) e.vertraut = true;
    m_engine.NetzwerkJetztAktualisieren();
    ZustandAktualisieren();
    VerlaufSpeichern();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

bool MainWindow::HerstellerZaehlt(const Ereignis& e) {
    if (!VertrauenHilft(e) || e.kategorie == Kategorie::System) return false;
    // Hier meldet sich der Wachhund auch bei vertrauten Herstellern weiter
    for (const wchar_t* t : {L"Fernzugriff", L"Vertrautes Programm wurde verändert", L"Neu: gekaperter", L"Geändert: gekaperter",
                             L"Neu: WMI", L"Geändert: WMI"})
        if (BeginntMit(e.titel, t)) return false;
    return true;
}

bool MainWindow::VertrauenHilft(const Ereignis& e) {
    return !e.pfad.empty() && !e.nurBefehl && !(e.kategorie == Kategorie::Autostart && IstBefehlsWerkzeug(e.pfad));
}

bool MainWindow::FundVertraut(const Ereignis& e) const {
    if (!VertrauenHilft(e)) return false;
    return m_whitelist.IstVertraut(e.pfad) || (HerstellerZaehlt(e) && m_whitelist.HerausgeberVertraut(e.pfad, e.signatur));
}

void MainWindow::HerstellerVertrauen(const std::wstring& name) {
    const std::wstring h = name; // Kopie: während der Rückfrage kann sich die Liste ändern
    const std::wstring frage = L"Soll allen gültig signierten Programmen dieses Herstellers vertraut werden?\n\n" + h +
                               L"\n\nDas gilt in jedem Ordner und auch nach Updates. Fernzugriff und verdächtige Befehle meldet der "
                               L"Wachhund trotzdem.\n\nNur bestätigen, wenn du den Hersteller kennst. Du kannst das unter "
                               L"„Einstellungen“ wieder entfernen.";
    if (MessageBoxW(m_hwnd, frage.c_str(), L"Hersteller vertrauen", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    m_whitelist.HerausgeberHinzufuegen(h);
    VertrauenHinzufuegen({});
    MessageBoxW(m_hwnd, (L"Eingetragen. Diesem Hersteller wird jetzt vertraut:\n\n" + h).c_str(), L"Hersteller vertrauen",
                MB_ICONINFORMATION);
}

void MainWindow::OrdnerVertrauen(const std::wstring& ordner) {
    const std::wstring o = ordner; // Kopie: während der Rückfrage kann sich die Liste ändern
    std::wstring frage = L"Soll allen Programmen in diesem Ordner (samt Unterordnern) vertraut werden?\n\n" + o +
                         L"\n\nDu kannst das unter „Einstellungen“ wieder entfernen.";
    if (OrdnerRiskant(o))
        frage += L"\n\nAchtung: In diesen Ordner kann jedes Programm etwas ablegen, das dann ungeprüft durchgeht.";
    if (MessageBoxW(m_hwnd, frage.c_str(), L"Ordner vertrauen", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    m_whitelist.OrdnerHinzufuegen(o);
    VertrauenHinzufuegen({});
    MessageBoxW(m_hwnd, (L"Eingetragen. Diesem Ordner wird jetzt vertraut:\n\n" + o).c_str(), L"Ordner vertrauen",
                MB_ICONINFORMATION);
}

void MainWindow::DateiVertrauen(const std::wstring& pfad) {
    const std::wstring p = pfad; // Kopie: während der Rückfrage kann sich die Liste ändern
    const bool geaendert = m_whitelist.IstVeraendert(p);
    VertrauenHinzufuegen(p);
    const std::wstring o = OrdnerVon(p);
    if (!geaendert || OrdnerRiskant(o)) return;
    // Wer ein verändertes Programm erneut bestätigt, baut oder aktualisiert es vermutlich öfter
    const std::wstring frage = L"„" + DateiName(p) + L"“ ist wieder vertraut – bis zur nächsten Änderung.\n\n"
                               L"Aktualisierst du das Programm öfter? Dann kann der Wachhund dem ganzen Ordner vertrauen und bleibt "
                               L"auch nach Updates still:\n\n" + o;
    if (MessageBoxW(m_hwnd, frage.c_str(), L"Ordner vertrauen?", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    m_whitelist.OrdnerHinzufuegen(o);
    VertrauenHinzufuegen({});
    MessageBoxW(m_hwnd, (L"Eingetragen. Diesem Ordner wird jetzt vertraut:\n\n" + o).c_str(), L"Ordner vertrauen",
                MB_ICONINFORMATION);
}

void MainWindow::WhitelistAufraeumen() {
    std::vector<std::wstring> tot;
    size_t riskant = 0;
    for (const auto& o : m_whitelist.Ordner()) {
        if (EintragTot(o)) tot.push_back(o);
        else if (OrdnerRiskant(o)) ++riskant;
    }
    for (const auto& p : m_whitelist.Programme())
        if (EintragTot(p)) tot.push_back(p);

    const std::wstring hinweis =
        riskant ? L"\n\nAls „Riskant“ markierte Ordner in der Liste: " + std::to_wstring(riskant) +
                      L". Die entfernt er nicht selbst – prüfe, ob du sie wirklich brauchst."
                : std::wstring();
    if (tot.empty()) {
        MessageBoxW(m_hwnd, (L"Alle Einträge zeigen auf vorhandene Dateien und Ordner." + hinweis).c_str(), L"Aufräumen",
                    MB_ICONINFORMATION);
        return;
    }
    std::wstring frage = L"Einträge, die es nicht mehr gibt: " + std::to_wstring(tot.size()) + L"\n";
    for (size_t i = 0; i < tot.size() && i < 10; ++i) frage += L"\n" + tot[i];
    if (tot.size() > 10) frage += L"\n… und " + std::to_wstring(tot.size() - 10) + L" weitere";
    frage += L"\n\nAus der Whitelist entfernen? Es werden keine Dateien gelöscht." + hinweis;
    if (MessageBoxW(m_hwnd, frage.c_str(), L"Aufräumen", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    for (const auto& eintrag : tot) m_whitelist.Entfernen(eintrag);
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::ProzessBeendenFragen(DWORD pid, const std::wstring& pfad) {
    std::wstring frage = L"Soll der Prozess „" + (pfad.empty() ? L"PID " + std::to_wstring(pid) : DateiName(pfad)) +
                         L"“ (PID " + std::to_wstring(pid) + L") wirklich beendet werden?\n\n" + pfad +
                         L"\n\nNicht gespeicherte Daten dieses Programms gehen verloren.";
    if (MessageBoxW(m_hwnd, frage.c_str(), L"Prozess beenden", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    std::wstring fehler;
    if (!WatchdogEngine::ProzessBeenden(pid, pfad, fehler))
        MessageBoxW(m_hwnd, fehler.c_str(), L"Prozess beenden", MB_ICONERROR);
    else
        BissStarten(m_zustand);
    m_engine.NetzwerkJetztAktualisieren();
}

// ---------------------------------------------------------------------------
// Pause: endet von selbst oder erinnert an sich, damit niemand unbemerkt ohne Wachhund dasteht
// ---------------------------------------------------------------------------
void MainWindow::PauseSetzen(bool pausiert, long long bis) {
    m_engine.SetzePausiert(pausiert);
    Einstellungen e = m_whitelist.HoleEinstellungen();
    e.pausiert = pausiert;
    e.pauseBis = pausiert ? bis : 0;
    m_whitelist.SetzeEinstellungen(e);
    m_pauseErinnerung = GetTickCount64() + 4ULL * 3600 * 1000;
    if (pausiert) log::Info(bis ? L"Pause " + PauseEnde() + L"." : L"Pause ohne Ende.");
    ZustandAktualisieren();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

bool MainWindow::PauseVorbei(long long bis) {
    const long long rest = bis - static_cast<long long>(time(nullptr));
    return rest <= 0 || rest > 28 * 3600; // länger geht es nicht: dann wurde die Uhr verstellt
}

std::wstring MainWindow::PauseEnde() const {
    const Einstellungen e = m_whitelist.HoleEinstellungen();
    if (!e.pausiert || !e.pauseBis) return {};
    const time_t bis = static_cast<time_t>(e.pauseBis), jetzt = time(nullptr);
    tm b{}, j{};
    if (localtime_s(&b, &bis) || localtime_s(&j, &jetzt)) return {};
    wchar_t t[40];
    swprintf_s(t, L"bis %s%02d:%02d Uhr", b.tm_yday == j.tm_yday ? L"" : L"morgen ", b.tm_hour, b.tm_min);
    return t;
}

void MainWindow::PauseBefehl(UINT menuePunkt) {
    if (m_engine.IstPausiert()) {
        PauseSetzen(false);
        return;
    }
    const time_t jetzt = time(nullptr);
    long long bis = 0;
    if (menuePunkt == kMenuePause15) bis = jetzt + 15 * 60;
    if (menuePunkt == kMenuePause60) bis = jetzt + 60 * 60;
    if (menuePunkt == kMenuePauseMorgen) {
        tm t{};
        if (localtime_s(&t, &jetzt)) return;
        if (t.tm_hour >= 5) ++t.tm_mday; // nachts um eins ist mit „morgen früh“ derselbe Tag gemeint
        t.tm_hour = 8;
        t.tm_min = t.tm_sec = 0;
        t.tm_isdst = -1;
        bis = mktime(&t);
    }
    PauseSetzen(true, bis);
}

namespace {
void PausePunkte(HMENU menue) {
    AppendMenuW(menue, MF_STRING, kMenuePause15, L"15 Minuten");
    AppendMenuW(menue, MF_STRING, kMenuePause60, L"1 Stunde");
    AppendMenuW(menue, MF_STRING, kMenuePauseMorgen, L"Bis morgen früh (8 Uhr)");
    AppendMenuW(menue, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menue, MF_STRING, kMenuePause, L"Bis ich ihn wecke");
}
} // namespace

void MainWindow::PauseMenue() {
    HMENU menue = CreatePopupMenu();
    PausePunkte(menue);
    POINT p;
    GetCursorPos(&p);
    const UINT wahl = static_cast<UINT>(TrackPopupMenuEx(menue, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, p.x, p.y, m_hwnd, nullptr));
    DestroyMenu(menue);
    if (wahl && !m_engine.IstPausiert()) PauseBefehl(wahl);
}

void MainWindow::PauseSchritt() {
    if (!m_engine.IstPausiert()) return;
    const std::wstring wer = HundName().empty() ? std::wstring(L"Der Wachhund") : HundName();
    const long long bis = m_whitelist.HoleEinstellungen().pauseBis;
    if (bis) {
        if (!PauseVorbei(bis)) {
            if (const std::wstring ende = PauseEnde(); ende != m_pauseText) { // um Mitternacht wird aus „morgen“ heute
                m_pauseText = ende;
                TrayAktualisieren();
                InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return;
        }
        PauseSetzen(false);
        Benachrichtigen(wer + L" ist wieder wach", L"Die Pause ist vorbei, dein PC wird wieder bewacht.", false);
        return;
    }
    if (GetTickCount64() < m_pauseErinnerung) return;
    m_pauseErinnerung = GetTickCount64() + 12ULL * 3600 * 1000;
    log::Info(L"Erinnerung: Die Überwachung ist noch pausiert.");
    Benachrichtigen(wer + L" schläft noch", L"Die Überwachung ist pausiert, gerade wird nichts geprüft. "
                                            L"Rechtsklick auf das Hunde-Symbol weckt ihn.", false);
}

// ---------------------------------------------------------------------------
// Neue Funde
// ---------------------------------------------------------------------------
void MainWindow::FundEinsortieren(Ereignis e) {
    // Fernzugriff-Alarme und verdächtige Befehle bleiben immer eigene Karten und werden nie von einem gewöhnlichen Fund verdrängt
    auto buendelbar = [](const Ereignis& x) {
        return (x.kategorie == Kategorie::Prozess || x.kategorie == Kategorie::Netzwerk) && !BeginntMit(x.titel, L"Fernzugriff") &&
               !x.nurBefehl;
    };
    ++m_ereignisseGesamt;
    if (buendelbar(e)) {
        const std::wstring pfad = Klein(e.pfad);
        for (auto it = m_ereignisse.begin(); it != m_ereignisse.end();) {
            const bool passt = buendelbar(*it) && ((!pfad.empty() && Klein(it->pfad) == pfad) || (!e.gruppe.empty() && it->gruppe == e.gruppe));
            if (!passt) {
                ++it;
                continue;
            }
            Ereignis alt = std::move(*it);
            it = m_ereignisse.erase(it);
            --m_ereignisseGesamt;
            const int summe = std::min(e.anzahl + alt.anzahl, 9999);
            // Der ernstere Fund bleibt stehen: Eine spätere Kleinigkeit darf keinen offenen Alarm verdecken
            if (!alt.vertraut && alt.schwere > e.schwere) {
                alt.id = e.id;
                alt.zeit = e.zeit;
                alt.pfad = e.pfad;
                if (e.pid) alt.pid = e.pid;
                std::swap(e, alt);
            }
            e.anzahl = summe;
            const int zweite = alt.kategorie != e.kategorie ? static_cast<int>(alt.kategorie) : alt.auch;
            if (e.auch < 0 && zweite >= 0 && zweite != static_cast<int>(e.kategorie)) {
                e.auch = zweite;
                if (alt.kategorie != e.kategorie && !alt.detail.empty()) e.detail += L"  ·  " + alt.detail;
            }
            if (e.ursache.empty()) e.ursache = alt.ursache;
            if (e.kette.empty()) e.kette = alt.kette;
            if (e.eltern.empty()) e.eltern = alt.eltern;
        }
    }
    m_ereignisse.push_front(std::move(e));
}

// Der Text wird nur im Arbeitsspeicher geprüft. Behalten wird er allein bei einem Fund, und auch dann nie gespeichert.
void MainWindow::ZwischenablageLesen() {
    KillTimer(m_hwnd, kTimerAblage);
    if (!m_whitelist.HoleEinstellungen().zwischenablage || m_engine.IstPausiert()) return;
    // Passwortmanager bitten mit diesem Format darum, nicht mitzulesen
    static const UINT geheim = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || IsClipboardFormatAvailable(geheim)) return;
    const HWND besitzer = GetClipboardOwner();
    if (besitzer == m_hwnd) return;
    if (!OpenClipboard(m_hwnd)) { // ein anderes Programm liest gerade
        if (++m_ablageVersuche < 10) SetTimer(m_hwnd, kTimerAblage, 100, nullptr);
        return;
    }
    std::wstring text;
    if (const HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* p = static_cast<const wchar_t*>(GlobalLock(h))) {
            // Bei sehr langen Texten Anfang und Ende: dazwischen Füllmaterial hilft also nicht beim Verstecken
            constexpr size_t kTeil = 32 * 1024;
            const size_t n = wcsnlen(p, GlobalSize(h) / sizeof(wchar_t));
            text.assign(p, std::min(n, kTeil));
            if (n > kTeil) {
                const size_t rest = std::min(n - kTeil, kTeil);
                text += L"\n";
                text.append(p + n - rest, rest);
            }
            GlobalUnlock(h);
        }
    }
    const DWORD nummer = GetClipboardSequenceNumber();
    CloseClipboard();
    if (text.empty()) return;
    DWORD pid = 0;
    if (besitzer) GetWindowThreadProcessId(besitzer, &pid);
    if (m_engine.ZwischenablagePruefen(text, pid ? WatchdogEngine::ProzessPfad(pid) : std::wstring())) m_ablageNummer = nummer;
}

void MainWindow::EreignisseAbholen() {
    auto neu = m_engine.NeueEreignisseHolen();
    if (neu.empty()) return;
    if (m_tab == 2) AutostartListeLaden();

    const size_t kartenVorher = m_ereignisse.size();
    int alarme = 0, warnungen = 0;
    size_t dringende = 0;
    std::wstring dringendTitel, dringendText; // der neueste
    std::wstring geraetWarnung; // Zugriffe auf Mikrofon/Kamera melden sich auch als Warnung
    for (auto& e : neu) {
        if (e.schwere == Schwere::Alarm) {
            ++alarme;
            if (e.dringend) {
                ++dringende;
                dringendTitel = std::wstring(L"Alarm! ") + KategorieText(e.kategorie);
                dringendText = e.titel + (e.pfad.empty() ? L"" : L"\n" + e.pfad);
            } else {
                AlarmVormerken(e);
            }
        } else if (e.schwere == Schwere::Warnung) {
            ++warnungen;
            if (e.kategorie == Kategorie::Geraet) geraetWarnung = e.titel + L"\n" + e.pfad;
        }
        FundEinsortieren(std::move(e));
    }
    // Liste bleibt beim Lesen stehen: Scrollposition um die neuen Karten verschieben
    if (m_scroll[0] > 0 && m_ereignisse.size() > kartenVorher)
        m_scroll[0] += static_cast<float>(m_ereignisse.size() - kartenVorher) * (S(144) + S(10));
    while (m_ereignisse.size() > kMaxEreignisse) m_ereignisse.pop_back();
    TatZaehlen(Tat::Geknurrt, warnungen);
    TatZaehlen(Tat::Gebellt, alarme);

    if (dringende > 0) {
        Benachrichtigen(dringende == 1 ? dringendTitel : std::to_wstring(dringende) + L" neue Alarme", dringendText, true);
        m_alarmFrei = std::max(m_alarmFrei, GetTickCount64() + 15000); // den dringenden Hinweis nicht gleich überdecken
    } else if (!geraetWarnung.empty()) {
        // Im Spielmodus zählen Mikrofon- und Kamera-Hinweise nicht als Alarm
        Benachrichtigen(L"Mikrofon/Kamera", geraetWarnung, !(m_whitelist.HoleEinstellungen().spielmodus && VollbildAktiv()));
    }
    ZustandAktualisieren();
    VerlaufSpeichern();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::AlarmVormerken(const Ereignis& e) {
    constexpr long long kWiederholung = 24 * 3600; // derselbe Inhalt meldet sich höchstens einmal am Tag
    const std::wstring gruppe = e.gruppe.empty() ? Klein(e.titel + L"|" + e.pfad) : e.gruppe;
    if (auto it = m_alarmGemeldet.find(gruppe); it != m_alarmGemeldet.end() && time(nullptr) - it->second < kWiederholung) return;
    for (const auto& w : m_wartendeAlarme)
        if (w.gruppe == gruppe) return;
    if (m_wartendeAlarme.empty()) m_alarmFrei = std::max(m_alarmFrei, GetTickCount64() + 3000); // kurz sammeln: selten kommt einer allein
    m_wartendeAlarme.push_back({gruppe, e.titel, e.pfad});
}

void MainWindow::AlarmeBuendeln() {
    if (m_wartendeAlarme.empty() || GetTickCount64() < m_alarmFrei) return;
    // Was inzwischen erledigt oder vertraut ist, muss sich nicht mehr melden
    std::erase_if(m_wartendeAlarme, [&](const WartenderAlarm& w) {
        return std::none_of(m_ereignisse.begin(), m_ereignisse.end(), [&](const Ereignis& e) {
            return !e.vertraut && e.schwere == Schwere::Alarm && (e.pfad == w.pfad || (!e.gruppe.empty() && e.gruppe == w.gruppe));
        });
    });
    if (m_wartendeAlarme.empty()) return;
    const size_t n = m_wartendeAlarme.size();
    const WartenderAlarm& erster = m_wartendeAlarme.front();
    if (n == 1) Benachrichtigen(L"Alarm! Kurz ansehen", erster.titel + (erster.pfad.empty() ? L"" : L"\n" + erster.pfad), true);
    else Benachrichtigen(std::to_wstring(n) + L" neue Alarme", erster.titel + L"\nund " + std::to_wstring(n - 1) +
                         (n == 2 ? L" weiterer" : L" weitere") + L" im Alarm-Log.", true);
    for (const auto& w : m_wartendeAlarme) m_alarmGemeldet[w.gruppe] = time(nullptr);
    m_wartendeAlarme.clear();
    m_alarmFrei = GetTickCount64() + 5 * 60 * 1000;
    GemeldeteSpeichern();
}

void MainWindow::GemeldeteLaden() {
    const auto w = json::DateiLesen(DatenOrdner() + L"\\gemeldet.json");
    if (!w || !w->IstObjekt()) return; // schlimmstenfalls meldet sich etwas einmal zu viel
    const long long jetzt = time(nullptr);
    for (const auto& [gruppe, v] : w->Eintraege()) {
        const double wann = v.AlsZahl();
        if (wann > static_cast<double>(jetzt - 24 * 3600) && wann <= static_cast<double>(jetzt)) m_alarmGemeldet[gruppe] = static_cast<long long>(wann);
    }
}

void MainWindow::GemeldeteSpeichern() const {
    json::Wert o = json::Wert::Objekt();
    const long long grenze = time(nullptr) - 24 * 3600;
    for (const auto& [gruppe, wann] : m_alarmGemeldet)
        if (wann > grenze) o.Setzen(gruppe, json::Wert::Zahl(static_cast<double>(wann)));
    json::DateiSchreiben(DatenOrdner() + L"\\gemeldet.json", o);
}

void MainWindow::AutostartListeLaden() {
    m_autostart = WatchdogEngine::AutostartListe();
    std::sort(m_autostart.begin(), m_autostart.end(), [](const AutostartEintrag& a, const AutostartEintrag& b) {
        if (a.aktiv != b.aktiv) return a.aktiv;
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
}

void MainWindow::AutostartUmschalten(int ort, const std::wstring& name) {
    const bool aktiv = WatchdogEngine::AutostartIstAktiv(ort, name);
    if (aktiv) {
        std::wstring frage = L"Soll der Autostart-Eintrag „" + name + L"“ deaktiviert werden?\n\n"
                             L"Er wird nicht gelöscht und lässt sich hier oder im Task-Manager wieder aktivieren.";
        if (MessageBoxW(m_hwnd, frage.c_str(), L"Autostart deaktivieren", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    }
    std::wstring fehler;
    bool geklappt = WatchdogEngine::AutostartSetzen(ort, name, !aktiv, fehler);
    if (!geklappt && (ort == 1 || ort == 2 || ort == 4) && name.find(L'"') == std::wstring::npos &&
        MessageBoxW(m_hwnd, L"Dieser Eintrag gilt für alle Benutzer. Jetzt mit Administratorrechten ändern?", L"Autostart",
                    MB_YESNO | MB_ICONQUESTION) == IDYES) {
        // Ein zweiter, kurzlebiger Prozess ändert nur diesen einen Vermerk
        const std::wstring argumente = L"--autostart " + std::to_wstring(ort) + (aktiv ? L" 0 \"" : L" 1 \"") + name + L"\"";
        const std::wstring exe = EigenerExePfad();
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.hwnd = m_hwnd;
        sei.lpVerb = L"runas";
        sei.lpFile = exe.c_str();
        sei.lpParameters = argumente.c_str();
        if (ShellExecuteExW(&sei) && sei.hProcess) {
            WaitForSingleObject(sei.hProcess, 15000);
            DWORD code = 1;
            GetExitCodeProcess(sei.hProcess, &code);
            CloseHandle(sei.hProcess);
            geklappt = code == 0;
        }
        if (!geklappt) fehler = L"Die Änderung mit Administratorrechten hat nicht geklappt.";
    }
    if (!geklappt) MessageBoxW(m_hwnd, fehler.c_str(), L"Autostart", MB_ICONERROR);
    if (m_tab == 2) AutostartListeLaden();
    if (geklappt && aktiv) BissStarten(m_zustand); // nur beim Deaktivieren
}

void MainWindow::StilAnwenden() {
    const Einstellungen e = m_whitelist.HoleEinstellungen();
    HundStilSetzen(e.hundeName, e.rasse, e.fell);
    IconsErzeugen();
    ZustandAktualisieren();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::UpdateStarten(bool installieren) {
    if (m_updateLaeuft) return;
    m_updateLaeuft = true;
    m_updateMeldung = installieren ? L"Lädt und prüft das Update …" : L"Der Spürhund folgt der Fährte zu GitHub …";
    m_threadInfo = m_update;
    m_threadFehler.clear();
    m_threadInstalliert = false;
    m_updateThread = std::jthread([this, installieren, hwnd = m_hwnd] {
        if (installieren) m_threadInstalliert = UpdateInstallieren(m_threadInfo, m_threadFehler);
        else m_threadInfo = UpdateSuchen();
        PostMessageW(hwnd, WM_APP_UPDATE, installieren ? 1 : 0, 0);
    });
}

void MainWindow::UpdateFertig() {
    if (m_updateThread.joinable()) m_updateThread.join();
    m_updateLaeuft = false;
    if (m_threadInstalliert) {
        ShellExecuteW(nullptr, L"open", EigenerExePfad().c_str(), L"--nach-installation", nullptr, SW_SHOWNORMAL);
        Beenden();
        return;
    }
    if (!m_threadFehler.empty()) {
        m_updateMeldung = m_threadFehler;
    } else {
        m_update = m_threadInfo;
        m_updateMeldung = m_update.meldung;
        if (m_update.neuer && !IsWindowVisible(m_hwnd))
            Benachrichtigen(L"Neue Fährte", L"Version " + m_update.version + L" ist da – unter „Hilfe“ holen.", false);
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::QuarantaeneFragen(const std::wstring& pfad) {
    const std::wstring p = pfad; // Kopie: während der Rückfrage kann sich die Liste ändern
    const std::wstring frage = L"Diese Datei in die Quarantäne verschieben?\n\n" + p +
                               L"\n\nLäuft sie gerade, wird sie vorher beendet. Unter „Einstellungen“ kannst du sie wiederherstellen.";
    if (MessageBoxW(m_hwnd, frage.c_str(), L"Quarantäne", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    std::wstring fehler;
    if (!QuarantaeneAufnehmen(p, fehler)) {
        MessageBoxW(m_hwnd, fehler.c_str(), L"Quarantäne", MB_ICONERROR);
        return;
    }
    const HundZustand vorher = m_zustand;
    std::erase_if(m_ereignisse, [&](const Ereignis& e) { return Klein(e.pfad) == Klein(p); });
    ZustandAktualisieren();
    VerlaufSpeichern();
    InvalidateRect(m_hwnd, nullptr, FALSE);
    m_schnuefDatei.clear();
    BissStarten(vorher);
}

void MainWindow::BerichtExportieren() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t datei[64];
    swprintf_s(datei, L"bericht-%04u%02u%02u-%02u%02u%02u.txt", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    const std::wstring ordner = DatenOrdner() + L"\\export";
    CreateDirectoryW(ordner.c_str(), nullptr);
    const std::wstring pfad = ordner + L"\\" + datei;

    // Befehlszeilen bleiben bewusst außen vor: darin können Passwörter stehen
    std::wstring r = L"Duncan's Watchdog " WATCHDOG_VERSION L" – Bericht vom " + ZeitText(t, true) + L"\r\n\r\n=== Funde (" +
                     std::to_wstring(m_ereignisse.size()) + L") ===\r\n";
    const wchar_t* const stufen[] = {L"Info", L"Warnung", L"ALARM"};
    for (const auto& e : m_ereignisse) {
        r += L"\r\n[" + ZeitText(e.zeit, true) + L"] " + stufen[static_cast<int>(e.schwere)] + L" · " + KategorieText(e.kategorie) +
             (e.anzahl > 1 ? L" · " + std::to_wstring(e.anzahl) + L"-mal" : L"") + L"\r\n  " + e.titel + L"\r\n";
        if (!e.pfad.empty()) r += L"  Datei: " + e.pfad + L"  (" + SignaturText(e.signatur) + L")\r\n";
        if (!e.ursache.empty()) r += L"  Warum: " + e.ursache + L"\r\n";
        if (!e.kette.empty()) r += L"  Startkette: " + e.kette + L"\r\n";
    }
    const auto starts = m_engine.StartProtokoll();
    r += L"\r\n=== Starts seit Programmstart (" + std::to_wstring(starts.size()) + L") ===\r\n";
    for (const auto& s : starts)
        r += L"\r\n[" + ZeitText(s.zeit, false) + L"] " + s.name + L"  (" + SignaturText(s.signatur) + L")\r\n  " +
             (s.pfad.empty() ? std::wstring(L"Pfad unbekannt") : s.pfad) + L"\r\n  Warum: " + s.herkunft.ursache +
             L"\r\n  Startkette: " + s.herkunft.kette + L"\r\n";

    const std::string u = "\xEF\xBB\xBF" + NachUtf8(r);
    HANDLE h = CreateFileW(pfad.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD n = 0;
    const bool ok = h != INVALID_HANDLE_VALUE && WriteFile(h, u.data(), static_cast<DWORD>(u.size()), &n, nullptr) && n == u.size();
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (!ok) {
        MessageBoxW(m_hwnd, L"Der Bericht konnte nicht gespeichert werden.", L"Export", MB_ICONERROR);
        return;
    }
    log::Info(L"Bericht exportiert: " + pfad);
    ImExplorerZeigen(pfad);
}

void MainWindow::VerlaufLaden() {
    json::Lesestatus status;
    auto w = json::DateiLesen(DatenOrdner() + L"\\verlauf.json", &status, 25);
    m_verlaufGesperrt = status == json::Lesestatus::Gesperrt;
    if (m_verlaufGesperrt) log::Warnung(L"verlauf.json ist gesperrt – neue Funde stehen diesmal nur im Protokoll.");
    if (!w || !w->IstListe()) return;
    uint64_t id = 1ULL << 48; // eigener Bereich, kollidiert nicht mit neuen IDs der Engine
    for (const auto& o : w->Elemente()) {
        if (!o.IstObjekt() || m_ereignisse.size() >= kMaxEreignisse) continue;
        auto text = [&](const wchar_t* k) { const json::Wert* v = o.Finde(k); return v ? v->AlsText() : std::wstring(); };
        auto zahl = [&](const wchar_t* k, int von, int bis, int standard) {
            const json::Wert* v = o.Finde(k);
            double d = v ? v->AlsZahl(standard) : standard;
            return d >= von && d <= bis ? static_cast<int>(d) : standard;
        };
        Ereignis e;
        e.id = id++;
        SYSTEMTIME& t = e.zeit;
        swscanf_s(text(L"zeit").c_str(), L"%hu.%hu.%hu %hu:%hu:%hu", &t.wDay, &t.wMonth, &t.wYear, &t.wHour, &t.wMinute, &t.wSecond);
        e.kategorie = static_cast<Kategorie>(zahl(L"kategorie", 0, 4, 0));
        e.schwere = static_cast<Schwere>(zahl(L"schwere", 0, 2, 0));
        e.titel = text(L"titel");
        e.detail = text(L"detail");
        e.pfad = text(L"pfad");
        e.signatur.status = static_cast<SignaturStatus>(zahl(L"signatur", 0, 3, 0));
        e.signatur.herausgeber = text(L"herausgeber");
        e.autostartOrt = zahl(L"autostartOrt", 0, 4, -1);
        e.autostartName = text(L"autostartName");
        e.eltern = text(L"eltern");
        e.ursache = text(L"ursache");
        e.kette = text(L"kette");
        e.gruppe = text(L"gruppe");
        e.anzahl = zahl(L"anzahl", 1, 9999, 1);
        e.auch = zahl(L"auch", 0, 4, -1);
        e.nurBefehl = zahl(L"nurBefehl", 0, 1, 0) == 1;
        e.vertraut = FundVertraut(e);
        m_ereignisse.push_back(std::move(e)); // PID bleibt 0: alte Prozesse nie beenden
    }
    m_ereignisseGesamt = m_ereignisse.size();
}

void MainWindow::VerlaufSpeichern() const {
    if (m_verlaufGesperrt) return;
    json::Wert liste = json::Wert::Liste();
    for (const auto& e : m_ereignisse) {
        if (BeginntMit(e.titel, L"Übung:")) continue; // Test-Bellen bleibt nicht im Verlauf
        json::Wert o = json::Wert::Objekt();
        o.Setzen(L"zeit", json::Wert::Text(ZeitText(e.zeit, true)));
        o.Setzen(L"kategorie", json::Wert::Zahl(static_cast<int>(e.kategorie)));
        o.Setzen(L"schwere", json::Wert::Zahl(static_cast<int>(e.schwere)));
        o.Setzen(L"titel", json::Wert::Text(e.titel));
        o.Setzen(L"detail", json::Wert::Text(e.detail));
        o.Setzen(L"pfad", json::Wert::Text(e.pfad));
        o.Setzen(L"eltern", json::Wert::Text(e.eltern));
        o.Setzen(L"ursache", json::Wert::Text(e.ursache));
        o.Setzen(L"kette", json::Wert::Text(e.kette));
        o.Setzen(L"signatur", json::Wert::Zahl(static_cast<int>(e.signatur.status)));
        o.Setzen(L"herausgeber", json::Wert::Text(e.signatur.herausgeber));
        if (!e.gruppe.empty()) o.Setzen(L"gruppe", json::Wert::Text(e.gruppe));
        if (e.anzahl > 1) o.Setzen(L"anzahl", json::Wert::Zahl(e.anzahl));
        if (e.nurBefehl) o.Setzen(L"nurBefehl", json::Wert::Zahl(1)); // den Befehl selbst nie speichern
        if (e.auch >= 0) o.Setzen(L"auch", json::Wert::Zahl(e.auch));
        o.Setzen(L"autostartOrt", json::Wert::Zahl(e.autostartOrt));
        o.Setzen(L"autostartName", json::Wert::Text(e.autostartName));
        liste.Anhaengen(std::move(o));
    }
    if (!json::DateiSchreiben(DatenOrdner() + L"\\verlauf.json", liste))
        log::Fehler(L"verlauf.json konnte nicht gespeichert werden.");
}

uint64_t MainWindow::AnzeigeStand() const {
    uint64_t h = 1469598103934665603ULL;
    auto mischen = [&](uint64_t v) { h = (h ^ v) * 1099511628211ULL; };
    for (const wchar_t c : m_geraete) mischen(c);               // "Mikrofon: x.exe"
    if (m_tab == 4) mischen(m_engine.StartZaehler());           // neue Zeilen im Startprotokoll
    if (m_tab == 6) {                                           // „Heute“ zählt minütlich, die Sicherheitsliste gilt 30 s
        mischen(m_wachSekunden / 60);
        mischen(GetTickCount64() / 30000);
    }
    if (m_tab == 0) {                                           // "Prozess beenden" nur solange der Prozess läuft
        size_t n = 0;
        for (const auto& e : m_ereignisse) {
            if (++n > 80) break;
            if (e.pid && e.kategorie != Kategorie::Autostart) mischen(m_engine.ProzessLaeuft(e.pid) ? e.pid : 0);
        }
    }
    return h;
}

HundZustand MainWindow::ZustandBerechnen() const {
    if (m_engine.IstPausiert()) return HundZustand::Schlafend;
    bool warnung = false;
    for (const auto& e : m_ereignisse) {
        if (e.vertraut) continue;
        if (e.schwere == Schwere::Alarm) return HundZustand::Alarm;
        if (e.schwere == Schwere::Warnung) warnung = true;
    }
    return warnung ? HundZustand::Aufmerksam : HundZustand::Wachsam;
}

void MainWindow::ZustandAktualisieren() {
    m_zustand = ZustandBerechnen();
    IconZeigen(false); // "Gesehen"/"Log leeren" beenden das Bellen sofort
    TrayAktualisieren();
    IconTimerStellen();
}

void MainWindow::IconZeigen(bool bellend) {
    m_bellt = bellend && m_zustand == HundZustand::Alarm;
    const int i = static_cast<int>(m_zustand);
    SendMessageW(m_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(m_bellt ? m_bellIcon : m_trayIcons[i]));
    SendMessageW(m_hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(m_bellt ? m_bellIconGross : m_grosseIcons[i]));
    OverlaySetzen();
    if (!m_nid.hWnd) return;
    m_nid.uFlags = NIF_ICON | NIF_SHOWTIP;
    m_nid.hIcon = m_bellt ? m_bellIcon : m_trayIcons[i];
    Shell_NotifyIconW(NIM_MODIFY, &m_nid);
}

void MainWindow::OverlaySetzen() {
    if (!m_taskleiste) return; // erst nach "TaskbarButtonCreated" möglich
    HICON punkt = nullptr;
    const wchar_t* text = L"";
    if (m_zustand == HundZustand::Alarm) {
        punkt = m_bellt ? m_punktBellen : m_punktAlarm;
        text = L"Alarm";
    } else if (m_zustand == HundZustand::Aufmerksam) {
        punkt = m_punktWarnung;
        text = L"Warnung";
    }
    m_taskleiste->SetOverlayIcon(m_hwnd, punkt, text);
}

void MainWindow::IconTimerStellen() {
    if (m_zustand != HundZustand::Alarm) {
        KillTimer(m_hwnd, kTimerIcon);
        return;
    }
    // Nur an den Umschaltpunkten aufwachen (viermal je 3,2 s)
    SetTimer(m_hwnd, kTimerIcon, MsBisBellwechsel(GetTickCount64()) + 5, nullptr);
}

void MainWindow::Zeigen(int tab) {
    if (tab >= 0) {
        m_tab = tab;
        if (m_tab == 1) m_netz = m_engine.NetzwerkSchnappschuss();
        if (m_tab == 2) AutostartListeLaden();
    }
    RundgangPruefen();
    if (IsIconic(m_hwnd)) ShowWindow(m_hwnd, SW_RESTORE);
    else ShowWindow(m_hwnd, SW_SHOW);
    SetForegroundWindow(m_hwnd);
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::Beenden() {
    if (m_beendet) return;
    m_beendet = true;
    m_engine.Stoppen();
    if (m_nid.hWnd) {
        Shell_NotifyIconW(NIM_DELETE, &m_nid);
        m_nid.hWnd = nullptr;
    }
    DestroyWindow(m_hwnd);
}

// ===========================================================================
// System-Tray
// ===========================================================================
void MainWindow::TrayHinzufuegen() {
    m_nid = {};
    m_nid.cbSize = sizeof(m_nid);
    m_nid.hWnd = m_hwnd;
    m_nid.uID = 1;
    m_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    m_nid.uCallbackMessage = WM_APP_TRAY;
    m_nid.hIcon = m_trayIcons[static_cast<int>(m_zustand)];
    wcsncpy_s(m_nid.szTip, L"Duncan's Watchdog", _TRUNCATE);
    Shell_NotifyIconW(NIM_ADD, &m_nid);
    m_nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &m_nid);
    TrayAktualisieren();
}

void MainWindow::TrayAktualisieren() {
    if (!m_nid.hWnd) return;
    m_nid.uFlags = NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    m_nid.hIcon = m_bellt ? m_bellIcon : m_trayIcons[static_cast<int>(m_zustand)];
    std::wstring tip = std::wstring(L"Duncan's Watchdog\n") + ZustandsText(m_zustand);
    if (const std::wstring ende = PauseEnde(); !ende.empty()) tip += L" " + ende;
    wcsncpy_s(m_nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &m_nid);
}

void MainWindow::TrayMenue() {
    HMENU menue = CreatePopupMenu();
    AppendMenuW(menue, MF_STRING, kMenueOeffnen, L"Wachhund öffnen");
    if (m_engine.IstPausiert()) {
        AppendMenuW(menue, MF_STRING, kMenuePause, L"Überwachung fortsetzen");
    } else {
        HMENU dauer = CreatePopupMenu(); // gehört nach dem Anhängen zum Menü und wird mit ihm freigegeben
        PausePunkte(dauer);
        AppendMenuW(menue, MF_POPUP, reinterpret_cast<UINT_PTR>(dauer), L"Überwachung pausieren");
    }
    AppendMenuW(menue, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menue, MF_STRING, kMenueBeenden, L"Beenden");
    SetMenuDefaultItem(menue, kMenueOeffnen, FALSE);

    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(m_hwnd); // nötig, damit das Menü beim Wegklicken schließt
    UINT flags = TPM_RIGHTBUTTON | (GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN);
    TrackPopupMenuEx(menue, flags, p.x, p.y, m_hwnd, nullptr);
    PostMessageW(m_hwnd, WM_NULL, 0, 0);
    DestroyMenu(menue);
}

bool MainWindow::VollbildAktiv() {
    QUERY_USER_NOTIFICATION_STATE s{};
    if (FAILED(SHQueryUserNotificationState(&s))) return false;
    return s == QUNS_BUSY || s == QUNS_RUNNING_D3D_FULL_SCREEN || s == QUNS_PRESENTATION_MODE;
}

void MainWindow::NachholenPruefen() {
    if (!m_zurueckgehalten || VollbildAktiv()) return;
    const int n = m_zurueckgehalten;
    m_zurueckgehalten = 0;
    Benachrichtigen(L"Während du beschäftigt warst",
                    std::to_wstring(n) + (n == 1 ? L" Hinweis wartet" : L" Hinweise warten") + L" im Alarm-Log.", false);
}

void MainWindow::Benachrichtigen(const std::wstring& titel, const std::wstring& text, bool alarm) {
    if (!m_nid.hWnd) return;
    const Einstellungen einst = m_whitelist.HoleEinstellungen();
    if (!einst.benachrichtigungen) return;
    if (!alarm && einst.spielmodus && VollbildAktiv()) {
        ++m_zurueckgehalten;
        return;
    }
    NOTIFYICONDATAW n = m_nid;
    n.uFlags = NIF_INFO;
    wcsncpy_s(n.szInfoTitle, titel.c_str(), _TRUNCATE);
    wcsncpy_s(n.szInfo, text.c_str(), _TRUNCATE);
    n.dwInfoFlags = NIIF_RESPECT_QUIET_TIME;
    if (alarm && m_ballonIcon) {
        n.dwInfoFlags |= NIIF_USER | NIIF_LARGE_ICON;
        n.hBalloonIcon = m_ballonIcon;
    } else {
        n.dwInfoFlags |= NIIF_INFO | NIIF_NOSOUND;
    }
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

} // namespace wd
