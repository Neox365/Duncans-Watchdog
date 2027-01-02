// MainWindowIntern.h – gemeinsame Hilfen der MainWindow-Dateien (nicht außerhalb verwenden)
#pragma once

#include "MainWindow.h"
#include "Befehle.h"
#include "Common.h"
#include "Geraete.h"
#include "Hash.h"
#include "Installer.h"
#include "Json.h"
#include "Log.h"
#include "WhitelistManager.h"
#include "Wachposten.h"
#include "Quarantaene.h"

#include <windowsx.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <cmath>

namespace wd::intern {

using namespace Gdiplus;

inline constexpr UINT_PTR kTimerSekunde = 1;
inline constexpr UINT_PTR kTimerHund = 2;
inline constexpr UINT_PTR kTimerIcon = 3;
inline constexpr UINT_PTR kTimerBiss = 4;
inline constexpr UINT_PTR kTimerGassi = 5;
inline constexpr UINT_PTR kTimerSchnueffeln = 6;
inline constexpr UINT_PTR kTimerAblage = 7;
inline constexpr UINT kMenueOeffnen = 1001;
inline constexpr UINT kMenuePause   = 1002;
inline constexpr UINT kMenueBeenden = 1003;
inline constexpr UINT kMenuePause15 = 1004;
inline constexpr UINT kMenuePause60 = 1005;
inline constexpr UINT kMenuePauseMorgen = 1006;
inline constexpr UINT WM_APP_TAB    = WM_APP + 5; // wParam = Tab-Index (für Tests/Automatisierung)
inline constexpr size_t kMaxEreignisse = 500;
inline constexpr int kRundgangSeiten = 4;

enum KnopfStil { Primaer = 0, Sekundaer = 1, Gefahr = 2, Erfolg = 3 };

inline const wchar_t* const kTabNamen[7] = {L"Alarm-Log", L"Netzwerk", L"Autostart", L"Einstellungen", L"Starts", L"Hilfe", L"Status"};
inline constexpr int kTabFolge[7] = {6, 0, 4, 1, 2, 3, 5}; // Reihenfolge in der Kopfzeile

inline GraphicsPath* RundPfad(GraphicsPath& p, const RectF& r, float radius) {
    float d = std::min(radius * 2, std::min(r.Width, r.Height));
    if (d <= 0.5f) { p.AddRectangle(r); return &p; }
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    p.CloseFigure();
    return &p;
}

inline void RundFuellen(Graphics& g, const RectF& r, float radius, const Color& c) {
    GraphicsPath p;
    SolidBrush b(c);
    g.FillPath(&b, RundPfad(p, r, radius));
}

inline void RundRahmen(Graphics& g, const RectF& r, float radius, const Color& c, float dicke) {
    GraphicsPath p;
    Pen stift(c, dicke);
    g.DrawPath(&stift, RundPfad(p, r, radius));
}

inline uint32_t SchwereFarbe(const Ereignis& e) {
    if (e.vertraut) return farbe::Sicher;
    switch (e.schwere) {
    case Schwere::Alarm:   return farbe::Alarm;
    case Schwere::Warnung: return farbe::Warnung;
    default:               return farbe::Akzent;
    }
}

inline uint32_t KategorieFarbe(Kategorie k) {
    switch (k) {
    case Kategorie::Autostart: return farbe::Alarm;
    case Kategorie::Prozess:   return farbe::Warnung;
    case Kategorie::Netzwerk:  return farbe::Akzent;
    case Kategorie::Geraet:    return farbe::Alarm;
    default:                   return farbe::Schlafend;
    }
}

inline uint32_t SignaturFarbe(const SignaturInfo& s) {
    switch (s.status) {
    case SignaturStatus::Signiert:   return farbe::Sicher;
    case SignaturStatus::Unsigniert: return farbe::Alarm;
    case SignaturStatus::Ungueltig:  return farbe::Warnung;
    default:                         return farbe::Schlafend;
    }
}

inline std::wstring SignaturAbzeichen(const SignaturInfo& s) {
    if (s.status == SignaturStatus::Signiert && !s.herausgeber.empty()) {
        std::wstring h = s.herausgeber;
        if (h.size() > 34) h = h.substr(0, 33) + L"…";
        return L"Signiert: " + h;
    }
    return SignaturText(s);
}

// Ordner im Explorer öffnen und Datei markieren
inline void ImExplorerZeigen(const std::wstring& pfad) {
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
inline std::wstring DialogAuswahl(HWND besitzer, bool ordner, bool beliebig = false) {
    std::wstring ergebnis;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return {};
    DWORD optionen = 0;
    dlg->GetOptions(&optionen);
    if (ordner) {
        dlg->SetOptions(optionen | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        dlg->SetTitle(L"Vertrauenswürdigen Ordner wählen");
    } else if (beliebig) {
        dlg->SetOptions(optionen | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_NODEREFERENCELINKS);
        dlg->SetTitle(L"Welche Datei soll er beschnuppern?");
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
inline bool OrdnerZuBreit(const std::wstring& ordner) {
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

// Vertraute Ordner, in die jedes Programm ohne Adminrechte etwas ablegen kann
inline bool OrdnerRiskant(const std::wstring& ordner) {
    if (OrdnerZuBreit(ordner)) return true;
    wchar_t roaming[MAX_PATH] = {};
    ExpandEnvironmentStringsW(L"%APPDATA%\\", roaming, MAX_PATH);
    return BeginntMit(Klein(ordner) + L"\\", Klein(roaming));
}

// Sicher nicht mehr vorhanden? Wechsel- und Netzlaufwerke zählen nicht, die sind vielleicht nur abgesteckt.
inline bool EintragTot(const std::wstring& pfad) {
    if (pfad.size() < 3 || pfad[1] != L':') return false;
    if (GetDriveTypeW((pfad.substr(0, 2) + L"\\").c_str()) != DRIVE_FIXED) return false;
    if (GetFileAttributesW(pfad.c_str()) != INVALID_FILE_ATTRIBUTES) return false;
    const DWORD fehler = GetLastError();
    return fehler == ERROR_FILE_NOT_FOUND || fehler == ERROR_PATH_NOT_FOUND;
}

inline std::wstring Zeitstempel(const SYSTEMTIME& t) {
    SYSTEMTIME heute;
    GetLocalTime(&heute);
    if (t.wDay == heute.wDay && t.wMonth == heute.wMonth && t.wYear == heute.wYear) return ZeitText(t, false);
    wchar_t b[32];
    swprintf_s(b, L"%02u.%02u. %02u:%02u", t.wDay, t.wMonth, t.wHour, t.wMinute);
    return b;
}

} // namespace wd::intern
