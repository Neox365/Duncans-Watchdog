// WatchdogEngine.cpp – Implementierung der drei Hintergrund-Sensoren
#include "WatchdogEngine.h"
#include "Common.h"
#include "Geraete.h"
#include "Json.h"
#include "Prozessliste.h"
#include "Hash.h"
#include "Log.h"
#include "Verstecke.h"
#include "Befehle.h"
#include "Wachposten.h"
#include "Schnueffler.h"
#include "WhitelistManager.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <tlhelp32.h>
#include <wintrust.h>
#include <softpub.h>
#include <mscat.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <ctime>
#include <iterator>
#include <map>
#include <set>

namespace wd {

// ===========================================================================
// Texte
// ===========================================================================
const wchar_t* KategorieText(Kategorie k) {
    switch (k) {
    case Kategorie::Autostart: return L"Autostart";
    case Kategorie::Prozess:   return L"Unbekannter Prozess";
    case Kategorie::Netzwerk:  return L"Netzwerk";
    case Kategorie::Geraet:    return L"Mikrofon/Kamera";
    default:                   return L"System";
    }
}

const wchar_t* SignaturText(const SignaturInfo& s) {
    switch (s.status) {
    case SignaturStatus::Signiert:   return L"Signiert";
    case SignaturStatus::Unsigniert: return L"Keine Signatur";
    case SignaturStatus::Ungueltig:  return L"Signatur ungültig";
    default:                         return L"Signatur unbekannt";
    }
}

// ===========================================================================
// Signaturprüfung (WinVerifyTrust) – komplett lokal, ohne Online-Sperrlistenabruf
// ===========================================================================
namespace {

std::wstring HerausgeberAuslesen(HANDLE zustand) {
    CRYPT_PROVIDER_DATA* daten = WTHelperProvDataFromStateData(zustand);
    if (!daten) return {};
    CRYPT_PROVIDER_SGNR* signer = WTHelperGetProvSignerFromChain(daten, 0, FALSE, 0);
    if (!signer) return {};
    CRYPT_PROVIDER_CERT* zert = WTHelperGetProvCertFromChain(signer, 0);
    if (!zert || !zert->pCert) return {};
    wchar_t name[256] = {};
    CertGetNameStringW(zert->pCert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, name, 256);
    return name;
}

// Führt WinVerifyTrust aus und schließt den Zustand wieder. Liefert den Rückgabewert.
LONG Vertrauenspruefung(WINTRUST_DATA& wtd, std::wstring* herausgeber) {
    GUID aktion = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    wtd.cbStruct = sizeof(wtd);
    wtd.dwUIChoice = WTD_UI_NONE;
    wtd.fdwRevocationChecks = WTD_REVOKE_NONE;
    wtd.dwStateAction = WTD_STATEACTION_VERIFY;
    // Keine Netzwerkzugriffe: nur zwischengespeicherte URLs, keine Sperrlistenprüfung
    wtd.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;
    LONG r = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &aktion, &wtd);
    if (r == ERROR_SUCCESS && herausgeber) *herausgeber = HerausgeberAuslesen(wtd.hWVTStateData);
    wtd.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &aktion, &wtd);
    return r;
}

// Prüft, ob die Datei über einen Windows-Katalog (.cat) signiert ist (viele Systemdateien).
bool KatalogSigniert(const std::wstring& pfad, std::wstring& herausgeber) {
    HANDLE datei = CreateFileW(pfad.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (datei == INVALID_HANDLE_VALUE) return false;

    bool ergebnis = false;
    for (const wchar_t* algo : {BCRYPT_SHA256_ALGORITHM, static_cast<const wchar_t*>(nullptr)}) {
        HCATADMIN admin = nullptr;
        if (!CryptCATAdminAcquireContext2(&admin, nullptr, algo, nullptr, 0)) continue;

        DWORD hashLaenge = 0;
        CryptCATAdminCalcHashFromFileHandle2(admin, datei, &hashLaenge, nullptr, 0);
        std::vector<BYTE> hash(hashLaenge);
        if (hashLaenge && CryptCATAdminCalcHashFromFileHandle2(admin, datei, &hashLaenge, hash.data(), 0)) {
            HCATINFO katalog = CryptCATAdminEnumCatalogFromHash(admin, hash.data(), hashLaenge, 0, nullptr);
            if (katalog) {
                CATALOG_INFO info{};
                info.cbStruct = sizeof(info);
                if (CryptCATCatalogInfoFromContext(katalog, &info, 0)) {
                    std::wstring tag;
                    wchar_t hex[3];
                    for (BYTE b : hash) { swprintf_s(hex, L"%02X", b); tag += hex; }

                    WINTRUST_CATALOG_INFO wci{};
                    wci.cbStruct = sizeof(wci);
                    wci.pcwszCatalogFilePath = info.wszCatalogFile;
                    wci.pcwszMemberFilePath = pfad.c_str();
                    wci.pcwszMemberTag = tag.c_str();
                    wci.pbCalculatedFileHash = hash.data();
                    wci.cbCalculatedFileHash = hashLaenge;
                    wci.hMemberFile = datei;
                    wci.hCatAdmin = admin;

                    WINTRUST_DATA wtd{};
                    wtd.dwUnionChoice = WTD_CHOICE_CATALOG;
                    wtd.pCatalog = &wci;
                    ergebnis = Vertrauenspruefung(wtd, &herausgeber) == ERROR_SUCCESS;
                }
                CryptCATAdminReleaseCatalogContext(admin, katalog, 0);
            }
        }
        CryptCATAdminReleaseContext(admin, 0);
        if (ergebnis) break;
        SetFilePointer(datei, 0, nullptr, FILE_BEGIN);
    }
    CloseHandle(datei);
    return ergebnis;
}

// Windows meldet Lesefehler je nach Stelle roh, als HRESULT oder als CRYPT_E_FILE_ERROR
bool NichtLesbar(LONG r) {
    if (r == static_cast<LONG>(CRYPT_E_FILE_ERROR)) return true;
    for (const DWORD f : {ERROR_FILE_NOT_FOUND, ERROR_PATH_NOT_FOUND, ERROR_ACCESS_DENIED, ERROR_SHARING_VIOLATION, ERROR_LOCK_VIOLATION})
        if (r == static_cast<LONG>(f) || r == static_cast<LONG>(HRESULT_FROM_WIN32(f))) return true;
    return false;
}

SignaturInfo SignaturDirektPruefen(const std::wstring& pfad) {
    SignaturInfo info;
    // Lässt sich die Datei nicht lesen (gesperrt, schon gelöscht), ist die Signatur unbekannt – nicht "ungültig".
    // Der offene Griff verhindert außerdem, dass sie während der Prüfung gesperrt oder ausgetauscht wird.
    struct Griff {
        HANDLE h;
        ~Griff() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); }
    } griff{CreateFileW(pfad.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (griff.h == INVALID_HANDLE_VALUE) return info;
    WINTRUST_FILE_INFO dateiInfo{};
    dateiInfo.cbStruct = sizeof(dateiInfo);
    dateiInfo.pcwszFilePath = pfad.c_str();

    WINTRUST_DATA wtd{};
    wtd.dwUnionChoice = WTD_CHOICE_FILE;
    wtd.pFile = &dateiInfo;
    LONG r = Vertrauenspruefung(wtd, &info.herausgeber);

    if (r == ERROR_SUCCESS) {
        info.status = SignaturStatus::Signiert;
    } else if (r == TRUST_E_NOSIGNATURE || r == TRUST_E_SUBJECT_FORM_UNKNOWN || r == TRUST_E_PROVIDER_UNKNOWN) {
        // Keine eingebettete Signatur – vielleicht über einen Windows-Katalog signiert
        info.status = KatalogSigniert(pfad, info.herausgeber) ? SignaturStatus::Signiert : SignaturStatus::Unsigniert;
    } else if (NichtLesbar(r)) {
        info.status = SignaturStatus::Unbekannt;
    } else {
        info.status = SignaturStatus::Ungueltig; // manipuliert, abgelaufen, nicht vertrauenswürdige Stammzertifizierung …
    }
    return info;
}

struct SignaturCacheEintrag {
    FILETIME geaendert{};
    ULONGLONG groesse = 0;
    SignaturInfo info;
};

std::mutex g_sigMutex;
std::unordered_map<std::wstring, SignaturCacheEintrag> g_sigCache;

} // namespace

SignaturInfo WatchdogEngine::SignaturPruefen(const std::wstring& pfad) {
    if (pfad.empty()) return {};
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(pfad.c_str(), GetFileExInfoStandard, &fad)) return {};
    ULONGLONG groesse = (static_cast<ULONGLONG>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
    std::wstring schluessel = Klein(pfad);
    {
        std::lock_guard lock(g_sigMutex);
        auto it = g_sigCache.find(schluessel);
        if (it != g_sigCache.end() && CompareFileTime(&it->second.geaendert, &fad.ftLastWriteTime) == 0 &&
            it->second.groesse == groesse)
            return it->second.info;
    }
    SignaturInfo info = SignaturDirektPruefen(pfad);
    if (info.status != SignaturStatus::Unbekannt) {
        std::lock_guard lock(g_sigMutex);
        if (g_sigCache.size() > 4000) g_sigCache.clear();
        g_sigCache[schluessel] = {fad.ftLastWriteTime, groesse, info};
    }
    return info;
}

// ===========================================================================
// Allgemeine Hilfen
// ===========================================================================
namespace {

// Wandelt "\Device\HarddiskVolume3\Programme\x.exe" in "C:\Programme\x.exe" um
std::wstring NtPfadNachDos(const std::wstring& ntPfad) {
    wchar_t laufwerke[512] = {};
    DWORD n = GetLogicalDriveStringsW(static_cast<DWORD>(std::size(laufwerke)), laufwerke);
    if (n == 0 || n > std::size(laufwerke)) return {};
    for (const wchar_t* lw = laufwerke; *lw; lw += wcslen(lw) + 1) {
        wchar_t geraet[3] = {lw[0], L':', 0};
        wchar_t ziel[MAX_PATH] = {};
        if (!QueryDosDeviceW(geraet, ziel, MAX_PATH)) continue;
        size_t len = wcslen(ziel);
        if (ntPfad.size() > len && _wcsnicmp(ntPfad.c_str(), ziel, len) == 0 && ntPfad[len] == L'\\')
            return std::wstring(geraet) + ntPfad.substr(len);
    }
    return {};
}

// Fallback für Prozesse, die wir nicht öffnen dürfen (z. B. Dienste unter SYSTEM):
// NtQuerySystemInformation(SystemProcessIdInformation) liefert den Bildpfad ohne Prozess-Handle.
std::wstring PfadOhneHandle(DWORD pid) {
    using NtQsiFn = LONG(NTAPI*)(ULONG, PVOID, ULONG, PULONG);
    static const auto ntQsi = reinterpret_cast<NtQsiFn>(
        reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQuerySystemInformation")));
    if (!ntQsi) return {};
    struct UnicodeText { USHORT laenge; USHORT maxLaenge; PWSTR puffer; };
    struct ProzessIdInfo { HANDLE pid; UnicodeText bild; };
    std::vector<wchar_t> puffer(1024);
    ProzessIdInfo info{reinterpret_cast<HANDLE>(static_cast<ULONG_PTR>(pid)),
                       {0, static_cast<USHORT>(puffer.size() * sizeof(wchar_t)), puffer.data()}};
    constexpr ULONG SystemProcessIdInformation = 88;
    if (ntQsi(SystemProcessIdInformation, &info, sizeof(info), nullptr) != 0) return {};
    return NtPfadNachDos(std::wstring(info.bild.puffer, info.bild.laenge / sizeof(wchar_t)));
}

} // namespace

std::wstring WatchdogEngine::ProzessPfad(DWORD pid) {
    std::wstring pfad;
    if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t buf[MAX_PATH * 4];
        DWORD n = static_cast<DWORD>(std::size(buf));
        if (QueryFullProcessImageNameW(h, 0, buf, &n)) pfad.assign(buf, n);
        CloseHandle(h);
    }
    if (pfad.empty() && pid > 4) pfad = PfadOhneHandle(pid);
    return LangerPfad(pfad);
}

