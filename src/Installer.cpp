// Installer.cpp – Installation pro Benutzer, ohne Fremdwerkzeuge
#include "Installer.h"
#include "Common.h"
#include "Log.h"

#include <shlobj.h>
#include <shobjidl.h>

namespace wd {

namespace {

std::wstring Bekannt(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) r = p;
    CoTaskMemFree(p);
    return r;
}

void VerknuepfungAnlegen(const std::wstring& ziel) {
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) return;
    link->SetPath(ziel.c_str());
    link->SetWorkingDirectory(OrdnerVon(ziel).c_str());
    link->SetDescription(L"Duncan's Watchdog");
    IPersistFile* datei = nullptr;
    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&datei)))) {
        datei->Save((Bekannt(FOLDERID_Programs) + L"\\Duncan's Watchdog.lnk").c_str(), TRUE);
        datei->Release();
    }
    link->Release();
}

} // namespace

std::wstring InstallationsPfad() {
    return Bekannt(FOLDERID_LocalAppData) + L"\\Programs\\DuncansWatchdog\\DuncansWatchdog.exe";
}

bool IstInstalliert() {
    return Klein(EigenerExePfad()) == Klein(InstallationsPfad());
}

bool Installieren(bool autostartUmstellen, std::wstring& fehler) {
    const std::wstring ziel = InstallationsPfad();
    const std::wstring ordner = OrdnerVon(ziel);
    CreateDirectoryW(OrdnerVon(ordner).c_str(), nullptr);
    CreateDirectoryW(ordner.c_str(), nullptr);
    if (!CopyFileW(EigenerExePfad().c_str(), ziel.c_str(), FALSE)) {
        fehler = L"Das Programm konnte nicht kopiert werden (Fehler " + std::to_wstring(GetLastError()) + L").";
        return false;
    }
    // Daten nur übernehmen, wenn am Ziel noch keine liegen
    const std::wstring daten = ordner + L"\\data";
    if (CreateDirectoryW(daten.c_str(), nullptr)) {
        WIN32_FIND_DATAW fd;
        HANDLE f = FindFirstFileW((DatenOrdner() + L"\\*").c_str(), &fd);
        if (f != INVALID_HANDLE_VALUE) {
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                    CopyFileW((DatenOrdner() + L"\\" + fd.cFileName).c_str(), (daten + L"\\" + fd.cFileName).c_str(), TRUE);
            } while (FindNextFileW(f, &fd));
            FindClose(f);
        }
    }
    VerknuepfungAnlegen(ziel);
    if (autostartUmstellen) {
        const std::wstring befehl = L"\"" + ziel + L"\" --tray";
        RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", kAutostartName, REG_SZ,
                        befehl.c_str(), static_cast<DWORD>((befehl.size() + 1) * sizeof(wchar_t)));
    }
    log::Info(L"Installiert nach " + ziel);
    return true;
}

} // namespace wd
