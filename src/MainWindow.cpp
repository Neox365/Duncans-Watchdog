// MainWindow.cpp – komplette Oberfläche: Kopfzeile mit Tabs, Alarm-Log, Netzwerk-Monitor,
// Sensoren & Whitelist, System-Tray und Benachrichtigungen.
#include "MainWindow.h"
#include "Common.h"
#include "Geraete.h"
#include "Hash.h"
#include "Installer.h"
#include "Json.h"
#include "Log.h"
#include "WhitelistManager.h"

#include <windowsx.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>

using namespace Gdiplus;

namespace wd {

namespace {

constexpr UINT_PTR kTimerSekunde = 1;
constexpr UINT_PTR kTimerHund = 2;
constexpr UINT kMenueOeffnen = 1001;
constexpr UINT kMenuePause   = 1002;
constexpr UINT kMenueBeenden = 1003;
constexpr UINT WM_APP_TAB    = WM_APP + 5; // wParam = Tab-Index (für Tests/Automatisierung)
constexpr size_t kMaxEreignisse = 500;

enum KnopfStil { Primaer = 0, Sekundaer = 1, Gefahr = 2, Erfolg = 3 };

const wchar_t* const kTabNamen[4] = {L"Alarm-Log", L"Netzwerk-Monitor", L"Autostart", L"Sensoren & Whitelist"};

GraphicsPath* RundPfad(GraphicsPath& p, const RectF& r, float radius) {
    float d = std::min(radius * 2, std::min(r.Width, r.Height));
    if (d <= 0.5f) { p.AddRectangle(r); return &p; }
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    p.CloseFigure();
    return &p;
}

void RundFuellen(Graphics& g, const RectF& r, float radius, const Color& c) {
    GraphicsPath p;
    SolidBrush b(c);
    g.FillPath(&b, RundPfad(p, r, radius));
}

void RundRahmen(Graphics& g, const RectF& r, float radius, const Color& c, float dicke) {
    GraphicsPath p;
    Pen stift(c, dicke);
    g.DrawPath(&stift, RundPfad(p, r, radius));
}

uint32_t SchwereFarbe(const Ereignis& e) {
    if (e.vertraut) return farbe::Sicher;
    switch (e.schwere) {
    case Schwere::Alarm:   return farbe::Alarm;
    case Schwere::Warnung: return farbe::Warnung;
    default:               return farbe::Akzent;
    }
}

uint32_t KategorieFarbe(Kategorie k) {
    switch (k) {
    case Kategorie::Autostart: return farbe::Alarm;
    case Kategorie::Prozess:   return farbe::Warnung;
    case Kategorie::Netzwerk:  return farbe::Akzent;
    default:                   return farbe::Schlafend;
    }
}

uint32_t SignaturFarbe(const SignaturInfo& s) {
    switch (s.status) {
    case SignaturStatus::Signiert:   return farbe::Sicher;
    case SignaturStatus::Unsigniert: return farbe::Alarm;
    case SignaturStatus::Ungueltig:  return farbe::Warnung;
    default:                         return farbe::Schlafend;
    }
}

std::wstring SignaturAbzeichen(const SignaturInfo& s) {
    if (s.status == SignaturStatus::Signiert && !s.herausgeber.empty()) {
        std::wstring h = s.herausgeber;
        if (h.size() > 34) h = h.substr(0, 33) + L"…";
        return L"Signiert: " + h;
    }
    return SignaturText(s);
}

// Ordner im Explorer öffnen und Datei markieren
void ImExplorerZeigen(const std::wstring& pfad) {
    if (pfad.empty()) return;
    if (GetFileAttributesW(pfad.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (PIDLIST_ABSOLUTE pidl = ILCreateFromPathW(pfad.c_str())) {
            SHOpenFolderAndSelectItems(pidl, 0, nullptr, 0);
            ILFree(pidl);
            return;
        }
    }
    std::wstring ordner = OrdnerVon(pfad);
    if (!ordner.empty() && GetFileAttributesW(ordner.c_str()) != INVALID_FILE_ATTRIBUTES)
        ShellExecuteW(nullptr, L"open", ordner.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    else
        MessageBoxW(nullptr, (L"Der Ordner existiert nicht mehr:\n" + pfad).c_str(), L"Duncan's Watchdog", MB_ICONINFORMATION);
}

// Ordner- bzw. Datei-Auswahl (IFileOpenDialog)
std::wstring DialogAuswahl(HWND besitzer, bool ordner) {
    std::wstring ergebnis;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return {};
    DWORD optionen = 0;
    dlg->GetOptions(&optionen);
    if (ordner) {
        dlg->SetOptions(optionen | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        dlg->SetTitle(L"Vertrauenswürdigen Ordner wählen");
    } else {
        COMDLG_FILTERSPEC filter[] = {{L"Programme (*.exe)", L"*.exe"}, {L"Alle Dateien", L"*.*"}};
        dlg->SetFileTypes(2, filter);
        dlg->SetOptions(optionen | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
        dlg->SetTitle(L"Vertrauenswürdiges Programm wählen");
    }
    if (SUCCEEDED(dlg->Show(besitzer))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                ergebnis = p;
                CoTaskMemFree(p);
            }
            item->Release();
        }
    }
    dlg->Release();
    return ergebnis;
}

// Sammelordner, in denen auch Fremdes landet, dürfen nicht pauschal vertraut werden
bool OrdnerZuBreit(const std::wstring& ordner) {
    const std::wstring o = Klein(ordner);
    if (o.size() <= 3 || Enthaelt(o + L"\\", L"\\temp\\") || Enthaelt(o + L"\\", L"\\downloads\\")) return true;
    static const std::vector<std::wstring> breit = [] {
        std::vector<std::wstring> r;
        for (const wchar_t* v : {L"%ProgramW6432%", L"%ProgramFiles(x86)%", L"%ProgramData%", L"%SystemRoot%", L"%PUBLIC%",
                                 L"%USERPROFILE%", L"%USERPROFILE%\\Desktop", L"%USERPROFILE%\\Documents", L"%APPDATA%",
                                 L"%LOCALAPPDATA%", L"%LOCALAPPDATA%\\Programs", L"%SystemDrive%\\Users"}) {
            wchar_t b[MAX_PATH] = {};
            ExpandEnvironmentStringsW(v, b, MAX_PATH);
            r.push_back(Klein(b));
        }
        return r;
    }();
    return std::find(breit.begin(), breit.end(), o) != breit.end();
}

std::wstring Zeitstempel(const SYSTEMTIME& t) {
    SYSTEMTIME heute;
    GetLocalTime(&heute);
    if (t.wDay == heute.wDay && t.wMonth == heute.wMonth && t.wYear == heute.wYear) return ZeitText(t, false);
    wchar_t b[32];
    swprintf_s(b, L"%02u.%02u. %02u:%02u", t.wDay, t.wMonth, t.wHour, t.wMinute);
    return b;
}

} // namespace

// ===========================================================================
// Aufbau
// ===========================================================================
MainWindow::MainWindow(HINSTANCE instanz, WhitelistManager& whitelist, WatchdogEngine& engine)
    : m_instanz(instanz), m_whitelist(whitelist), m_engine(engine) {}

MainWindow::~MainWindow() {
    if (m_nid.hWnd) Shell_NotifyIconW(NIM_DELETE, &m_nid);
    IconsFreigeben();
    if (m_hundHintergrund) DeleteObject(m_hundHintergrund);
}

bool MainWindow::Erstellen(bool imTrayStarten) {
    m_taskbarErstellt = RegisterWindowMessageW(L"TaskbarCreated");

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
    int b = static_cast<int>(S(1040)), h = static_cast<int>(S(740));
    HMONITOR mon = MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    const RECT& a = mi.rcWork;
    b = std::min(b, static_cast<int>(a.right - a.left));
    h = std::min(h, static_cast<int>(a.bottom - a.top));
    SetWindowPos(m_hwnd, nullptr, a.left + (a.right - a.left - b) / 2, a.top + (a.bottom - a.top - h) / 2, b, h,
                 SWP_NOZORDER | SWP_NOACTIVATE);

    Einstellungen e = m_whitelist.HoleEinstellungen();
    m_engine.SetzePausiert(e.pausiert);
    m_engine.SetzeSensor(Sensor::Autostart, e.autostartWaechter);
    m_engine.SetzeSensor(Sensor::Prozess, e.prozessSpuerhund);
    m_engine.SetzeSensor(Sensor::Netzwerk, e.netzwerkWaechter);

    VerlaufLaden();
    m_zustand = ZustandBerechnen();
    IconsErzeugen();
    TrayHinzufuegen();
    ZustandAktualisieren();
    SetTimer(m_hwnd, kTimerSekunde, 1000, nullptr);
    SetTimer(m_hwnd, kTimerHund, 50, nullptr);

    if (!imTrayStarten && !e.einrichtungErledigt) {
        for (const auto& p : m_engine.UnbekannteProgramme()) m_lernen.emplace_back(p, false);
        if (m_lernen.empty()) {
            e.einrichtungErledigt = true;
            m_whitelist.SetzeEinstellungen(e);
        }
    }

    if (!imTrayStarten) {
        ShowWindow(m_hwnd, SW_SHOWNORMAL);
        UpdateWindow(m_hwnd);
    }
    return true;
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
}

void MainWindow::IconsFreigeben() {
    for (int i = 0; i < 4; ++i) {
        if (m_trayIcons[i]) DestroyIcon(m_trayIcons[i]);
        if (m_grosseIcons[i]) DestroyIcon(m_grosseIcons[i]);
        m_trayIcons[i] = m_grosseIcons[i] = nullptr;
    }
    if (m_ballonIcon) DestroyIcon(m_ballonIcon);
    m_ballonIcon = nullptr;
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

    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(m_hwnd, &ps);
        Zeichnen(hdc);
        EndPaint(m_hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;

    case WM_SIZE:
        InvalidateRect(m_hwnd, nullptr, FALSE);
        return 0;

    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
        mmi->ptMinTrackSize.x = static_cast<LONG>(S(1000));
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
        if (idx != m_hoverIndex) {
            m_hoverIndex = idx;
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        m_mausVerfolgt = false;
        m_maus = {-1, -1};
        if (m_hoverIndex != -1) {
            m_hoverIndex = -1;
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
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
        if (wp == 27 && m_details) {
            m_details.reset();
            InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;
        }
        if (m_tab != 0 || m_details || !m_lernen.empty()) return 0;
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
        else if (wp == VK_TAB && (GetKeyState(VK_CONTROL) & 0x8000)) {
            m_tab = (m_tab + ((GetKeyState(VK_SHIFT) & 0x8000) ? 3 : 1)) % 4;
            if (m_tab == 2) AutostartListeLaden();
            InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_TIMER:
        if (wp == kTimerHund) HundAnimieren();
        if (wp == kTimerSekunde && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd)) {
            m_geraete.clear();
            for (const auto& [art, name] : {std::pair{L"microphone", L"Mikrofon: "}, std::pair{L"webcam", L"Kamera: "}}) {
                const auto apps = GeraetInBenutzung(art);
                if (apps.empty()) continue;
                if (!m_geraete.empty()) m_geraete += L"   ";
                m_geraete += name + apps.front();
                if (apps.size() > 1) m_geraete += L" +" + std::to_wstring(apps.size() - 1);
            }
        }
        if (wp == kTimerSekunde && IsWindowVisible(m_hwnd) && !IsIconic(m_hwnd))
            InvalidateRect(m_hwnd, nullptr, FALSE); // Zeitangaben und "Prozess beenden"-Knöpfe aktuell halten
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

    case WM_DESTROY:
        KillTimer(m_hwnd, kTimerSekunde);
        KillTimer(m_hwnd, kTimerHund);
        PostQuitMessage(0);
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case kMenueOeffnen: Zeigen(); break;
        case kMenuePause:   PauseSetzen(!m_engine.IstPausiert()); break;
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
    if (msg == WM_APP_ZEIGEN) {
        Zeigen();
        return 0;
    }
    if (msg == WM_APP_TAB) {
        Zeigen(static_cast<int>(wp) % 4);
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
    float maxScroll = std::max(0.0f, m_inhaltHoehe - m_listenRect.Height);
    float neu = std::clamp(m_scroll[m_tab] + delta, 0.0f, maxScroll);
    if (neu != m_scroll[m_tab]) {
        m_scroll[m_tab] = neu;
        m_hoverIndex = -1;
        InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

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
void MainWindow::Zeichnen(HDC hdc) {
    RECT rc;
    GetClientRect(m_hwnd, &rc);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ alt = SelectObject(mem, bmp);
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
        case 0: AlarmLogZeichnen(g, fw, fh); break;
        case 1: NetzwerkZeichnen(g, fw, fh); break;
        case 2: AutostartZeichnen(g, fw, fh); break;
        default: EinstellungenZeichnen(g, fw, fh); break;
        }
        ScrollleisteZeichnen(g);
        if (m_details) DetailsZeichnen(g, fw, fh);
        if (!m_lernen.empty()) LernmodusZeichnen(g, fw, fh);
    }
    BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, alt);
    DeleteObject(bmp);
    DeleteDC(mem);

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
    HundZeichnen(g, RectF(S(20), S(12), S(44), S(44)), m_zustand, false);
    Text(g, L"Duncan's Watchdog", m_schrift.titel.get(), farbe::Text, RectF(S(74), S(13), S(260), S(24)));
    Text(g, L"v" WATCHDOG_VERSION L"  ·  100 % lokal  ·  ohne Telemetrie", m_schrift.klein.get(), farbe::TextGedimmt,
         RectF(S(74), S(37), S(300), S(18)));

    // Tabs oben rechts
    float x = breite - S(20);
    for (int i = 3; i >= 0; --i) {
        std::wstring name = kTabNamen[i];
        float tb = TextBreite(g, name, m_schrift.fett.get()) + S(32);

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
        Text(g, name, m_schrift.fett.get(), tf, RectF(r.X + S(16), r.Y, tb - S(32) - (offen ? zb + S(8) : 0), r.Height));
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
    g.Flush(FlushIntentionSync);
    HDC dc = g.GetHDC();
    HintergrundMerken(dc);
    g.ReleaseHDC(dc);
    m_pose = PoseBerechnen(m_zustand, GetTickCount64());
    HundZeichnen(g, RectF(karte.X + S(16), karte.Y + S(9), S(140), S(140)), m_zustand, true, m_pose);

    // Knöpfe rechts
    float knopfRechts = karte.GetRight() - S(22);
    bool pausiert = m_engine.IstPausiert();
    float l1 = Knopf(g, knopfRechts, karte.Y + S(44), pausiert ? L"Überwachung fortsetzen" : L"Überwachung pausieren",
                     Primaer, Aktion::PauseUmschalten);
    float l2 = Knopf(g, knopfRechts, karte.Y + S(84), L"Log leeren", Sekundaer, Aktion::Leeren);
    float textRechts = std::min(l1, l2) - S(20);

    float tx = karte.X + S(172);
    float tb = std::max(S(100), textRechts - tx);
    Text(g, L"STATUS DES WACHHUNDS", m_schrift.badge.get(), farbe::TextGedimmt, RectF(tx, karte.Y + S(18), tb, S(18)));
    Text(g, ZustandsTitel(m_zustand), m_schrift.zustand.get(), zf, RectF(tx, karte.Y + S(38), tb, S(40)));
    Text(g, ZustandsText(m_zustand), m_schrift.normalText.get(), farbe::Text, RectF(tx, karte.Y + S(80), tb, S(22)));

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
        if (m_filter != 0 && static_cast<int>(e.kategorie) != m_filter) continue;
        if (!such.empty() && !Enthaelt(Klein(e.titel + L" " + e.pfad + L" " + e.detail), such)) continue;
        sichtbar.push_back(&e);
    }

    m_listenRect = RectF(rand, ly + S(36), breite - 2 * rand, std::max(S(40), hoehe - (ly + S(36)) - S(18)));

    const float kh = S(122), abstand = S(10);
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
    float knopfLinks = rechts;
    if (e.pid && e.kategorie != Kategorie::Autostart && m_engine.ProzessLaeuft(e.pid))
        knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Prozess beenden", Gefahr, Aktion::ProzessBeenden, e.id, e.pid, e.pfad) - S(8);
    if (!e.pfad.empty() && !e.vertraut && e.schwere != Schwere::Info)
        knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Vertrauen (Whitelist)", Erfolg, Aktion::Vertrauen, e.id, 0, e.pfad) - S(8);
    if (!e.pfad.empty() && !e.vertraut && e.schwere != Schwere::Info && !OrdnerZuBreit(OrdnerVon(e.pfad)))
        knopfLinks = Knopf(g, knopfLinks, zeile1 - S(3), L"Ordner vertrauen", Erfolg, Aktion::OrdnerVertrauen, e.id, 0,
                           OrdnerVon(e.pfad)) - S(8);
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
    abzeichenWennPlatz(KategorieText(e.kategorie), KategorieFarbe(e.kategorie));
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
    if (!e.detail.empty())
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
        unter = L"Der Netzwerk-Wächter ist ausgeschaltet (Tab „Sensoren & Whitelist“).";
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
            std::wstring t = anzahl > 1 ? ziel + L"  ×" + std::to_wstring(anzahl) : ziel;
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
        const bool vertraut = !a.ziel.empty() && m_whitelist.IstVertraut(a.ziel);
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
        Text(g, L"Gesamte Überwachung ist pausiert", m_schrift.badge.get(), farbe::Schlafend, RectF(x0, y, b, S(24)), false,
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
        {L"Benachrichtigungen bei Alarm", L"Zeigt eine Windows-Benachrichtigung, wenn der Wachhund anschlägt.",
         e.benachrichtigungen, Aktion::OptionUmschalten, 1},
    };
    zeilenKarte(optionen, 2);

    // --- Rudel-Whitelist ----------------------------------------------------------
    y += S(28);
    Text(g, L"Rudel-Whitelist", m_schrift.ueberschrift.get(), farbe::Text, RectF(x0, y, b * 0.5f, S(28)));
    float kr = Knopf(g, x0 + b, y, L"Programm hinzufügen", Sekundaer, Aktion::ProgrammHinzufuegen) - S(8);
    Knopf(g, kr, y, L"Ordner hinzufügen", Primaer, Aktion::OrdnerHinzufuegen);
    y += S(36);
    Text(g, L"Programme in diesen Ordnern und diese Programme lässt der Wachhund stillschweigend passieren. "
            L"Windows-Systempfade sind immer vertraut.",
         m_schrift.klein.get(), farbe::TextGedimmt, RectF(x0, y, b, S(20)));
    y += S(30);

    auto ordner = m_whitelist.Ordner();
    auto programme = m_whitelist.Programme();
    const float zh = S(52);
    size_t n = ordner.size() + programme.size();
    RectF liste(x0, y, b, n ? zh * static_cast<float>(n) : S(64));
    RundFuellen(g, liste, S(12), GdiFarbe(farbe::Karte));
    if (n == 0) {
        Text(g, L"Noch keine vertrauenswürdigen Einträge. Nutze „Vertrauen“ an einem Fund oder füge oben Ordner hinzu.",
             m_schrift.normalText.get(), farbe::TextGedimmt, RectF(x0 + S(20), y, b - S(40), S(64)));
    } else {
        Pen trenner(GdiFarbe(farbe::Rahmen), S(1));
        size_t i = 0;
        auto eintrag = [&](const std::wstring& pfad, bool istOrdner) {
            float zy = y + zh * static_cast<float>(i);
            if (i > 0) g.DrawLine(&trenner, x0 + S(20), zy, x0 + b - S(20), zy);
            float ax = x0 + S(20);
            float ab = Abzeichen(g, ax, zy + (zh - S(22)) / 2, istOrdner ? L"Ordner" : L"Programm",
                                 istOrdner ? farbe::Akzent : farbe::Sicher);
            float kl = Knopf(g, x0 + b - S(20), zy + (zh - S(28)) / 2, L"Entfernen", Gefahr, Aktion::WhitelistEntfernen, 0, 0, pfad);
            float tx = ax + std::max(ab, S(84)) + S(12);
            Text(g, pfad, m_schrift.normalText.get(), farbe::Text, RectF(tx, zy, kl - S(12) - tx, zh), true);
            ++i;
        };
        for (const auto& o : ordner) eintrag(o, true);
        for (const auto& p : programme) eintrag(p, false);
    }
    y += liste.Height;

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

void MainWindow::HintergrundMerken(HDC quelle) {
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

void MainWindow::HundAnimieren() {
    // Nur wenn der Hund wirklich zu sehen ist und sich etwas ändert
    if (m_tab != 0 || !m_hundHintergrund || IsRectEmpty(&m_hundRect) || !IsWindowVisible(m_hwnd) || IsIconic(m_hwnd)) return;
    const HundPose pose = PoseBerechnen(m_zustand, GetTickCount64());
    if (pose == m_pose) return;
    m_pose = pose;

    const int b = m_hundRect.right - m_hundRect.left, h = m_hundRect.bottom - m_hundRect.top;
    HDC fenster = GetDC(m_hwnd);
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
    DeleteObject(bild);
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
        d.sha = Sha256(d.e.pfad);
        d.e.signatur = WatchdogEngine::SignaturPruefen(d.e.pfad);
    }
    m_details = std::move(d);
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
        {L"Datei", d.e.pfad},
        {L"Signatur", signatur},
        {L"Größe", d.groesse},
        {L"Erstellt", d.erstellt},
        {L"Geändert", d.geaendert},
        {L"Gestartet von", d.e.eltern},
        {L"SHA-256", d.sha},
        {L"Gefunden", ZeitText(d.e.zeit, true)},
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
    if (!d.sha.empty()) Knopf(g, l, ky, L"SHA-256 kopieren", Sekundaer, Aktion::ShaKopieren, 0, 0, d.sha);
}

void MainWindow::LernmodusZeichnen(Graphics& g, float breite, float hoehe) {
    m_bereiche.clear(); // alles darunter ist gesperrt
    m_daumen = RectF();
    SetRectEmpty(&m_hundRect);
    SolidBrush dunkel(GdiFarbe(0x000000, 170));
    g.FillRectangle(&dunkel, 0.0f, 0.0f, breite, hoehe);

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

// ===========================================================================
// Logik
// ===========================================================================
void MainWindow::Klicken(const Klickbereich& b) {
    switch (b.aktion) {
    case Aktion::Tab:
        m_tab = static_cast<int>(b.id);
        if (m_tab == 1) m_netz = m_engine.NetzwerkSchnappschuss();
        if (m_tab == 2) AutostartListeLaden();
        break;
    case Aktion::PauseUmschalten:
        PauseSetzen(!m_engine.IstPausiert());
        break;
    case Aktion::Leeren:
        m_ereignisse.clear();
        m_ereignisseGesamt = 0;
        m_scroll[0] = 0;
        m_engine.GemeldeteZuruecksetzen();
        VerlaufSpeichern();
        ZustandAktualisieren();
        log::Info(L"Alarm-Log geleert.");
        break;
    case Aktion::AutostartUmschalten:
        AutostartUmschalten(static_cast<int>(b.id), b.text);
        break;
    case Aktion::OrdnerOeffnen:
        ImExplorerZeigen(b.text);
        break;
    case Aktion::Vertrauen:
        VertrauenHinzufuegen(b.text);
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
    case Aktion::NetzAnsicht:
        m_zeigeLauscher = b.id == 1;
        m_scroll[1] = 0;
        break;
    case Aktion::DetailsZeigen:
        DetailsOeffnen(b.id);
        break;
    case Aktion::DetailsSchliessen:
        m_details.reset();
        break;
    case Aktion::ShaKopieren:
        if (OpenClipboard(m_hwnd)) {
            EmptyClipboard();
            const size_t bytes = (b.text.size() + 1) * sizeof(wchar_t);
            if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                memcpy(GlobalLock(mem), b.text.c_str(), bytes);
                GlobalUnlock(mem);
                if (!SetClipboardData(CF_UNICODETEXT, mem)) GlobalFree(mem);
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
        break;
    }
    case Aktion::OrdnerVertrauen:
        OrdnerVertrauen(b.text);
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
        } else {
            e.benachrichtigungen = !e.benachrichtigungen;
        }
        m_whitelist.SetzeEinstellungen(e);
        break;
    }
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
                if (!e.pfad.empty()) e.vertraut = m_whitelist.IstVertraut(e.pfad);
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
        if (!e.pfad.empty() && m_whitelist.IstVertraut(e.pfad)) e.vertraut = true;
    m_engine.NetzwerkJetztAktualisieren();
    ZustandAktualisieren();
    VerlaufSpeichern();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::OrdnerVertrauen(const std::wstring& ordner) {
    const std::wstring o = ordner; // Kopie: während der Rückfrage kann sich die Liste ändern
    std::wstring frage = L"Soll allen Programmen in diesem Ordner (samt Unterordnern) vertraut werden?\n\n" + o +
                         L"\n\nDu kannst das unter „Sensoren & Whitelist“ wieder entfernen.";
    if (MessageBoxW(m_hwnd, frage.c_str(), L"Ordner vertrauen", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    m_whitelist.OrdnerHinzufuegen(o);
    VertrauenHinzufuegen({});
}

void MainWindow::ProzessBeendenFragen(DWORD pid, const std::wstring& pfad) {
    std::wstring frage = L"Soll der Prozess „" + (pfad.empty() ? L"PID " + std::to_wstring(pid) : DateiName(pfad)) +
                         L"“ (PID " + std::to_wstring(pid) + L") wirklich beendet werden?\n\n" + pfad +
                         L"\n\nNicht gespeicherte Daten dieses Programms gehen verloren.";
    if (MessageBoxW(m_hwnd, frage.c_str(), L"Prozess beenden", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    std::wstring fehler;
    if (!WatchdogEngine::ProzessBeenden(pid, pfad, fehler))
        MessageBoxW(m_hwnd, fehler.c_str(), L"Prozess beenden", MB_ICONERROR);
    m_engine.NetzwerkJetztAktualisieren();
}

void MainWindow::PauseSetzen(bool pausiert) {
    m_engine.SetzePausiert(pausiert);
    Einstellungen e = m_whitelist.HoleEinstellungen();
    e.pausiert = pausiert;
    m_whitelist.SetzeEinstellungen(e);
    ZustandAktualisieren();
    InvalidateRect(m_hwnd, nullptr, FALSE);
}

void MainWindow::EreignisseAbholen() {
    auto neu = m_engine.NeueEreignisseHolen();
    if (neu.empty()) return;
    if (m_tab == 2) AutostartListeLaden();

    size_t neueAlarme = 0;
    for (auto& e : neu) {
        ++m_ereignisseGesamt;
        if (e.schwere == Schwere::Alarm) ++neueAlarme;
        // Wiederholte Prozess-/Netzwerk-Funde ersetzen den alten Eintrag, statt den Verlauf zu füllen
        if (e.kategorie == Kategorie::Prozess || e.kategorie == Kategorie::Netzwerk)
            m_ereignisseGesamt -= std::erase_if(m_ereignisse, [&](const Ereignis& alt) {
                return alt.kategorie == e.kategorie && alt.pfad == e.pfad;
            });
        m_ereignisse.push_front(std::move(e));
    }
    while (m_ereignisse.size() > kMaxEreignisse) m_ereignisse.pop_back();

    // Liste bleibt beim Lesen stehen: Scrollposition um die neuen Karten verschieben
    if (m_scroll[0] > 0) m_scroll[0] += static_cast<float>(neu.size()) * (S(122) + S(10));

    if (neueAlarme > 0 && m_whitelist.HoleEinstellungen().benachrichtigungen) {
        // Den neuesten Alarm suchen (liegt vorne in der Liste)
        const Ereignis* erster = nullptr;
        for (const auto& e : m_ereignisse)
            if (e.schwere == Schwere::Alarm) { erster = &e; break; }
        if (erster) {
            std::wstring titel = neueAlarme == 1 ? std::wstring(L"Alarm! ") + KategorieText(erster->kategorie)
                                                 : std::to_wstring(neueAlarme) + L" neue Alarme";
            std::wstring text = erster->titel;
            if (!erster->pfad.empty()) text += L"\n" + erster->pfad;
            Benachrichtigen(titel, text, true);
        }
    }
    ZustandAktualisieren();
    VerlaufSpeichern();
    InvalidateRect(m_hwnd, nullptr, FALSE);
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
    if (!WatchdogEngine::AutostartSetzen(ort, name, !aktiv, fehler))
        MessageBoxW(m_hwnd, fehler.c_str(), L"Autostart", MB_ICONERROR);
    if (m_tab == 2) AutostartListeLaden();
}

void MainWindow::VerlaufLaden() {
    auto w = json::DateiLesen(DatenOrdner() + L"\\verlauf.json");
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
        e.kategorie = static_cast<Kategorie>(zahl(L"kategorie", 0, 3, 0));
        e.schwere = static_cast<Schwere>(zahl(L"schwere", 0, 2, 0));
        e.titel = text(L"titel");
        e.detail = text(L"detail");
        e.pfad = text(L"pfad");
        e.signatur.status = static_cast<SignaturStatus>(zahl(L"signatur", 0, 3, 0));
        e.signatur.herausgeber = text(L"herausgeber");
        e.autostartOrt = zahl(L"autostartOrt", 0, 4, -1);
        e.autostartName = text(L"autostartName");
        e.eltern = text(L"eltern");
        e.vertraut = !e.pfad.empty() && m_whitelist.IstVertraut(e.pfad);
        m_ereignisse.push_back(std::move(e)); // PID bleibt 0: alte Prozesse nie beenden
    }
    m_ereignisseGesamt = m_ereignisse.size();
}

void MainWindow::VerlaufSpeichern() const {
    json::Wert liste = json::Wert::Liste();
    for (const auto& e : m_ereignisse) {
        json::Wert o = json::Wert::Objekt();
        o.Setzen(L"zeit", json::Wert::Text(ZeitText(e.zeit, true)));
        o.Setzen(L"kategorie", json::Wert::Zahl(static_cast<int>(e.kategorie)));
        o.Setzen(L"schwere", json::Wert::Zahl(static_cast<int>(e.schwere)));
        o.Setzen(L"titel", json::Wert::Text(e.titel));
        o.Setzen(L"detail", json::Wert::Text(e.detail));
        o.Setzen(L"pfad", json::Wert::Text(e.pfad));
        o.Setzen(L"eltern", json::Wert::Text(e.eltern));
        o.Setzen(L"signatur", json::Wert::Zahl(static_cast<int>(e.signatur.status)));
        o.Setzen(L"herausgeber", json::Wert::Text(e.signatur.herausgeber));
        o.Setzen(L"autostartOrt", json::Wert::Zahl(e.autostartOrt));
        o.Setzen(L"autostartName", json::Wert::Text(e.autostartName));
        liste.Anhaengen(std::move(o));
    }
    if (!json::DateiSchreiben(DatenOrdner() + L"\\verlauf.json", liste))
        log::Fehler(L"verlauf.json konnte nicht gespeichert werden.");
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
    int i = static_cast<int>(m_zustand);
    SendMessageW(m_hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(m_trayIcons[i]));
    SendMessageW(m_hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(m_grosseIcons[i]));
    TrayAktualisieren();
}

void MainWindow::Zeigen(int tab) {
    if (tab >= 0) {
        m_tab = tab;
        if (m_tab == 1) m_netz = m_engine.NetzwerkSchnappschuss();
        if (m_tab == 2) AutostartListeLaden();
    }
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
    m_nid.hIcon = m_trayIcons[static_cast<int>(m_zustand)];
    std::wstring tip = std::wstring(L"Duncan's Watchdog\n") + ZustandsText(m_zustand);
    wcsncpy_s(m_nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &m_nid);
}

void MainWindow::TrayMenue() {
    HMENU menue = CreatePopupMenu();
    AppendMenuW(menue, MF_STRING, kMenueOeffnen, L"Wachhund öffnen");
    AppendMenuW(menue, MF_STRING, kMenuePause, m_engine.IstPausiert() ? L"Überwachung fortsetzen" : L"Überwachung pausieren");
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

void MainWindow::Benachrichtigen(const std::wstring& titel, const std::wstring& text, bool alarm) {
    if (!m_nid.hWnd) return;
    if (!m_whitelist.HoleEinstellungen().benachrichtigungen) return;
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