bool WatchdogEngine::ProzessBeenden(DWORD pid, const std::wstring& erwarteterPfad, std::wstring& fehler) {
    if (pid == 0 || pid == 4 || pid == GetCurrentProcessId()) {
        fehler = L"Dieser Prozess kann nicht beendet werden.";
        return false;
    }
    // Schutz vor PID-Wiederverwendung: nur beenden, wenn die PID noch dieselbe .exe ist
    std::wstring aktuell = ProzessPfad(pid);
    if (aktuell.empty()) {
        fehler = L"Der Prozess läuft nicht mehr oder ist geschützt.";
        return false;
    }
    if (!erwarteterPfad.empty() && Klein(aktuell) != Klein(erwarteterPfad)) {
        fehler = L"Die Prozess-ID gehört inzwischen zu einem anderen Programm – Abbruch zur Sicherheit.";
        return false;
    }
    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
    if (!h) {
        fehler = L"Zugriff verweigert. Für diesen Prozess sind Administratorrechte nötig.";
        return false;
    }
    BOOL ok = TerminateProcess(h, 1);
    CloseHandle(h);
    if (!ok) {
        fehler = L"Der Prozess konnte nicht beendet werden (Fehler " + std::to_wstring(GetLastError()) + L").";
        return false;
    }
    log::Warnung(L"Prozess beendet durch Nutzer: PID " + std::to_wstring(pid) + L" – " + aktuell);
    return true;
}

// ===========================================================================
// Lebenszyklus
// ===========================================================================
WatchdogEngine::WatchdogEngine(WhitelistManager& whitelist) : m_whitelist(whitelist) {
    m_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    m_netzRefreshEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    m_eigenePid = GetCurrentProcessId();
    m_eigenerPfadKlein = Klein(LangerPfad(EigenerExePfad()));
    wchar_t win[MAX_PATH] = {};
    GetWindowsDirectoryW(win, MAX_PATH);
    m_windowsOrdnerKlein = Klein(win) + L"\\";
    wchar_t pf[MAX_PATH] = {};
    if (ExpandEnvironmentStringsW(L"%ProgramW6432%", pf, MAX_PATH) && pf[0] != L'%')
        m_windowsAppsKlein = Klein(pf) + L"\\windowsapps\\";
    GesehenLaden();
}

WatchdogEngine::~WatchdogEngine() {
    Stoppen();
    if (m_stopEvent) CloseHandle(m_stopEvent);
    if (m_netzRefreshEvent) CloseHandle(m_netzRefreshEvent);
}

void WatchdogEngine::Starten(HWND fenster) {
    m_fenster = fenster;
    ResetEvent(m_stopEvent);
    m_autostartThread = std::jthread([this](std::stop_token st) { AutostartSchleife(st); });
    m_prozessThread   = std::jthread([this](std::stop_token st) { ProzessSchleife(st); });
    m_netzThread      = std::jthread([this](std::stop_token st) { NetzwerkSchleife(st); });
    log::Info(L"Wachhund gestartet (Version " WATCHDOG_VERSION L").");
}

void WatchdogEngine::Stoppen() {
    if (!m_autostartThread.joinable() && !m_prozessThread.joinable() && !m_netzThread.joinable()) return;
    SetEvent(m_stopEvent);
    for (auto* t : {&m_autostartThread, &m_prozessThread, &m_netzThread}) {
        t->request_stop();
        if (t->joinable()) t->join();
    }
    log::Info(L"Wachhund beendet.");
}

void WatchdogEngine::SetzePausiert(bool pausiert) {
    if (m_pausiert.exchange(pausiert) == pausiert) return;
    log::Info(pausiert ? L"Überwachung pausiert." : L"Überwachung fortgesetzt.");
    SetEvent(m_netzRefreshEvent);
}

void WatchdogEngine::SetzeSensor(Sensor s, bool aktiv) {
    if (m_sensorAktiv[static_cast<int>(s)].exchange(aktiv) == aktiv) return;
    static const wchar_t* namen[] = {L"Autostart-Wächter", L"Prozess-Spürhund", L"Netzwerk-Wächter"};
    log::Info(std::wstring(namen[static_cast<int>(s)]) + (aktiv ? L" eingeschaltet." : L" ausgeschaltet."));
    if (s == Sensor::Netzwerk) SetEvent(m_netzRefreshEvent);
}

void WatchdogEngine::Melden(Ereignis e) {
    e.id = m_naechsteId.fetch_add(1);
    GetLocalTime(&e.zeit);

    std::wstring logZeile = std::wstring(L"[") + KategorieText(e.kategorie) + L"] " + e.titel;
    if (!e.pfad.empty()) logZeile += L" | " + e.pfad;
    if (!e.detail.empty()) logZeile += L" | " + e.detail;
    if (e.schwere != Schwere::Info && !e.pfad.empty()) logZeile += std::wstring(L" | ") + SignaturText(e.signatur);
    switch (e.schwere) {
    case Schwere::Alarm:   log::Alarm(logZeile); break;
    case Schwere::Warnung: log::Warnung(logZeile); break;
    default:               log::Info(logZeile); break;
    }

    {
        std::lock_guard lock(m_ereignisMutex);
        if (m_warteschlange.size() < 2000) m_warteschlange.push_back(std::move(e));
    }
    // Nur eine ausstehende Nachricht gleichzeitig, damit die UI nicht geflutet wird
    if (m_fenster && !m_nachrichtAusstehend.exchange(true))
        PostMessageW(m_fenster, WM_APP_ENGINE_EVENTS, 0, 0);
}

std::vector<Ereignis> WatchdogEngine::NeueEreignisseHolen() {
    m_nachrichtAusstehend.store(false);
    std::lock_guard lock(m_ereignisMutex);
    std::vector<Ereignis> r;
    r.swap(m_warteschlange);
    return r;
}

namespace {
// Größe und Änderungszeit: ändert sich die Datei, wird neu gemeldet
std::wstring DateiStand(const std::wstring& pfad) {
    WIN32_FILE_ATTRIBUTE_DATA f{};
    if (!GetFileAttributesExW(pfad.c_str(), GetFileExInfoStandard, &f)) return {};
    return std::to_wstring(f.nFileSizeLow) + L"-" + std::to_wstring(f.ftLastWriteTime.dwHighDateTime) + L"-" +
           std::to_wstring(f.ftLastWriteTime.dwLowDateTime);
}
int Tag() { return static_cast<int>(time(nullptr) / 86400); }
} // namespace

// Was lange nicht mehr auftauchte, wird vergessen – sonst wächst die Liste für immer
void WatchdogEngine::GesehenLaden() {
    constexpr int kTage = 180;
    constexpr size_t kHoechstens = 3000;
    json::Lesestatus status;
    const auto g = json::DateiLesen(DatenOrdner() + L"\\gesehen.json", &status, 25);
    m_gesehenGesperrt = status == json::Lesestatus::Gesperrt;
    if (!g || !g->IstObjekt()) return;
    const int heute = Tag();
    std::vector<std::pair<std::wstring, Gesehen>> liste;
    for (const auto& [k, v] : g->Eintraege()) {
        const std::wstring text = v.AlsText();
        const size_t at = text.rfind(L'@'); // ältere Versionen kannten den Tag noch nicht
        Gesehen e{text.substr(0, at), at == std::wstring::npos ? heute : _wtoi(text.c_str() + at + 1)};
        if (e.tag <= 0 || e.tag > heute) e.tag = heute;
        if (heute - e.tag <= kTage) liste.emplace_back(k, std::move(e));
    }
    if (liste.size() > kHoechstens) {
        std::nth_element(liste.begin(), liste.begin() + kHoechstens, liste.end(),
                         [](const auto& x, const auto& y) { return x.second.tag > y.second.tag; });
        liste.resize(kHoechstens);
    }
    m_gesehen.insert(std::make_move_iterator(liste.begin()), std::make_move_iterator(liste.end()));
}

std::wstring WatchdogEngine::InhaltsSumme(const std::wstring& pfad) {
    WIN32_FILE_ATTRIBUTE_DATA f{};
    if (!GetFileAttributesExW(pfad.c_str(), GetFileExInfoStandard, &f) || f.nFileSizeHigh || f.nFileSizeLow >= (200u << 20)) return {};
    const std::wstring stand = DateiStand(pfad), klein = Klein(pfad);
    if (auto it = m_inhalte.find(klein); it != m_inhalte.end() && it->second.first == stand) return it->second.second;
    if (m_inhalte.size() > 500) m_inhalte.clear();
    const std::wstring sha = Sha256(pfad);
    if (!sha.empty()) m_inhalte[klein] = {stand, sha};
    return sha;
}

bool WatchdogEngine::ErstmalsGemeldet(const std::wstring& schluessel, const std::wstring& pfad, bool merken) {
    std::lock_guard lock(m_gemeldetMutex);
    if (!m_gemeldet.insert(schluessel).second) return false;
    if (!merken) return true;
    const std::wstring stand = DateiStand(pfad);
    const int heute = Tag();
    auto it = m_gesehen.find(schluessel);
    if (it != m_gesehen.end() && it->second.stand == stand) {
        if (heute - it->second.tag > 30) { // ab und zu auffrischen, damit Genutztes nicht vergessen wird
            it->second.tag = heute;
            GesehenSpeichern();
        }
        return false;
    }
    m_gesehen[schluessel] = {stand, heute};
    GesehenSpeichern();
    return true;
}

void WatchdogEngine::GesehenSpeichern() const {
    if (m_gesehenGesperrt) return; // war beim Start nicht lesbar: den alten Stand nicht überschreiben
    json::Wert o = json::Wert::Objekt();
    for (const auto& [k, v] : m_gesehen) o.Setzen(k, json::Wert::Text(v.stand + L"@" + std::to_wstring(v.tag)));
    json::DateiSchreiben(DatenOrdner() + L"\\gesehen.json", o);
}

std::vector<std::wstring> WatchdogEngine::UnbekannteProgramme(std::stop_token stop) const {
    std::set<std::wstring> kandidaten;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) kandidaten.insert(ProzessPfad(pe.th32ProcessID));
        CloseHandle(snap);
    }
    for (const auto& a : AutostartListe())
        if (a.aktiv) kandidaten.insert(a.ziel);

    std::vector<std::wstring> r;
    for (const auto& p : kandidaten) {
        if (stop.stop_requested()) return {};
        const std::wstring klein = Klein(p);
        if (p.empty() || klein == m_eigenerPfadKlein || IstSystemPfad(klein) || m_whitelist.IstVertraut(p)) continue;
        const SignaturStatus s = SignaturPruefen(p).status;
        if (s == SignaturStatus::Unsigniert || s == SignaturStatus::Ungueltig) r.push_back(p);
    }
    return r;
}

