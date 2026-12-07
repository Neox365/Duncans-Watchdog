// main.cpp – Einstiegspunkt von Duncan's Watchdog
//
// Aufruf:  DuncansWatchdog.exe          Fenster öffnen
//          DuncansWatchdog.exe --tray   unauffällig im System-Tray starten (für den Autostart)
#include "Common.h"
#include "Log.h"
#include "MainWindow.h"
#include "WatchdogEngine.h"
#include "WhitelistManager.h"

#include <objbase.h>

int WINAPI wWinMain(HINSTANCE instanz, HINSTANCE, PWSTR befehlszeile, int) {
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

    // Eigene Prozess-Priorität senken: der Wachhund soll nie spürbar bremsen
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    Gdiplus::GdiplusStartupInput gdiEingabe;
    ULONG_PTR gdiToken = 0;
    Gdiplus::GdiplusStartup(&gdiToken, &gdiEingabe, nullptr);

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
