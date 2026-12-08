// main.cpp – Einstiegspunkt von Duncan's Watchdog
//
// Aufruf:  DuncansWatchdog.exe          Fenster öffnen
//          DuncansWatchdog.exe --tray   unauffällig im System-Tray starten (für den Autostart)
#include "Common.h"
#include "Log.h"
#include "MainWindow.h"
#include "Updater.h"
#include "WatchdogEngine.h"
#include "WhitelistManager.h"

#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>

int WINAPI wWinMain(HINSTANCE instanz, HINSTANCE, PWSTR befehlszeile, int) {
    // Helfer-Modus (mit Administratorrechten): --autostart <Ort 1|2|4> <0|1> "Name"
    if (befehlszeile && wcsncmp(befehlszeile, L"--autostart ", 12) == 0) {
        int anzahl = 0;
        wchar_t** teile = CommandLineToArgvW(befehlszeile, &anzahl);
        int code = 1;
        if (teile && anzahl == 4) {
            const int ort = _wtoi(teile[1]);
            std::wstring fehler;
            if ((ort == 1 || ort == 2 || ort == 4) &&
                wd::WatchdogEngine::AutostartSetzen(ort, teile[3], _wtoi(teile[2]) == 1, fehler, false))
                code = 0;
        }
        LocalFree(teile);
        return code;
    }
    const bool imTray = befehlszeile && wcsstr(befehlszeile, L"--tray") != nullptr;

    // Nur eine Instanz: eine zweite holt das vorhandene Fenster nach vorne
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\DuncansWatchdog-Einzelinstanz");
    bool laeuftSchon = GetLastError() == ERROR_ALREADY_EXISTS;
    // Direkt nach der Installation auf das Ende der alten Instanz warten
    if (laeuftSchon && befehlszeile && wcsstr(befehlszeile, L"--nach-installation")) {
        const DWORD r = WaitForSingleObject(mutex, 15000);
        laeuftSchon = r != WAIT_OBJECT_0 && r != WAIT_ABANDONED;
    }
    if (laeuftSchon) {
        if (!imTray)
            if (HWND vorhanden = FindWindowW(wd::kFensterKlasse, nullptr)) {
                DWORD pid = 0;
                GetWindowThreadProcessId(vorhanden, &pid);
                AllowSetForegroundWindow(pid);
                PostMessageW(vorhanden, wd::WM_APP_ZEIGEN, 0, 0);
            }
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    wd::AlteVersionAufraeumen(); // Rest eines früheren Updates

    // Eigene Prozess-Priorität senken: der Wachhund soll nie spürbar bremsen
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    Gdiplus::GdiplusStartupInput gdiEingabe;
    ULONG_PTR gdiToken = 0;
    Gdiplus::GdiplusStartup(&gdiToken, &gdiEingabe, nullptr);

    // Eigene App-ID vor der Fenstererstellung: sonst zeigt die Taskleiste das feste Icon der Startmenü-Verknüpfung.
    // Der Anzeigename sorgt dafür, dass Benachrichtigungen nicht die technische ID zeigen.
    const wchar_t anzeige[] = L"Duncan's Watchdog";
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Classes\\AppUserModelId\\Duncan.Watchdog", L"DisplayName", REG_SZ, anzeige,
                    sizeof(anzeige));
    SetCurrentProcessExplicitAppUserModelID(L"Duncan.Watchdog");

    int rueckgabe = 0;
    {
        wd::WhitelistManager whitelist;
        whitelist.Laden();
        wd::WatchdogEngine engine(whitelist);
        wd::MainWindow fenster(instanz, whitelist, engine);

        if (!fenster.Erstellen(imTray)) {
            wd::log::Fehler(L"Hauptfenster konnte nicht erstellt werden.");
            rueckgabe = 1;
        } else {
            engine.Starten(fenster.Hwnd());
            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            rueckgabe = static_cast<int>(msg.wParam);
        }
        engine.Stoppen();
    } // Fenster (GDI+-Schriften) vor GdiplusShutdown freigeben

    Gdiplus::GdiplusShutdown(gdiToken);
    CoUninitialize();
    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return rueckgabe;
}