void WatchdogEngine::GemeldeteZuruecksetzen() {
    std::lock_guard lock(m_gemeldetMutex);
    m_gemeldet.clear();
    m_gesehen.clear();
    GesehenSpeichern();
}

bool WatchdogEngine::IstSystemPfad(const std::wstring& pfadKlein) const {
    // C:\Windows gilt als System – außer temporären Ordnern und Stellen, an denen jedes Programm etwas ablegen darf.
    // Store-Apps (Program Files\WindowsApps) sind paketsigniert und nur von TrustedInstaller beschreibbar.
    if (BeginntMit(pfadKlein, m_windowsOrdnerKlein)) return !Enthaelt(pfadKlein, L"\\temp\\") && GeschuetzterOrt(pfadKlein);
    return !m_windowsAppsKlein.empty() && BeginntMit(pfadKlein, m_windowsAppsKlein);
}

bool WatchdogEngine::ProzessLaeuft(DWORD pid) const {
    std::shared_lock lock(m_pidMutex);
    return m_lebendePids.count(pid) != 0;
}

namespace {

HKEY FreigabeWurzel(int ort) { return (ort == 0 || ort == 3) ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE; }

std::wstring FreigabeSchluessel(int ort) {
    std::wstring s = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\";
    return s + (ort >= 3 ? L"StartupFolder" : ort == 2 ? L"Run32" : L"Run");
}

} // namespace

bool WatchdogEngine::AutostartIstAktiv(int ort, const std::wstring& name) {
    BYTE daten[32] = {};
    DWORD n = sizeof(daten);
    if (RegGetValueW(FreigabeWurzel(ort), FreigabeSchluessel(ort).c_str(), name.c_str(),
                     RRF_RT_REG_BINARY | RRF_SUBKEY_WOW6464KEY, nullptr, daten, &n) != ERROR_SUCCESS)
        return true; // kein Vermerk = aktiv
    return (daten[0] & 1) == 0;
}

bool WatchdogEngine::AutostartSetzen(int ort, const std::wstring& name, bool aktiv, std::wstring& fehler, bool protokoll) {
    HKEY key = nullptr;
    LSTATUS r = RegCreateKeyExW(FreigabeWurzel(ort), FreigabeSchluessel(ort).c_str(), 0, nullptr, 0,
                                KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &key, nullptr);
    if (r == ERROR_SUCCESS) {
        BYTE daten[12] = {};
        daten[0] = aktiv ? 2 : 3;
        if (!aktiv) GetSystemTimeAsFileTime(reinterpret_cast<FILETIME*>(daten + 4));
        r = RegSetValueExW(key, name.c_str(), 0, REG_BINARY, daten, sizeof(daten));
        RegCloseKey(key);
    }
    if (r != ERROR_SUCCESS) {
        fehler = r == ERROR_ACCESS_DENIED
                     ? L"Zugriff verweigert. Dieser Eintrag gilt für alle Benutzer und braucht Administratorrechte."
                     : L"Der Eintrag konnte nicht geändert werden (Fehler " + std::to_wstring(r) + L").";
        return false;
    }
    if (protokoll) log::Warnung((aktiv ? L"Autostart wieder aktiviert: " : L"Autostart deaktiviert: ") + name);
    return true;
}

// ===========================================================================
// 1) Revier- & Autostart-Wächter
// ===========================================================================
namespace {

using WerteKarte = std::map<std::wstring, std::wstring>; // Name -> Befehl / Ziel

struct RunSchluessel {
    HKEY wurzel;
    const wchar_t* unterschluessel;
    REGSAM ansicht;
    const wchar_t* anzeige;
    HKEY h = nullptr;
    HANDLE ereignis = nullptr;
    WerteKarte werte;
};

struct AutostartOrdner {
    std::wstring pfad;
    const wchar_t* anzeige;
    HANDLE verzeichnis = INVALID_HANDLE_VALUE;
    HANDLE ereignis = nullptr;
    OVERLAPPED ov{};
    alignas(DWORD) BYTE puffer[4096];
    WerteKarte dateien; // Dateiname -> Ziel (.lnk aufgelöst)
};

WerteKarte RunWerteLesen(HKEY h) {
    WerteKarte r;
    for (DWORD i = 0;; ++i) {
        wchar_t name[16384];
        DWORD nameLaenge = static_cast<DWORD>(std::size(name));
        DWORD typ = 0, datenLaenge = 0;
        LSTATUS s = RegEnumValueW(h, i, name, &nameLaenge, nullptr, &typ, nullptr, &datenLaenge);
        if (s == ERROR_NO_MORE_ITEMS) break;
        if (s != ERROR_SUCCESS && s != ERROR_MORE_DATA) break;
        if (typ != REG_SZ && typ != REG_EXPAND_SZ) continue;
        std::wstring daten(datenLaenge / sizeof(wchar_t) + 1, L'\0');
        nameLaenge = static_cast<DWORD>(std::size(name));
        DWORD laenge = static_cast<DWORD>(daten.size() * sizeof(wchar_t));
        if (RegEnumValueW(h, i, name, &nameLaenge, nullptr, &typ, reinterpret_cast<BYTE*>(daten.data()), &laenge) != ERROR_SUCCESS)
            continue;
        daten.resize(wcsnlen(daten.c_str(), daten.size()));
        r[name] = daten;
    }
    return r;
}

std::wstring Umgebung(const std::wstring& s) {
    wchar_t buf[4096];
    DWORD n = ExpandEnvironmentStringsW(s.c_str(), buf, static_cast<DWORD>(std::size(buf)));
    return (n > 0 && n <= std::size(buf)) ? std::wstring(buf) : s;
}

// Löst eine Verknüpfung (.lnk) im Autostart-Ordner auf (COM, nur lesend)
std::wstring VerknuepfungAufloesen(const std::wstring& lnk) {
    std::wstring ziel;
    IShellLinkW* link = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link)))) {
        IPersistFile* datei = nullptr;
        if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&datei)))) {
            if (SUCCEEDED(datei->Load(lnk.c_str(), STGM_READ))) {
                wchar_t buf[MAX_PATH * 2] = {};
                if (SUCCEEDED(link->GetPath(buf, static_cast<int>(std::size(buf)), nullptr, SLGP_RAWPATH)))
                    ziel = Umgebung(buf);
            }
            datei->Release();
        }
        link->Release();
    }
    return ziel;
}

WerteKarte OrdnerLesen(const std::wstring& ordner) {
    WerteKarte r;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileExW((ordner + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (f == INVALID_HANDLE_VALUE) return r;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring name = fd.cFileName;
        if (Klein(name) == L"desktop.ini") continue;
        std::wstring voll = ordner + L"\\" + name;
        std::wstring ziel = Enthaelt(Klein(name), L".lnk") ? VerknuepfungAufloesen(voll) : voll;
        if (ziel.empty()) ziel = voll;
        // Änderungszeit mitführen, damit überschriebene Dateien als "geändert" auffallen
        wchar_t zeit[32];
        swprintf_s(zeit, L"|%08lX%08lX", fd.ftLastWriteTime.dwHighDateTime, fd.ftLastWriteTime.dwLowDateTime);
        r[name] = ziel + zeit;
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    return r;
}

bool OrdnerUeberwachungStarten(AutostartOrdner& o) {
    ResetEvent(o.ereignis);
    o.ov = {};
    o.ov.hEvent = o.ereignis;
    return ReadDirectoryChangesW(o.verzeichnis, o.puffer, sizeof(o.puffer), FALSE,
                                 FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE,
                                 nullptr, &o.ov, nullptr) != FALSE;
}

std::wstring BekannterOrdner(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) r = p;
    CoTaskMemFree(p);
    return r;
}

} // namespace

std::vector<AutostartEintrag> WatchdogEngine::AutostartListe() {
    std::vector<AutostartEintrag> liste;
    auto anhaengen = [&](int ort, const std::wstring& name, const std::wstring& befehl, const std::wstring& ziel) {
        liste.push_back({ort, name, befehl, ziel, SignaturPruefen(ziel), AutostartIstAktiv(ort, name)});
    };
    const struct { HKEY wurzel; REGSAM ansicht; } run[] = {
        {HKEY_CURRENT_USER, 0}, {HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY}, {HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY}};
    for (int i = 0; i < 3; ++i) {
        HKEY h = nullptr;
        if (RegOpenKeyExW(run[i].wurzel, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0,
                          KEY_READ | run[i].ansicht, &h) != ERROR_SUCCESS)
            continue;
        for (const auto& [name, befehl] : RunWerteLesen(h))
            if (!name.empty()) anhaengen(i, name, befehl, ProgrammAusBefehl(befehl));
        RegCloseKey(h);
    }
    const std::wstring ordner[] = {BekannterOrdner(FOLDERID_Startup), BekannterOrdner(FOLDERID_CommonStartup)};
    for (int i = 0; i < 2; ++i) {
        if (ordner[i].empty()) continue;
        for (const auto& [name, wert] : OrdnerLesen(ordner[i])) {
            std::wstring ziel = wert.substr(0, wert.rfind(L'|'));
            anhaengen(3 + i, name, ordner[i] + L"\\" + name, ziel);
        }
    }
    return liste;
}

