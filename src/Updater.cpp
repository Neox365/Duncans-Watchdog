// Updater.cpp – WinHTTP, nur HTTPS, nur die Releases des eigenen Repositorys
#include "Updater.h"
#include "Common.h"
#include "Hash.h"
#include "Json.h"
#include "Log.h"

#include <winhttp.h>

#include <vector>

namespace wd {

namespace {

constexpr wchar_t kApi[] = L"https://api.github.com/repos/Neox365/Duncans-Watchdog/releases/latest";
constexpr wchar_t kDownloadPraefix[] = L"https://github.com/Neox365/Duncans-Watchdog/releases/download/";
constexpr size_t kMaxGroesse = 50 * 1024 * 1024;

// HTTP-Status oder 0, wenn keine Verbindung zustande kam
DWORD Holen(const std::wstring& url, std::string& daten) {
    URL_COMPONENTS teile{};
    teile.dwStructSize = sizeof(teile);
    wchar_t host[256] = {}, pfad[2048] = {};
    teile.lpszHostName = host;
    teile.dwHostNameLength = static_cast<DWORD>(std::size(host));
    teile.lpszUrlPath = pfad;
    teile.dwUrlPathLength = static_cast<DWORD>(std::size(pfad));
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &teile) || teile.nScheme != INTERNET_SCHEME_HTTPS) return 0;