void WatchdogEngine::AutostartSchleife(std::stop_token st) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); // soll nie ein Spiel oder Programm ausbremsen
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    RunSchluessel schluessel[] = {
        {HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0,
         L"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run", KEY_WOW64_64KEY,
         L"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run"},
        {HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Run", KEY_WOW64_32KEY,
         L"HKLM\\SOFTWARE\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Run"},
    };
    AutostartOrdner ordner[2];
    ordner[0].pfad = BekannterOrdner(FOLDERID_Startup);
    ordner[0].anzeige = L"Benutzer-Autostart-Ordner";
    ordner[1].pfad = BekannterOrdner(FOLDERID_CommonStartup);
    ordner[1].anzeige = L"Gemeinsamer Autostart-Ordner";

    std::vector<HANDLE> warten{m_stopEvent};

    for (auto& k : schluessel) {
        if (RegOpenKeyExW(k.wurzel, k.unterschluessel, 0, KEY_READ | KEY_NOTIFY | k.ansicht, &k.h) != ERROR_SUCCESS) {
            log::Warnung(std::wstring(L"Registry-Schlüssel kann nicht überwacht werden: ") + k.anzeige);
            k.h = nullptr;
            continue;
        }
        k.ereignis = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        k.werte = RunWerteLesen(k.h);
        RegNotifyChangeKeyValue(k.h, FALSE, REG_NOTIFY_CHANGE_LAST_SET | REG_NOTIFY_CHANGE_NAME, k.ereignis, TRUE);
        warten.push_back(k.ereignis);
    }
    for (auto& o : ordner) {
        if (o.pfad.empty()) continue;
        o.verzeichnis = CreateFileW(o.pfad.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (o.verzeichnis == INVALID_HANDLE_VALUE) {
            log::Warnung(L"Autostart-Ordner kann nicht überwacht werden: " + o.pfad);
            continue;
        }
        o.ereignis = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        o.dateien = OrdnerLesen(o.pfad);
        if (!OrdnerUeberwachungStarten(o)) {
            CloseHandle(o.verzeichnis);
            o.verzeichnis = INVALID_HANDLE_VALUE;
            continue;
        }
        warten.push_back(o.ereignis);
    }

    // Letzter bekannter Stand aus data\autostart.json – damit Änderungen auffallen, während der Wachhund aus war
    const std::wstring standPfad = DatenOrdner() + L"\\autostart.json";
    json::Wert stand = json::Wert::Objekt();
    json::Lesestatus standStatus;
    auto w = json::DateiLesen(standPfad, &standStatus);
    // Gesperrt: warten statt mit leerem Stand zu beginnen – sonst blieben Änderungen aus der Zwischenzeit unbemerkt
    for (int i = 0; standStatus == json::Lesestatus::Gesperrt && i < 60; ++i) {
        if (WaitForSingleObject(m_stopEvent, 1000) == WAIT_OBJECT_0) break;
        w = json::DateiLesen(standPfad, &standStatus);
    }
    const bool standSchreibbar = standStatus != json::Lesestatus::Gesperrt;
    if (!standSchreibbar) log::Fehler(L"autostart.json ist dauerhaft gesperrt – Änderungen aus der Zwischenzeit sind nicht erkennbar.");
    if (standStatus == json::Lesestatus::Defekt) {
        json::DefektSichern(standPfad);
        log::Fehler(L"autostart.json ist beschädigt – eine Kopie liegt als autostart.json.defekt daneben.");
    }
    if (w && w->IstObjekt()) stand = std::move(*w);

    auto standSpeichern = [&](int ortNr, const WerteKarte& werte) {
        json::Wert o = json::Wert::Objekt();
        for (const auto& [name, wert] : werte) o.Setzen(name, json::Wert::Text(wert));
        stand.Setzen(std::to_wstring(ortNr), std::move(o));
        if (standSchreibbar && !json::DateiSchreiben(standPfad, stand)) log::Fehler(L"autostart.json konnte nicht gespeichert werden.");
    };

    // Meldet neue/geänderte/entfernte Einträge zwischen zwei Ständen
    auto vergleichen = [this](const WerteKarte& alt, const WerteKarte& neu, const wchar_t* ort, bool istOrdner,
                              int ortNr, bool offline) {
        if (!SensorLaeuft(Sensor::Autostart)) return; // pausiert: Stand still übernehmen
        const std::wstring zusatz = offline ? L"Geändert, während der Wachhund aus war  ·  " : L"";
        for (const auto& [name, wert] : neu) {
            auto it = alt.find(name);
            if (it != alt.end() && it->second == wert) continue;
            bool geaendert = it != alt.end();

            std::wstring ziel = istOrdner ? wert.substr(0, wert.rfind(L'|')) : ProgrammAusBefehl(wert);
            std::wstring zielKlein = Klein(ziel);
            if (!zielKlein.empty() && zielKlein == m_eigenerPfadKlein) continue; // eigener Eintrag
            const bool werkzeug = IstBefehlsWerkzeug(ziel); // da zählt der Befehl, auch wenn die Datei auf der Whitelist steht
            if (!werkzeug && m_whitelist.IstVertraut(ziel)) continue;

            Ereignis e;
            e.kategorie = Kategorie::Autostart;
            e.schwere = Schwere::Alarm;
            e.titel = (geaendert ? L"Autostart-Eintrag geändert: " : L"Neuer Autostart-Eintrag: ") + name;
            e.detail = zusatz + L"Ort: " + ort;
            e.autostartOrt = ortNr;
            e.autostartName = name;
            if (werkzeug && !istOrdner)
                if (const Befehlsbefund b = BefehlBeurteilen(ziel, wert); b.stufe > 0) e.detail += L"  ·  " + b.grund;
            if (!istOrdner) e.detail += L"  ·  Befehl: " + wert;
            e.pfad = ziel;
            e.signatur = SignaturPruefen(ziel);
            if (m_whitelist.HerausgeberVertraut(ziel, e.signatur)) continue;
            // Signierte Programme sind meist Installationen oder Updates. Windows-Werkzeuge wie cmd.exe nie: da zählt der Befehl.
            e.dringend = !e.signatur.IstSigniert() || BeginntMit(zielKlein, m_windowsOrdnerKlein);
            Melden(std::move(e));
        }
        for (const auto& [name, wert] : alt) {
            if (neu.count(name)) continue;
            Ereignis e;
            e.kategorie = Kategorie::Autostart;
            e.schwere = Schwere::Info;
            e.titel = L"Autostart-Eintrag entfernt: " + name;
            e.detail = zusatz + L"Ort: " + ort;
            e.pfad = istOrdner ? wert.substr(0, wert.rfind(L'|')) : ProgrammAusBefehl(wert);
            Melden(std::move(e));
        }
    };

    // Beim Start: Stand von damals mit heute vergleichen
    auto startVergleich = [&](int ortNr, const WerteKarte& jetzt, const std::wstring& ort, bool istOrdner) {
        if (!SensorLaeuft(Sensor::Autostart)) return; // alten Stand behalten
        if (const json::Wert* o = stand.Finde(std::to_wstring(ortNr))) {
            WerteKarte alt;
            for (const auto& [name, wert] : o->Eintraege()) alt[name] = wert.AlsText();
            vergleichen(alt, jetzt, ort.c_str(), istOrdner, ortNr, true);
        }
        standSpeichern(ortNr, jetzt);
    };
    for (int i = 0; i < 3; ++i)
        if (schluessel[i].h) startVergleich(i, schluessel[i].werte, schluessel[i].anzeige, false);
    for (int i = 0; i < 2; ++i)
        if (ordner[i].verzeichnis != INVALID_HANDLE_VALUE)
            startVergleich(3 + i, ordner[i].dateien, std::wstring(ordner[i].anzeige) + L" (" + ordner[i].pfad + L")", true);

    // Weitere Verstecke (RunOnce, geplante Aufgaben, Dienste) werden einmal pro Minute verglichen
    constexpr ULONGLONG kVersteckTakt = 60000;
    auto versteckePruefen = [&](bool offline) {
        if (!SensorLaeuft(Sensor::Autostart)) return;
        const struct { Versteck art; const wchar_t* schluessel; const wchar_t* was; } arten[] = {
            {Versteck::RunOnce, L"runonce", L"RunOnce-Eintrag"},
            {Versteck::Aufgaben, L"aufgaben", L"geplante Aufgabe"},
            {Versteck::Dienste, L"dienste", L"Dienst/Treiber"},
            {Versteck::Netzeinstellungen, L"netzeinstellungen", L"Netzwerk-Einstellung"},
            {Versteck::Erweiterungen, L"erweiterungen", L"Browser-Erweiterung"},
            {Versteck::Geraete, L"geraete", L"Gerät"},
            {Versteck::Konten, L"konten", L"Konto"},
            {Versteck::Zertifikate, L"zertifikate", L"Stammzertifikat"},
            {Versteck::Schutz, L"schutz", L"Windows-Schutz"},
            {Versteck::Fernzugang, L"fernzugang", L"Fernzugang"},
            {Versteck::Programmstarts, L"programmstarts", L"gekaperter Programmstart"},
            {Versteck::Wmi, L"wmi", L"WMI-Autostart"},
        };
        bool speichern = false;
        for (const auto& art : arten) {
            if (m_stopEvent && WaitForSingleObject(m_stopEvent, 0) == WAIT_OBJECT_0) return;
            auto jetzt = VersteckLesen(art.art);
            if (!jetzt) continue;
            const json::Wert* alt = stand.Finde(art.schluessel);
            // Einmal gesehene Geräte nicht vergessen, sonst meldet jedes erneute Anstecken
            if (art.art == Versteck::Geraete && alt)
                for (const auto& [name, wert] : alt->Eintraege()) jetzt->emplace(name, VersteckEintrag{wert.AlsText(), L""});
            size_t geaendert = 0;
            for (const auto& [name, eintrag] : *jetzt) {
                const json::Wert* vorher = alt ? alt->Finde(name) : nullptr;
                if (vorher && vorher->AlsText() == eintrag.wert) continue;
                ++geaendert;
                // Abgeschalteter Schutz wird schon beim ersten Lauf gemeldet
                if (art.art == Versteck::Schutz) {
                    const bool ausnahme = BeginntMit(name, L"Defender-Ausnahme");
                    if (eintrag.wert == L"an" || (ausnahme && !alt)) continue;
                    Ereignis s;
                    s.kategorie = Kategorie::System;
                    s.schwere = alt ? Schwere::Alarm : Schwere::Warnung;
                    s.titel = ausnahme ? L"Neue " + name : L"Schutz abgeschaltet: " + name;
                    s.detail = ausnahme ? L"Defender prüft diese Stelle nicht mehr."
                                        : L"In „Windows-Sicherheit“ wieder einschalten. Bei fremdem Virenscanner kann das normal sein.";
                    Melden(std::move(s));
                    continue;
                }
                if (!alt) continue; // erster Lauf: nur merken
                const bool werkzeug = IstBefehlsWerkzeug(eintrag.ziel); // da zählt der Befehl, nicht das Vertrauen in die Datei
                if ((!werkzeug && m_whitelist.IstVertraut(eintrag.ziel)) || Klein(eintrag.ziel) == m_eigenerPfadKlein) continue;

                Ereignis e;
                e.kategorie = Kategorie::Autostart;
                e.pfad = eintrag.ziel;
                const bool startet = art.art == Versteck::RunOnce || art.art == Versteck::Aufgaben || art.art == Versteck::Dienste ||
                                     art.art == Versteck::Programmstarts || art.art == Versteck::Wmi;
                if (startet && !eintrag.ziel.empty()) e.signatur = SignaturPruefen(eintrag.ziel);
                // Gekaperte Programmstarts und WMI bleiben immer ein Alarm, egal wer das Ziel signiert hat
                if (art.art != Versteck::Programmstarts && art.art != Versteck::Wmi &&
                    m_whitelist.HerausgeberVertraut(eintrag.ziel, e.signatur))
                    continue;
                const bool signiert = e.signatur.IstSigniert();
                // Signierte Änderungen sind meist Updates; Neues ohne Signatur ist ein Alarm
                e.schwere = vorher ? (signiert ? Schwere::Info : Schwere::Alarm)
                                   : (signiert ? Schwere::Warnung : Schwere::Alarm);
                if (art.art == Versteck::Netzeinstellungen) {
                    if (eintrag.wert.empty() || eintrag.wert == L"nein") continue; // Proxy abgeschaltet ist harmlos
                    e.kategorie = Kategorie::Netzwerk;
                    e.schwere = Schwere::Warnung;
                    e.signatur = {};
                }
                e.titel = std::wstring(vorher ? L"Geändert: " : L"Neu: ") + art.was + L" " + name;
                e.detail = (offline ? L"Geändert, während der Wachhund aus war  ·  " : L"") + (L"Befehl: " + eintrag.wert.substr(0, 2000));
                if (werkzeug && startet) {
                    // Die Signatur gehört nur dem Werkzeug: eine Änderung ist hier kein gewöhnliches Update
                    if (e.schwere == Schwere::Info) e.schwere = Schwere::Warnung;
                    const Befehlsbefund b = BefehlBeurteilen(eintrag.ziel, eintrag.wert);
                    if (b.stufe > 0) e.detail = b.grund + L"  ·  " + e.detail;
                    if (b.stufe == 2) e.schwere = Schwere::Alarm;
                    if (art.art == Versteck::RunOnce && IstOneDriveAufraeumen(eintrag.wert)) e.schwere = Schwere::Info;
                }
                if (art.art == Versteck::Erweiterungen) {
                    e.schwere = Schwere::Warnung;
                    e.detail = L"Im Browser unter den Erweiterungen prüfen und bei Bedarf entfernen.";
                } else if (art.art == Versteck::Geraete) {
                    e.kategorie = Kategorie::System;
                    e.schwere = Schwere::Warnung;
                    e.titel = L"Neues Gerät: " + name;
                    e.detail = L"Zum ersten Mal an diesem PC gesehen.";
                }
                else if (art.art == Versteck::Konten) {
                    e.kategorie = Kategorie::System;
                    e.schwere = BeginntMit(name, L"Administrator") ? Schwere::Alarm : Schwere::Warnung;
                    e.titel = std::wstring(vorher ? L"Konto geändert: " : L"Neu auf diesem PC: ") + name;
                    e.detail = L"In den Windows-Einstellungen unter „Konten“ prüfen, ob das von dir stammt.";
                } else if (art.art == Versteck::Zertifikate) {
                    e.kategorie = Kategorie::System;
                    e.schwere = Schwere::Warnung;
                    e.titel = L"Neues Stammzertifikat: " + name;
                    e.detail = L"Damit lässt sich verschlüsselter Verkehr mitlesen. Virenscanner und Firmen-Programme tun das auch.";
                }
                // Beides ist im Alltag sehr selten: auch mit signiertem Ziel (z. B. cmd.exe) ein Alarm
                if (art.art == Versteck::Programmstarts || art.art == Versteck::Wmi) e.schwere = Schwere::Alarm;
                if (art.art == Versteck::Fernzugang) {
                    if (eintrag.wert == L"aus") continue; // Remotedesktop abgeschaltet ist harmlos
                    const bool rdp = name == L"Remotedesktop";
                    e.kategorie = Kategorie::System;
                    e.schwere = rdp ? Schwere::Alarm : Schwere::Warnung;
                    e.titel = rdp ? std::wstring(L"Remotedesktop wurde eingeschaltet")
                                  : std::wstring(vorher ? L"Netzwerkfreigabe geändert: " : L"Neue Netzwerkfreigabe: ") + name.substr(9);
                    e.detail = rdp ? std::wstring(L"Andere können sich jetzt an diesem PC anmelden. Ausschalten unter Einstellungen → System → Remotedesktop.")
                                   : L"Freigegebener Ordner: " + eintrag.wert;
                }
                Melden(std::move(e));
            }
            if (!alt || geaendert || alt->Eintraege().size() != jetzt->size()) {
                json::Wert o = json::Wert::Objekt();
                for (const auto& [name, eintrag] : *jetzt) o.Setzen(name, json::Wert::Text(eintrag.wert));
                stand.Setzen(art.schluessel, std::move(o));
                speichern = true;
            }
        }
        if (speichern && standSchreibbar && !json::DateiSchreiben(standPfad, stand)) log::Fehler(L"autostart.json konnte nicht gespeichert werden.");
    };
    SiegelMelden(m_whitelist.BeimStartGeaendert());
    versteckePruefen(true);
    ULONGLONG naechstePruefung = GetTickCount64() + kVersteckTakt;

    while (!st.stop_requested()) {
        const ULONGLONG jetztMs = GetTickCount64();
        const DWORD warteZeit = naechstePruefung > jetztMs ? static_cast<DWORD>(naechstePruefung - jetztMs) : 0;
        DWORD r = WaitForMultipleObjects(static_cast<DWORD>(warten.size()), warten.data(), FALSE, warteZeit);
        if (r == WAIT_OBJECT_0 || r == WAIT_FAILED || st.stop_requested()) break;
        if (r == WAIT_TIMEOUT) {
            SiegelMelden(m_whitelist.VonAussenGeaendert());
            versteckePruefen(false);
            naechstePruefung = GetTickCount64() + kVersteckTakt;
            continue;
        }
        HANDLE ausgeloest = warten[r - WAIT_OBJECT_0];

        // Kurz entprellen: Installer schreiben oft mehrere Werte direkt hintereinander
        if (WaitForSingleObject(m_stopEvent, 250) == WAIT_OBJECT_0) break;

        for (auto& k : schluessel) {
            if (k.ereignis != ausgeloest) continue;
            WerteKarte neu = RunWerteLesen(k.h);
            const int ortNr = static_cast<int>(&k - schluessel);
            vergleichen(k.werte, neu, k.anzeige, false, ortNr, false);
            if (SensorLaeuft(Sensor::Autostart)) standSpeichern(ortNr, neu);
            k.werte = std::move(neu);
            RegNotifyChangeKeyValue(k.h, FALSE, REG_NOTIFY_CHANGE_LAST_SET | REG_NOTIFY_CHANGE_NAME, k.ereignis, TRUE);
        }
        for (auto& o : ordner) {
            if (o.ereignis != ausgeloest) continue;
            DWORD uebertragen = 0;
            GetOverlappedResult(o.verzeichnis, &o.ov, &uebertragen, FALSE);
            WerteKarte neu = OrdnerLesen(o.pfad);
            std::wstring ort = std::wstring(o.anzeige) + L" (" + o.pfad + L")";
            const int ortNr = 3 + static_cast<int>(&o - ordner);
            vergleichen(o.dateien, neu, ort.c_str(), true, ortNr, false);
            if (SensorLaeuft(Sensor::Autostart)) standSpeichern(ortNr, neu);
            o.dateien = std::move(neu);
            OrdnerUeberwachungStarten(o);
        }
    }

    for (auto& k : schluessel) {
        if (k.h) RegCloseKey(k.h);
        if (k.ereignis) CloseHandle(k.ereignis);
    }
    for (auto& o : ordner) {
        if (o.verzeichnis != INVALID_HANDLE_VALUE) {
            CancelIoEx(o.verzeichnis, &o.ov);
            DWORD egal = 0;
            GetOverlappedResult(o.verzeichnis, &o.ov, &egal, TRUE);
            CloseHandle(o.verzeichnis);
        }
        if (o.ereignis) CloseHandle(o.ereignis);
    }
    CoUninitialize();
}

// ===========================================================================
// 2) Prozess- & Signatur-Spürhund
// ===========================================================================
namespace {


bool ProzesseLesenAlt(ProzessKarte& ziel) { // Ausweichlösung, falls die schnelle Abfrage nicht klappt
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        ziel.emplace(pe.th32ProcessID, std::make_pair(std::wstring(pe.szExeFile), pe.th32ParentProcessID));
    CloseHandle(snap);
    return true;
}

} // namespace

void WatchdogEngine::ProzessSchleife(std::stop_token st) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); // soll nie ein Spiel oder Programm ausbremsen
    std::vector<BYTE> lesePuffer;
    std::unordered_map<DWORD, std::pair<std::wstring, DWORD>> vorher; // PID -> exe-Name, Eltern-PID
    // Vertraute Programme, die sich seit dem letzten Mal verändert haben
    if (SensorLaeuft(Sensor::Prozess))
        for (const auto& p : m_whitelist.Programme()) VeraenderungMelden(p, 0, Kategorie::Prozess);
    bool basisGueltig = false;
    unsigned runde = 0;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    while (!st.stop_requested()) {
        if (WaitForSingleObject(m_stopEvent, 500) == WAIT_OBJECT_0) break;

        ProzessKarte jetzt;
        jetzt.reserve(vorher.size() + 16);
        if (!ProzesseLesen(lesePuffer, jetzt)) {
            jetzt.clear();
            if (!ProzesseLesenAlt(jetzt)) continue;
        }
        for (const auto& [pid, info] : jetzt) m_herkunft.Merken(pid, info.first, info.second);

        {
            std::unique_lock lock(m_pidMutex);
            m_lebendePids.clear();
            for (const auto& [pid, name] : jetzt) m_lebendePids.insert(pid);
        }

        if (!SensorLaeuft(Sensor::Prozess)) {
            basisGueltig = false; // nach dem Fortsetzen wird eine neue Ausgangsbasis genommen
            m_downloadsBekannt = false;
            m_nachpruefen.clear();
            continue;
        }
        if (runde % 4 == 0) { // alle 2 Sekunden
            GeraetePruefen();
            FernzugriffPruefen(jetzt, runde == 0);
            KnochenBewachen();
            DownloadsSchnueffeln();
        }
        ++runde;
        if (basisGueltig) {
            for (const auto& [pid, name] : jetzt) {
                if (vorher.count(pid)) continue;
                ProzessPruefen(pid, name.first, name.second);
                if (st.stop_requested()) break;
            }
        }
        NachpruefenSchritt();
        vorher = std::move(jetzt);
        basisGueltig = true;
    }
    CoUninitialize();
}

void WatchdogEngine::SiegelMelden(const std::wstring& datei) {
    if (datei.empty()) return;
    Ereignis e;
    e.kategorie = Kategorie::System;
    e.schwere = Schwere::Alarm;
    e.titel = L"Whitelist wurde außerhalb des Wachhunds geändert: " + DateiName(datei);
    e.detail = L"Öffne „Einstellungen“ und prüfe, ob alle Einträge von dir stammen.";
    e.pfad = datei;
    Melden(std::move(e));
}

void WatchdogEngine::GeraetePruefen() {
    for (const auto& [art, wort] : {std::pair{L"microphone", L"das Mikrofon"}, std::pair{L"webcam", L"die Kamera"}}) {
        for (const auto& n : GeraetInBenutzung(art)) {
            const std::wstring klein = Klein(n.pfad.empty() ? n.name : n.pfad);
            if (!n.pfad.empty() && (klein == m_eigenerPfadKlein || IstSystemPfad(klein) || m_whitelist.IstVertraut(n.pfad)))
                continue;
            Ereignis e;
            e.kategorie = Kategorie::Geraet;
            e.pfad = n.pfad;
            e.signatur = SignaturPruefen(n.pfad);
            if (m_whitelist.HerausgeberVertraut(n.pfad, e.signatur)) continue;
            // Gerade nicht lesbar: beim nächsten Durchgang noch einmal, nach rund 10 Sekunden als Warnung
            const bool unklar = !n.pfad.empty() && e.signatur.status == SignaturStatus::Unbekannt;
            if (unklar && ++m_geraetUnklar[klein] <= 5) continue;
            // Store-Apps: nur Info. Signiert: Warnung (einmal je Programmstand). Unsigniert: Alarm.
            e.schwere = n.pfad.empty() ? Schwere::Info : e.signatur.IstSigniert() || unklar ? Schwere::Warnung : Schwere::Alarm;
            if (!ErstmalsGemeldet(std::wstring(art) + L"|" + klein, n.pfad, e.schwere != Schwere::Alarm)) continue;
            e.titel = n.name + L" nutzt " + wort;
            e.detail = n.pfad.empty() ? L"Store-App laut Windows-Datenschutzprotokoll."
                       : unklar       ? L"Die Signatur ließ sich nicht prüfen, die Datei ist gesperrt oder fehlt."
                                      : L"Mit „Vertrauen“ meldet sich dieses Programm nicht mehr.";
            Melden(std::move(e));
        }
    }
}