    DWORD status = 0;
    HINTERNET sitzung = WinHttpOpen(L"DuncansWatchdog", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!sitzung) return 0;
    WinHttpSetTimeouts(sitzung, 8000, 8000, 15000, 15000);
    HINTERNET verbindung = WinHttpConnect(sitzung, host, teile.nPort, 0);
    HINTERNET anfrage = verbindung ? WinHttpOpenRequest(verbindung, L"GET", pfad, nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr;
    if (anfrage && WinHttpSendRequest(anfrage, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(anfrage, nullptr)) {
        DWORD n = sizeof(status);
        WinHttpQueryHeaders(anfrage, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &n, nullptr);
        std::vector<char> puffer(1 << 16);
        for (;;) {
            DWORD gelesen = 0;
            if (!WinHttpReadData(anfrage, puffer.data(), static_cast<DWORD>(puffer.size()), &gelesen)) { status = 0; break; }
            if (!gelesen) break;
            daten.append(puffer.data(), gelesen);
            if (daten.size() > kMaxGroesse) { status = 0; break; }
        }
    }
    if (anfrage) WinHttpCloseHandle(anfrage);
    if (verbindung) WinHttpCloseHandle(verbindung);
    WinHttpCloseHandle(sitzung);
    return status;
}

// Dateiversion aus den Versionsdaten, ohne die Datei auszuführen
std::wstring DateiVersion(const std::wstring& pfad) {
    DWORD egal = 0;
    const DWORD n = GetFileVersionInfoSizeW(pfad.c_str(), &egal);
    if (!n) return {};
    std::vector<BYTE> d(n);
    VS_FIXEDFILEINFO* f = nullptr;
    UINT laenge = 0;
    if (!GetFileVersionInfoW(pfad.c_str(), 0, n, d.data()) || !VerQueryValueW(d.data(), L"\\", reinterpret_cast<void**>(&f), &laenge) || !f)
        return {};
    return std::to_wstring(HIWORD(f->dwFileVersionMS)) + L"." + std::to_wstring(LOWORD(f->dwFileVersionMS)) + L"." +
           std::to_wstring(HIWORD(f->dwFileVersionLS));
}

} // namespace

bool VersionNeuer(const std::wstring& neu, const std::wstring& alt) {
    unsigned a[3] = {}, b[3] = {};
    if (swscanf_s(neu.c_str(), L"%u.%u.%u", &a[0], &a[1], &a[2]) != 3) return false;
    swscanf_s(alt.c_str(), L"%u.%u.%u", &b[0], &b[1], &b[2]);
    for (int i = 0; i < 3; ++i)
        if (a[i] != b[i]) return a[i] > b[i];
    return false;
}

UpdateInfo UpdateSuchen() {
    UpdateInfo info;
    std::string daten;
    const DWORD status = Holen(kApi, daten);
    if (status == 0) {
        info.meldung = L"Keine Verbindung zu GitHub. Bist du online?";
        return info;
    }
    if (status == 404) {
        info.meldung = L"Noch keine Fährte: Es gibt kein öffentliches Release (oder das Repository ist privat).";
        return info;
    }
    if (status != 200) {
        info.meldung = L"GitHub antwortet gerade nicht (Status " + std::to_wstring(status) + L"). Später noch einmal versuchen.";
        return info;
    }
    auto w = json::Parsen(daten);
    const json::Wert* tag = w && w->IstObjekt() ? w->Finde(L"tag_name") : nullptr;
    if (!tag) {
        info.meldung = L"Die Antwort von GitHub war unverständlich.";
        return info;
    }
    info.erfolgreich = true;
    info.version = tag->AlsText();
    if (!info.version.empty() && (info.version[0] == L'v' || info.version[0] == L'V')) info.version.erase(0, 1);
    if (!VersionNeuer(info.version, WATCHDOG_VERSION)) {
        info.meldung = L"Alles aktuell – du hast Version " WATCHDOG_VERSION L".";
        return info;
    }
    if (const json::Wert* anhaenge = w->Finde(L"assets"); anhaenge && anhaenge->IstListe())
        for (const auto& a : anhaenge->Elemente()) {
            auto text = [&](const wchar_t* k) { const json::Wert* v = a.Finde(k); return v ? v->AlsText() : std::wstring(); };
            if (text(L"name") != L"DuncansWatchdog.exe") continue;
            info.url = text(L"browser_download_url");
            const std::wstring digest = text(L"digest"); // "sha256:…"
            if (BeginntMit(digest, L"sha256:")) info.sha256 = Klein(digest.substr(7));
        }
    if (!BeginntMit(info.url, kDownloadPraefix) || info.sha256.size() != 64) {
        info.meldung = L"Version " + info.version + L" ist da, aber dem Release fehlt eine prüfbare DuncansWatchdog.exe.";
        return info;
    }
    info.neuer = true;
    info.meldung = L"Neue Version " + info.version + L" gefunden.";
    return info;
}

bool ExeAustauschen(const std::wstring& ziel, const std::wstring& neu, std::wstring& fehler) {
    const std::wstring alt = ziel + L".alt";
    DeleteFileW(alt.c_str());
    // Eine laufende .exe darf unter Windows umbenannt werden
    if (!MoveFileExW(ziel.c_str(), alt.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        fehler = L"Die alte Version konnte nicht beiseitegelegt werden (fehlen Schreibrechte?).";
        return false;
    }
    if (!MoveFileExW(neu.c_str(), ziel.c_str(), 0)) {
        MoveFileExW(alt.c_str(), ziel.c_str(), 0);
        fehler = L"Die neue Version konnte nicht eingesetzt werden.";
        return false;
    }
    return true;
}

bool UpdateInstallieren(const UpdateInfo& info, std::wstring& fehler) {
    if (!info.neuer || !BeginntMit(info.url, kDownloadPraefix)) return false;
    std::string daten;
    if (Holen(info.url, daten) != 200 || daten.size() < 1024 || daten.compare(0, 2, "MZ") != 0) {
        fehler = L"Der Download ist fehlgeschlagen oder unvollständig.";
        return false;
    }
    const std::wstring ziel = EigenerExePfad(), neu = ziel + L".neu";
    HANDLE h = CreateFileW(neu.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD n = 0;
    const bool ok = h != INVALID_HANDLE_VALUE && WriteFile(h, daten.data(), static_cast<DWORD>(daten.size()), &n, nullptr) && n == daten.size();
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (!ok) {
        fehler = L"Die neue Datei konnte nicht gespeichert werden.";
    } else if (Sha256(neu) != info.sha256) {
        fehler = L"Die Prüfsumme stimmt nicht – das Update wurde verworfen.";
    } else if (!VersionNeuer(DateiVersion(neu), WATCHDOG_VERSION)) {
        fehler = L"Die heruntergeladene Datei ist nicht neuer als diese – verworfen.";
    } else if (ExeAustauschen(ziel, neu, fehler)) {
        log::Warnung(L"Update eingesetzt: Version " + info.version);
        return true;
    }
    DeleteFileW(neu.c_str());
    return false;
}

void AlteVersionAufraeumen() {
    DeleteFileW((EigenerExePfad() + L".alt").c_str());
}

} // namespace wd