void WatchdogEngine::FernzugriffPruefen(const std::unordered_map<DWORD, std::pair<std::wstring, DWORD>>& prozesse, bool erstmals) {
    std::unordered_set<std::wstring> aktiv;
    for (const auto& [pid, info] : prozesse) {
        const FernzugriffArt* art = Fernzugriff(info.first);
        if (!art || !aktiv.insert(art->name).second || m_fernAktiv.count(art->name)) continue;
        const std::wstring pfad = ProzessPfad(pid);
        if (!pfad.empty() && m_whitelist.IstVertraut(pfad)) continue;
        // Dauerläufer (etwa per Autostart) nur einmal je Programmstand melden, nicht nach jedem Neustart
        if (erstmals && !art->sitzung && !ErstmalsGemeldet(std::wstring(L"fern|") + art->name + L"|" + Klein(pfad), pfad, true)) continue;
        Ereignis e;
        e.kategorie = Kategorie::Prozess;
        // Eine Sitzung oder ein frischer Start ist ernst; was schon beim Wachhund-Start lief, nur ein Hinweis
        e.schwere = art->sitzung || !erstmals ? Schwere::Alarm : Schwere::Warnung;
        e.titel = std::wstring(L"Fernzugriff: ") + art->name + (erstmals ? L" läuft" : L" wurde gestartet");
        e.detail = L"Damit kann jemand deinen PC steuern. Hat dich ein angeblicher Support angerufen: sofort beenden.";
        e.pfad = pfad;
        e.pid = pid;
        e.signatur = SignaturPruefen(pfad);
        Melden(std::move(e));
    }
    m_fernAktiv = std::move(aktiv);

    const bool rdp = GetSystemMetrics(SM_REMOTESESSION) != 0;
    if (rdp && !m_rdpAktiv) {
        Ereignis e;
        e.kategorie = Kategorie::System;
        e.schwere = Schwere::Alarm;
        e.titel = L"Fernzugriff: Remotedesktop-Sitzung aktiv";
        e.detail = L"Diese Windows-Sitzung wird gerade aus der Ferne gesteuert.";
        Melden(std::move(e));
    }
    m_rdpAktiv = rdp;
}

void WatchdogEngine::KnochenBewachen() {
    if (!m_knochen.load()) {
        m_knochenGemeldet = false;
        return;
    }
    const std::wstring was = KnochenPruefen();
    if (was.empty()) {
        m_knochenGemeldet = false;
        return;
    }
    if (m_knochenGemeldet || !m_knochen.load()) return; // inzwischen abgeschaltet?
    m_knochenGemeldet = true;
    Ereignis e;
    e.kategorie = Kategorie::System;
    e.schwere = Schwere::Alarm;
    e.titel = L"Jemand war am Knochen: " + was;
    e.detail = L"Nicht du? Netz trennen, mit Defender prüfen. Ordner: Dokumente\\_Wachhund-Knochen";
    Melden(std::move(e));
}

void WatchdogEngine::DownloadsSchnueffeln() {
    PWSTR p = nullptr;
    std::wstring ordner;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &p))) ordner = p;
    CoTaskMemFree(p);
    if (ordner.empty()) return;

    std::unordered_map<std::wstring, DownloadStand> jetzt;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileExW((ordner + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const std::wstring name = fd.cFileName;
        const std::wstring klein = Klein(name);
        bool unfertig = false; // halbe Downloads der Browser
        for (const wchar_t* e : {L".crdownload", L".part", L".partial", L".tmp", L".download", L".opdownload"})
            if (klein.size() >= wcslen(e) && klein.compare(klein.size() - wcslen(e), std::wstring::npos, e) == 0) unfertig = true;
        if (unfertig) continue;
        DownloadStand stand;
        stand.groesse = (static_cast<ULONGLONG>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        stand.zeit = (static_cast<ULONGLONG>(fd.ftLastWriteTime.dwHighDateTime) << 32) | fd.ftLastWriteTime.dwLowDateTime;
        const auto alt = m_downloads.find(name);
        const bool gleich = alt != m_downloads.end() && alt->second.groesse == stand.groesse && alt->second.zeit == stand.zeit;
        if (!m_downloadsBekannt || (gleich && !alt->second.offen)) {
            jetzt[name] = stand; // schon bekannt
            continue;
        }
        // Neu oder überschrieben: erst beschnuppern, wenn die Datei stillsteht und niemand mehr schreibt
        stand.offen = true;
        stand.ersetzt = alt != m_downloads.end() && (alt->second.ersetzt || !alt->second.offen);
        jetzt[name] = stand;
        if (!gleich || stand.groesse == 0) continue;
        const std::wstring pfad = ordner + L"\\" + name;
        HANDLE h = CreateFileW(pfad.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        CloseHandle(h);
        const bool ersetzt = stand.ersetzt;
        jetzt[name] = {stand.groesse, stand.zeit};

        const Befund b = Beschnuppern(pfad, false);
        if (b.stufe == 0 || m_whitelist.IstVertraut(pfad)) continue;
        Ereignis e;
        e.kategorie = Kategorie::System;
        e.schwere = b.stufe == 2 ? Schwere::Alarm : Schwere::Warnung;
        e.titel = L"Download: " + name + (b.stufe == 2 ? L" – nicht öffnen!" : L" riecht komisch");
        e.detail = (ersetzt ? L"Diese Datei wurde nachträglich ersetzt  ·  " : L"") + b.gruende.front() + L"  ·  " + b.herkunft;
        e.pfad = pfad;
        e.signatur = SignaturPruefen(pfad);
        Melden(std::move(e));
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    m_downloads = std::move(jetzt);
    m_downloadsBekannt = true;
}

std::vector<StartEintrag> WatchdogEngine::StartProtokoll() const {
    std::lock_guard lock(m_startMutex);
    return {m_starts.begin(), m_starts.end()};
}

bool WatchdogEngine::VonClaude(const std::wstring& pfadKlein) const {
    if (!m_entwicklermodus.load()) return false;
    std::lock_guard lock(m_vonClaudeMutex);
    return m_vonClaude.contains(pfadKlein);
}

bool WatchdogEngine::VeraenderungMelden(const std::wstring& pfad, DWORD pid, Kategorie k) {
    if (!m_whitelist.IstVeraendert(pfad)) return false;
    const bool still = VonClaude(Klein(pfad));
    // Eigener Schlüssel: startet es später jemand anderes, gibt es trotzdem Alarm
    if (ErstmalsGemeldet((still ? L"devneu|" : L"neu|") + Klein(pfad), pfad, false)) {
        Ereignis e;
        e.kategorie = k;
        e.schwere = still ? Schwere::Info : Schwere::Alarm;
        e.dringend = false;
        e.gruppe = L"verändert|" + Klein(pfad) + L"|" + DateiStand(pfad);
        e.titel = L"Vertrautes Programm wurde verändert: " + DateiName(pfad);
        e.detail = L"Der Inhalt passt nicht mehr zur gespeicherten Prüfsumme. Nur erneut vertrauen, wenn du es selbst aktualisiert hast.";
        e.pfad = pfad;
        e.pid = pid;
        e.signatur = SignaturPruefen(pfad);
        Melden(std::move(e));
    }
    return true;
}

void WatchdogEngine::ProzessPruefen(DWORD pid, const std::wstring& exeName, DWORD elternPid) {
    if (pid == 0 || pid == 4 || pid == m_eigenePid) return;
    std::wstring pfad = ProzessPfad(pid);
    std::wstring klein = Klein(pfad);
    if (klein == m_eigenerPfadKlein) return;

    // Ins Startprotokoll kommt alles – auch Systemprogramme und schon wieder Beendetes
    const std::wstring nameKlein = Klein(exeName);
    if (nameKlein == L"conhost.exe") return; // reines Konsolenfenster, kein eigener Start
    const Herkunft herkunft = m_herkunft.Ermitteln(pid, exeName, elternPid, pfad);
    {
        StartEintrag s;
        GetLocalTime(&s.zeit);
        s.pid = pid;
        s.name = exeName;
        s.pfad = pfad;
        s.herkunft = herkunft;
        s.signatur = SignaturPruefen(pfad);
        for (const wchar_t* k : {L"cmd.exe", L"powershell.exe", L"pwsh.exe", L"bash.exe", L"sh.exe", L"python.exe", L"wscript.exe",
                                 L"cscript.exe", L"mshta.exe", L"node.exe", L"windowsterminal.exe"})
            if (nameKlein == k) s.konsole = true;
        std::lock_guard lock(m_startMutex);
        m_starts.push_front(std::move(s));
        m_startZaehler.fetch_add(1);
        if (m_starts.size() > 500) m_starts.pop_back();
    }
    BefehlPruefen(pid, exeName, pfad, elternPid, herkunft); // auch und gerade bei Windows-Werkzeugen
    if (pfad.empty() || IstSystemPfad(klein)) return;

    // Entwicklermodus: steckt ein echtes, von Anthropic signiertes Claude in der Elternkette?
    bool vonClaude = false;
    if (m_entwicklermodus.load()) {
        vonClaude = HatClaudeAlsVorfahr(herkunft);
        std::lock_guard lock(m_vonClaudeMutex);
        if (vonClaude) m_vonClaude.insert(klein);
        else m_vonClaude.erase(klein);
    }

    Startpruefung p{pid, exeName, pfad, ProzessPfad(elternPid), herkunft, vonClaude};
    // Frisch entpackte Dateien sind oft noch gesperrt: dann in den nächsten Runden noch einmal ansehen
    if (!StartBewerten(p, false) && m_nachpruefen.size() < 200) m_nachpruefen.push_back(std::move(p));
}

bool WatchdogEngine::HatClaudeAlsVorfahr(const Herkunft& herkunft) const {
    for (DWORD vorfahr : herkunft.vorfahren)
        if (IstClaude(ProzessPfad(vorfahr))) return true;
    return false;
}

bool WatchdogEngine::IstClaude(const std::wstring& pfad) {
    if (Klein(DateiName(pfad)) != L"claude.exe") return false;
    const SignaturInfo s = SignaturPruefen(pfad);
    return s.IstSigniert() && s.herausgeber == L"Anthropic, PBC";
}

// Hat ein vertrautes Programm das in seinen eigenen Installer-Zwischenordner entpackt (NSIS: ns….tmp, Inno: is-….tmp)?
// Konsolen und Skript-Programme zählen nicht: hinter ihnen kann jeder stecken, auch wenn sie selbst vertraut sind.
bool WatchdogEngine::VomVertrautenInstaller(const Startpruefung& p) const {
    const std::wstring ordner = Klein(OrdnerVon(LangerPfad(p.pfad)));
    const std::wstring name = DateiName(ordner);
    if (!Enthaelt(ordner, L"\\temp\\") || name.size() < 6 || name.compare(name.size() - 4, 4, L".tmp") != 0 ||
        (!BeginntMit(name, L"ns") && !BeginntMit(name, L"is-")))
        return false;
    const std::wstring eltern = Klein(p.eltern);
    if (eltern.empty() || IstSystemPfad(eltern)) return false;
    if (IstBefehlsWerkzeug(eltern)) return false;
    return m_whitelist.IstVertraut(p.eltern) || m_whitelist.HerausgeberVertraut(p.eltern, SignaturPruefen(p.eltern));
}

void WatchdogEngine::BefehlPruefen(DWORD pid, const std::wstring& exeName, const std::wstring& pfad, DWORD elternPid,
                                   const Herkunft& herkunft) {
    const Befehlsbefund b = BefehlBeurteilen(exeName, herkunft.befehl);
    if (b.stufe == 0) return;
    const bool still = m_entwicklermodus.load() && HatClaudeAlsVorfahr(herkunft);
    if (still && b.stufe < 2) return;
    const std::wstring schluessel = (still ? L"devbefehl|" : L"befehl|") + BefehlsKennung(exeName, herkunft.befehl);
    if (!ErstmalsGemeldet(schluessel, pfad, !still && b.stufe < 2)) return;

    Ereignis e;
    e.kategorie = Kategorie::Prozess;
    e.schwere = still ? Schwere::Info : b.stufe == 2 ? Schwere::Alarm : Schwere::Warnung;
    e.titel = L"Verdächtiger Befehl: " + exeName;
    e.detail = b.grund + (still ? L" Von Claude gestartet (Entwicklermodus)." : L"");
    e.pfad = pfad;
    e.pid = pid;
    e.nurBefehl = true;
    e.befehl = herkunft.befehl.substr(0, 4000);
    for (wchar_t& c : e.befehl)
        if (c < L' ') c = L' ';
    e.eltern = ProzessPfad(elternPid);
    e.ursache = herkunft.ursache;
    e.kette = herkunft.kette;
    if (!pfad.empty()) e.signatur = SignaturPruefen(pfad);
    Melden(std::move(e));
}

bool WatchdogEngine::ZwischenablagePruefen(const std::wstring& text, const std::wstring& quelle) {
    std::wstring zeile;
    const Befehlsbefund b = TextBeurteilen(text, zeile);
    if (b.stufe == 0) return false;
    const bool still = m_entwicklermodus.load() && IstClaude(quelle);
    if (still && b.stufe < 2) return false;
    if (!ErstmalsGemeldet((still ? L"devablage|" : L"ablage|") + BefehlsKennung(L"", zeile), L"", false)) return true;

    Ereignis e;
    e.kategorie = Kategorie::System;
    e.schwere = still ? Schwere::Info : b.stufe == 2 ? Schwere::Alarm : Schwere::Warnung;
    e.titel = b.stufe == 2 ? L"Nicht einfügen! Gefährlicher Befehl in der Zwischenablage" : L"Auffälliger Befehl in der Zwischenablage";
    e.detail = b.grund + (quelle.empty() ? L"" : L" Kopiert in " + DateiName(quelle) + L".");
    e.nurBefehl = true;
    e.befehl = zeile.substr(0, 4000);
    for (wchar_t& c : e.befehl)
        if (c < L' ') c = L' ';
    Melden(std::move(e));
    return true;
}

void WatchdogEngine::NachpruefenSchritt() {
    constexpr int kVersuche = 8; // rund 4 Sekunden
    std::vector<Startpruefung> offen;
    for (auto& p : m_nachpruefen) {
        ++p.versuche;
        if (!StartBewerten(p, p.versuche >= kVersuche)) offen.push_back(std::move(p));
    }
    m_nachpruefen.swap(offen);
}

// false = Datei gerade nicht lesbar, später noch einmal versuchen
bool WatchdogEngine::StartBewerten(const Startpruefung& p, bool letzterVersuch) {
    const std::wstring& pfad = p.pfad;
    const std::wstring& exeName = p.name;
    const DWORD pid = p.pid;
    const bool vonClaude = p.vonClaude;
    const std::wstring klein = Klein(pfad);

    if (m_whitelist.IstVertraut(pfad)) return true;
    if (VeraenderungMelden(pfad, pid, Kategorie::Prozess)) return true;

    const bool temp = Enthaelt(klein, L"\\temp\\");
    const bool sammelordner = temp || Enthaelt(klein, L"\\downloads\\") || Enthaelt(klein, L"\\appdata\\roaming\\");
    const SignaturInfo sig = SignaturPruefen(pfad);
    if (m_whitelist.HerausgeberVertraut(pfad, sig)) return true;
    const bool signiert = sig.IstSigniert();
    // Geschützte Windows-Dateien kommen hier nie an: Unsigniertes in C:\Windows liegt also dort, wo jeder schreiben darf
    const bool offenesWindows = !sammelordner && !signiert && BeginntMit(klein, m_windowsOrdnerKlein);
    const bool kritisch = sammelordner || offenesWindows;
    const bool unklar = sig.status == SignaturStatus::Unbekannt;
    if (!kritisch && signiert) return true; // signiert und aus normalem Ort: kein Grund zu knurren

    bool weg = false, laeuft = false;
    if (unklar) {
        weg = GetFileAttributesW(pfad.c_str()) == INVALID_FILE_ATTRIBUTES &&
              (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND);
        laeuft = ProzessLaeuft(pid);
        if (!letzterVersuch && !(weg && !laeuft)) return false;
    }

    // Jede .exe nur einmal pro Sitzung melden (verhindert Spam bei Build-Tools u. Ä.)
    // Warnungen nur einmal überhaupt, Alarme einmal pro Sitzung
    std::wstring schluessel = klein;
    std::wstring gruppe;
    if (kritisch && !signiert && !unklar) {
        // Am Inhalt wiedererkennen: Installer entpacken dieselbe Datei jedes Mal in einen neuen Zufallsordner,
        // und umgekehrt soll ein anderer Inhalt am selben Ort wieder auffallen
        if (const std::wstring sha = InhaltsSumme(pfad); !sha.empty()) schluessel = gruppe = L"inhalt|" + Klein(exeName) + L"|" + sha;
    }
    if (!ErstmalsGemeldet((unklar ? L"unklar|" : vonClaude ? L"devproz|" : L"proz|") + schluessel, pfad,
                          !vonClaude && !(kritisch && !signiert)))
        return true;

    Ereignis e;
    e.kategorie = Kategorie::Prozess;
    e.pfad = pfad;
    e.pid = pid;
    e.eltern = p.eltern;
    e.ursache = p.herkunft.ursache;
    e.kette = p.herkunft.kette;
    e.signatur = sig;
    e.gruppe = gruppe;
    e.dringend = offenesWindows; // Installer lösen oft viele Funde auf einmal aus: die übrigen werden gebündelt gemeldet
    if (unklar && weg && !laeuft) {
        e.schwere = Schwere::Info;
        e.titel = L"Kurz gestartet und schon wieder weg: " + exeName;
        e.detail = L"Datei und Prozess waren verschwunden, bevor er die Signatur prüfen konnte. Bei Installern und Updates ist das normal.";
    } else if (unklar) {
        // Wer sich während des Laufens nicht ansehen lässt, ist aus Temp oder Downloads heraus ernst zu nehmen
        e.schwere = kritisch && laeuft ? Schwere::Alarm : Schwere::Warnung;
        e.titel = L"Programm lässt sich nicht prüfen: " + exeName;
        e.detail = weg ? L"Die Datei ist verschwunden, das Programm läuft aber noch. Ob es signiert ist, ist unbekannt."
                       : L"Die Datei ist gesperrt oder geschützt. Ob sie signiert ist, ist unbekannt.";
    } else if (kritisch && !signiert) {
        e.schwere = Schwere::Alarm;
        e.titel = L"Unsigniertes Programm aus kritischem Ordner gestartet: " + exeName;
        e.detail = offenesWindows ? L"Liegt in einem Windows-Ordner, in den jedes Programm schreiben darf. Dort gehört so etwas nicht hin."
                                  : L"Ausführung aus Temp, Downloads oder AppData\\Roaming ohne gültige Signatur.";
    } else if (kritisch) {
        const bool nurAppData = !temp && !Enthaelt(klein, L"\\downloads\\");
        // Microsoft-Updates entpacken sich ständig in neue Temp-Ordner
        const bool microsoft = sig.herausgeber == L"Microsoft Corporation" || sig.herausgeber == L"Microsoft Windows";
        e.schwere = nurAppData || (microsoft && temp) ? Schwere::Info : Schwere::Warnung;
        e.titel = L"Programm aus kritischem Ordner gestartet: " + exeName;
        e.detail = L"Signiert von " + (sig.herausgeber.empty() ? std::wstring(L"unbekannt") : sig.herausgeber) +
                   L", startet aber aus Temp, Downloads oder AppData\\Roaming.";
    } else {
        e.schwere = Schwere::Warnung;
        e.titel = L"Unsignierter Prozess gestartet: " + exeName;
        e.detail = sig.status == SignaturStatus::Ungueltig ? L"Die digitale Signatur ist ungültig oder nicht vertrauenswürdig."
                                                           : L"Die Datei besitzt keine digitale Signatur.";
    }
    // Updates vertrauter Programme entpacken Helfer in immer neue Zufallsordner – Vertrauen würde da nie halten
    if (e.schwere != Schwere::Info && sig.status != SignaturStatus::Ungueltig && VomVertrautenInstaller(p)) {
        e.schwere = Schwere::Info;
        e.detail += L" Gehört zur Installation von " + DateiName(p.eltern) + L", dem du vertraust.";
    }
    // Eine ungültige Signatur bleibt auch im Entwicklermodus auffällig
    if (vonClaude && sig.status != SignaturStatus::Ungueltig) {
        e.schwere = Schwere::Info;
        e.detail += L" Von Claude gestartet (Entwicklermodus).";
    }
    Melden(std::move(e));
    return true;
}

// ===========================================================================
// 3) Netzwerk-Wächter
// ===========================================================================
namespace {

bool IstLokalV4(const BYTE* b) {
    if (b[0] == 0 || b[0] == 127 || b[0] == 10) return true;          // 0/8, Loopback, 10/8
    if (b[0] == 172 && b[1] >= 16 && b[1] <= 31) return true;          // 172.16/12
    if (b[0] == 192 && b[1] == 168) return true;                       // 192.168/16
    if (b[0] == 169 && b[1] == 254) return true;                       // Link-Local
    if (b[0] == 100 && b[1] >= 64 && b[1] <= 127) return true;         // 100.64/10: Tailscale & Co., nicht aus dem Internet erreichbar
    if (b[0] >= 224) return true;                                      // Multicast / reserviert
    return false;
}

bool IstLokalV6(const BYTE* b) {
    static const BYTE null[16] = {};
    if (memcmp(b, null, 15) == 0 && (b[15] == 0 || b[15] == 1)) return true; // :: und ::1
    if (b[0] == 0xFE && (b[1] & 0xC0) == 0x80) return true;                 // fe80::/10
    if ((b[0] & 0xFE) == 0xFC) return true;                                  // fc00::/7 (ULA)
    if (b[0] == 0xFF) return true;                                           // Multicast
    // IPv4-gemappt ::ffff:a.b.c.d
    static const BYTE gemappt[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
    if (memcmp(b, gemappt, 12) == 0) return IstLokalV4(b + 12);
    return false;
}

template <typename Tabelle>
bool TabelleHolen(ULONG familie, std::vector<BYTE>& puffer) {
    DWORD groesse = static_cast<DWORD>(puffer.size());
    for (int versuch = 0; versuch < 4; ++versuch) {
        DWORD r = GetExtendedTcpTable(puffer.empty() ? nullptr : puffer.data(), &groesse, FALSE, familie,
                                      TCP_TABLE_OWNER_PID_ALL, 0);
        if (r == NO_ERROR) return true;
        if (r != ERROR_INSUFFICIENT_BUFFER) return false;
        puffer.resize(groesse + 4096);
        groesse = static_cast<DWORD>(puffer.size());
    }
    return false;
}

} // namespace

void WatchdogEngine::NetzwerkSchleife(std::stop_token st) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); // soll nie ein Spiel oder Programm ausbremsen
    HANDLE warten[] = {m_stopEvent, m_netzRefreshEvent};
    bool warAktiv = false;
    while (!st.stop_requested()) {
        bool aktiv = SensorLaeuft(Sensor::Netzwerk);
        if (aktiv) {
            NetzwerkScannen(true);
        } else if (warAktiv) {
            std::lock_guard lock(m_netzMutex);
            m_netz.clear();
            m_lauscher.clear();
            if (m_fenster) PostMessageW(m_fenster, WM_APP_NETZWERK, 0, 0);
        }
        warAktiv = aktiv;
        DWORD r = WaitForMultipleObjects(2, warten, FALSE, 2000);
        if (r == WAIT_OBJECT_0) break;
    }
}

void WatchdogEngine::NetzwerkScannen(bool melden) {
    struct Roh { DWORD pid; std::wstring ip; uint16_t port; uint16_t lokal; };
    std::vector<Roh> roh;
    std::set<std::pair<DWORD, uint16_t>> lauschend; // (PID, Port) – eingehende Verbindungen ausfiltern
    std::set<std::pair<uint16_t, DWORD>> offen;     // (Port, PID) – von außen erreichbar (nicht nur 127.0.0.1)

    static thread_local std::vector<BYTE> puffer4, puffer6;
    if (TabelleHolen<MIB_TCPTABLE_OWNER_PID>(AF_INET, puffer4)) {
        auto* t = reinterpret_cast<MIB_TCPTABLE_OWNER_PID*>(puffer4.data());
        for (DWORD i = 0; i < t->dwNumEntries; ++i)
            if (t->table[i].dwState == MIB_TCP_STATE_LISTEN) {
                const uint16_t port = ntohs(static_cast<u_short>(t->table[i].dwLocalPort));
                lauschend.insert({t->table[i].dwOwningPid, port});
                if (reinterpret_cast<const BYTE*>(&t->table[i].dwLocalAddr)[0] != 127) offen.insert({port, t->table[i].dwOwningPid});
            }
        for (DWORD i = 0; i < t->dwNumEntries; ++i) {
            const auto& z = t->table[i];
            if (z.dwState != MIB_TCP_STATE_ESTAB && z.dwState != MIB_TCP_STATE_SYN_SENT) continue;
            const BYTE* b = reinterpret_cast<const BYTE*>(&z.dwRemoteAddr);
            if (IstLokalV4(b)) continue;
            wchar_t ip[INET_ADDRSTRLEN] = {};
            InetNtopW(AF_INET, &z.dwRemoteAddr, ip, INET_ADDRSTRLEN);
            roh.push_back({z.dwOwningPid, ip, ntohs(static_cast<u_short>(z.dwRemotePort)),
                           ntohs(static_cast<u_short>(z.dwLocalPort))});
        }
    }
    if (TabelleHolen<MIB_TCP6TABLE_OWNER_PID>(AF_INET6, puffer6)) {
        auto* t = reinterpret_cast<MIB_TCP6TABLE_OWNER_PID*>(puffer6.data());
        for (DWORD i = 0; i < t->dwNumEntries; ++i)
            if (t->table[i].dwState == MIB_TCP_STATE_LISTEN) {
                const uint16_t port = ntohs(static_cast<u_short>(t->table[i].dwLocalPort));
                lauschend.insert({t->table[i].dwOwningPid, port});
                static const BYTE lokal[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
                if (memcmp(t->table[i].ucLocalAddr, lokal, 16) != 0) offen.insert({port, t->table[i].dwOwningPid});
            }
        for (DWORD i = 0; i < t->dwNumEntries; ++i) {
            const auto& z = t->table[i];
            if (z.dwState != MIB_TCP_STATE_ESTAB && z.dwState != MIB_TCP_STATE_SYN_SENT) continue;
            if (IstLokalV6(z.ucRemoteAddr)) continue;
            wchar_t ip[INET6_ADDRSTRLEN] = {};
            InetNtopW(AF_INET6, z.ucRemoteAddr, ip, INET6_ADDRSTRLEN);
            roh.push_back({z.dwOwningPid, std::wstring(L"[") + ip + L"]", ntohs(static_cast<u_short>(z.dwRemotePort)),
                           ntohs(static_cast<u_short>(z.dwLocalPort))});
        }
    }

    // Nach Prozess gruppieren, eingehende Verbindungen (lokaler Port = eigener Lauschport) ignorieren
    std::map<DWORD, NetzProzess> gruppen;
    for (const auto& r : roh) {
        if (r.pid == 0 || r.pid == 4) continue;
        if (lauschend.count({r.pid, r.lokal})) continue;
        auto& g = gruppen[r.pid];
        g.pid = r.pid;
        g.verbindungen.push_back({r.ip, r.port, r.lokal});
    }

    // Lauschende Ports
    std::vector<Lauscher> lauscher;
    for (const auto& [port, pid] : offen) {
        Lauscher l;
        l.pid = pid;
        l.port = port;
        l.pfad = pid == 4 ? std::wstring() : ProzessPfad(pid);
        l.name = pid == 4 ? std::wstring(L"Windows (System)") : l.pfad.empty() ? std::wstring(L"Unbekannter Prozess") : DateiName(l.pfad);
        l.signatur = SignaturPruefen(l.pfad);
        l.vertraut = pid == 4 || (!l.pfad.empty() && (IstSystemPfad(Klein(l.pfad)) || m_whitelist.IstVertraut(l.pfad) ||
                                                              m_whitelist.HerausgeberVertraut(l.pfad, l.signatur)));
        lauscher.push_back(std::move(l));
    }

    // PID -> Pfad zwischenspeichern; Einträge toter PIDs verwerfen
    for (auto it = m_pidPfadCache.begin(); it != m_pidPfadCache.end();)
        it = gruppen.count(it->first) ? std::next(it) : m_pidPfadCache.erase(it);

    std::vector<NetzProzess> liste;
    for (auto& [pid, g] : gruppen) {
        auto it = m_pidPfadCache.find(pid);
        if (it == m_pidPfadCache.end()) it = m_pidPfadCache.emplace(pid, ProzessPfad(pid)).first;
        g.pfad = it->second;
        g.name = g.pfad.empty() ? std::wstring(L"Unbekannter Prozess") : DateiName(g.pfad);
        std::wstring klein = Klein(g.pfad);
        g.signatur = SignaturPruefen(g.pfad);
        g.vertraut = !g.pfad.empty() && (IstSystemPfad(klein) || m_whitelist.IstVertraut(g.pfad) || klein == m_eigenerPfadKlein ||
                                          m_whitelist.HerausgeberVertraut(g.pfad, g.signatur));
        std::sort(g.verbindungen.begin(), g.verbindungen.end(),
                  [](const NetzVerbindung& a, const NetzVerbindung& b) { return a.zielIp < b.zielIp; });

        if (melden && !g.pfad.empty() && VeraenderungMelden(g.pfad, pid, Kategorie::Netzwerk)) {
            liste.push_back(std::move(g));
            continue;
        }

        // Unsignierte, nicht vertrauenswürdige Programme mit Internetverbindung melden (einmal pro .exe)
        if (melden && !g.vertraut && !g.pfad.empty() && g.signatur.status != SignaturStatus::Signiert &&
            g.signatur.status != SignaturStatus::Unbekannt && ErstmalsGemeldet(L"netz|" + klein, g.pfad, true)) {
            Ereignis e;
            e.kategorie = Kategorie::Netzwerk;
            e.schwere = Schwere::Warnung;
            e.titel = L"Unsigniertes Programm verbindet sich mit dem Internet: " + g.name;
            e.detail = L"Ziel: " + g.verbindungen.front().zielIp + L":" + std::to_wstring(g.verbindungen.front().zielPort);
            if (g.verbindungen.size() > 1)
                e.detail += L"  (+" + std::to_wstring(g.verbindungen.size() - 1) + L" weitere Verbindungen)";
            e.pfad = g.pfad;
            e.pid = pid;
            e.signatur = g.signatur;
            Melden(std::move(e));
        }
        liste.push_back(std::move(g));
    }

    // Auffällige zuerst, dann alphabetisch
    std::sort(liste.begin(), liste.end(), [](const NetzProzess& a, const NetzProzess& b) {
        bool aAuff = a.IstAuffaellig();
        bool bAuff = b.IstAuffaellig();
        if (aAuff != bAuff) return aAuff;
        int c = _wcsicmp(a.name.c_str(), b.name.c_str());
        return c != 0 ? c < 0 : a.pid < b.pid;
    });

    bool geaendert;
    {
        std::lock_guard lock(m_netzMutex);
        geaendert = liste.size() != m_netz.size();
        for (size_t i = 0; !geaendert && i < liste.size(); ++i) {
            const auto& a = liste[i];
            const auto& b = m_netz[i];
            geaendert = a.pid != b.pid || a.vertraut != b.vertraut || a.verbindungen.size() != b.verbindungen.size();
            for (size_t j = 0; !geaendert && j < a.verbindungen.size(); ++j)
                geaendert = a.verbindungen[j].zielIp != b.verbindungen[j].zielIp ||
                            a.verbindungen[j].zielPort != b.verbindungen[j].zielPort;
        }
        if (geaendert) m_netz = std::move(liste);
        bool anders = lauscher.size() != m_lauscher.size();
        for (size_t i = 0; !anders && i < lauscher.size(); ++i)
            anders = lauscher[i].pid != m_lauscher[i].pid || lauscher[i].port != m_lauscher[i].port ||
                     lauscher[i].vertraut != m_lauscher[i].vertraut;
        if (anders) m_lauscher = std::move(lauscher);
        geaendert = geaendert || anders;
    }
    if (geaendert && m_fenster) PostMessageW(m_fenster, WM_APP_NETZWERK, 0, 0);
}

std::vector<Lauscher> WatchdogEngine::LauscherSchnappschuss() const {
    std::lock_guard lock(m_netzMutex);
    return m_lauscher;
}

std::vector<NetzProzess> WatchdogEngine::NetzwerkSchnappschuss() const {
    std::lock_guard lock(m_netzMutex);
    return m_netz;
}

void WatchdogEngine::NetzwerkJetztAktualisieren() {
    SetEvent(m_netzRefreshEvent);
}

} // namespace wd
