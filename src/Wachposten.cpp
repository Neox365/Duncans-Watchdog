// Wachposten.cpp – liest nur; geschrieben werden ausschließlich die eigenen Köderdateien
#include "Wachposten.h"
#include "Common.h"

#include <lm.h>
#include <shlobj.h>
#include <wincrypt.h>

#include <vector>
#include <aclapi.h>
#include <sddl.h>
#include <mutex>
#include <unordered_set>

namespace wd {

const FernzugriffArt* Fernzugriff(const std::wstring& exeName) {
    static const struct { const wchar_t* exe; FernzugriffArt art; } liste[] = {
        {L"anydesk.exe", {L"AnyDesk", false}},
        {L"teamviewer.exe", {L"TeamViewer", false}},
        {L"teamviewer_desktop.exe", {L"TeamViewer-Sitzung", true}},
        {L"teamviewerqs.exe", {L"TeamViewer QuickSupport", true}},
        {L"quickassist.exe", {L"Windows Remotehilfe (Quick Assist)", true}},
        {L"msra.exe", {L"Windows-Remoteunterstützung", true}},
        {L"rustdesk.exe", {L"RustDesk", false}},
        {L"parsecd.exe", {L"Parsec", false}},
        {L"remoting_host.exe", {L"Chrome Remote Desktop", false}},
        {L"screenconnect.windowsclient.exe", {L"ScreenConnect-Sitzung", true}},
        {L"screenconnect.clientservice.exe", {L"ScreenConnect", false}},
        {L"ultraviewer_desktop.exe", {L"UltraViewer", true}},
        {L"supremo.exe", {L"Supremo", false}},
        {L"aeroadmin.exe", {L"AeroAdmin", true}},
        {L"srserver.exe", {L"Splashtop-Sitzung", true}},
        {L"winvnc.exe", {L"VNC-Server", false}},
        {L"tvnserver.exe", {L"VNC-Server", false}},
        {L"vncserver.exe", {L"VNC-Server", false}},
    };
    const std::wstring n = Klein(exeName);
    for (const auto& e : liste)
        if (n == e.exe) return &e.art;
    return nullptr;
}

namespace {

std::optional<DWORD> RegZahl(const std::wstring& schluessel, const wchar_t* name) {
    DWORD wert = 0, n = sizeof(wert);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, schluessel.c_str(), name, RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &wert, &n) !=
        ERROR_SUCCESS)
        return std::nullopt;
    return wert;
}

} // namespace

VersteckStand SchutzLesen() {
    VersteckStand r;
    const std::wstring defender = L"SOFTWARE\\Microsoft\\Windows Defender";
    const auto aus = RegZahl(defender + L"\\Real-Time Protection", L"DisableRealtimeMonitoring");
    r[L"Echtzeitschutz"] = {aus.value_or(0) ? L"aus" : L"an", L""};

    // Ohne Benutzerkontensteuerung dürfen Programme still Adminrechte nutzen
    const auto uac = RegZahl(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"EnableLUA");
    if (uac) r[L"Benutzerkontensteuerung (UAC)"] = {*uac ? L"an" : L"aus", L""};

    const std::wstring fw = L"SYSTEM\\CurrentControlSet\\Services\\SharedAccess\\Parameters\\FirewallPolicy\\";
    for (const auto& [profil, name] : {std::pair{L"DomainProfile", L"Firewall (Domäne)"},
                                       std::pair{L"StandardProfile", L"Firewall (privates Netz)"},
                                       std::pair{L"PublicProfile", L"Firewall (öffentliches Netz)"}})
        if (const auto an = RegZahl(fw + profil, L"EnableFirewall")) r[name] = {*an ? L"an" : L"aus", L""};

    // Ausnahmen darf je nach Windows nur ein Administrator lesen – dann fehlen sie hier einfach
    for (const wchar_t* art : {L"Paths", L"Processes", L"Extensions"}) {
        HKEY h = nullptr;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, (defender + L"\\Exclusions\\" + art).c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &h) !=
            ERROR_SUCCESS)
            continue;
        for (DWORD i = 0; i < 500; ++i) {
            wchar_t name[1024];
            DWORD n = static_cast<DWORD>(std::size(name));
            if (RegEnumValueW(h, i, name, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            r[L"Defender-Ausnahme: " + std::wstring(name)] = {L"ausgenommen", L""};
        }
        RegCloseKey(h);
    }
    return r;
}

std::vector<Sicherheitspunkt> SicherheitPruefen() {
    std::vector<Sicherheitspunkt> r;
    auto gut = [&](const std::wstring& t) { r.push_back({0, t}); };
    auto hinweis = [&](int stufe, const std::wstring& t) { r.push_back({stufe, t}); };

    if (const auto uac = RegZahl(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\System", L"EnableLUA"); uac && !*uac)
        hinweis(2, L"Die Benutzerkontensteuerung (UAC) ist aus: Programme dürfen still Adminrechte nutzen.");
    else
        gut(L"Die Benutzerkontensteuerung (UAC) ist an.");

    // Virendefinitionen von Defender: Alter in Tagen
    {
        FILETIME ft{};
        DWORD n = sizeof(ft);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows Defender\\Signature Updates", L"SignaturesLastUpdated",
                         RRF_RT_REG_BINARY | RRF_SUBKEY_WOW6464KEY, nullptr, &ft, &n) == ERROR_SUCCESS && n == sizeof(ft)) {
            FILETIME jetzt;
            GetSystemTimeAsFileTime(&jetzt);
            ULARGE_INTEGER a{}, b{};
            a.LowPart = ft.dwLowDateTime; a.HighPart = ft.dwHighDateTime;
            b.LowPart = jetzt.dwLowDateTime; b.HighPart = jetzt.dwHighDateTime;
            const long long tage = b.QuadPart > a.QuadPart ? static_cast<long long>((b.QuadPart - a.QuadPart) / 864000000000ULL) : 0;
            if (tage > 7)
                hinweis(1, L"Die Virendefinitionen von Defender sind " + std::to_wstring(tage) + L" Tage alt (bei fremdem Virenscanner normal).");
            else
                gut(tage == 0 ? L"Die Virendefinitionen von Defender sind von heute."
                              : L"Die Virendefinitionen von Defender sind " + std::to_wstring(tage) + (tage == 1 ? L" Tag alt." : L" Tage alt."));
        }
    }

    // SmartScreen (Warnung vor unbekannten Downloads)
    {
        const auto richtlinie = RegZahl(L"SOFTWARE\\Policies\\Microsoft\\Windows\\System", L"EnableSmartScreen");
        wchar_t wert[32] = {};
        DWORD n = sizeof(wert);
        const bool explorerAus = RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer", L"SmartScreenEnabled",
                                              RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, wert, &n) == ERROR_SUCCESS &&
                                 _wcsicmp(wert, L"Off") == 0;
        if ((richtlinie && !*richtlinie) || explorerAus)
            hinweis(1, L"SmartScreen ist aus: Windows warnt nicht mehr vor unbekannten Downloads.");
        else
            gut(L"SmartScreen ist an.");
    }

    if (const auto rdp = RegZahl(L"SYSTEM\\CurrentControlSet\\Control\\Terminal Server", L"fDenyTSConnections"); rdp && !*rdp)
        hinweis(1, L"Remotedesktop ist eingeschaltet: andere können sich an diesem PC anmelden.");
    else
        gut(L"Remotedesktop ist aus.");

    if (const auto smb = RegZahl(L"SYSTEM\\CurrentControlSet\\Services\\LanmanServer\\Parameters", L"SMB1"); smb && *smb == 1)
        hinweis(1, L"Das veraltete SMB1 ist eingeschaltet (altes Einfallstor für Würmer).");

    {
        wchar_t wert[32] = {};
        DWORD n = sizeof(wert);
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Winlogon", L"AutoAdminLogon",
                         RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, wert, &n) == ERROR_SUCCESS && wcscmp(wert, L"1") == 0)
            hinweis(1, L"Windows meldet sich beim Start automatisch an (ohne Passwort-Eingabe).");
    }

    if (const auto sb = RegZahl(L"SYSTEM\\CurrentControlSet\\Control\\SecureBoot\\State", L"UEFISecureBootEnabled")) {
        if (*sb) gut(L"Secure Boot ist an.");
        else hinweis(1, L"Secure Boot ist aus (bei Dual-Boot mit Linux normal).");
    }

    if (const auto freigaben = VersteckLesen(Versteck::Fernzugang)) {
        size_t n = 0;
        for (const auto& [name, e] : *freigaben)
            if (BeginntMit(name, L"Freigabe ")) ++n;
        if (n) hinweis(1, std::to_wstring(n) + (n == 1 ? L" Ordner ist" : L" Ordner sind") + L" im Netzwerk freigegeben.");
        else gut(L"Keine Ordner im Netzwerk freigegeben.");
    }
    if (const auto netz = VersteckLesen(Versteck::Netzeinstellungen)) {
        size_t n = 0;
        for (const auto& [name, e] : *netz)
            if (BeginntMit(name, L"hosts: ")) ++n;
        if (n) hinweis(1, L"Die hosts-Datei hat " + std::to_wstring(n) + (n == 1 ? L" eigenen Eintrag" : L" eigene Einträge") +
                              L" (Werbeblocker tun das; sonst Umleitungen prüfen).");
        else gut(L"Die hosts-Datei ist unverändert.");
    }
    return r;
}

std::optional<VersteckStand> KontenLesen() {
    VersteckStand r;
    USER_INFO_1* benutzer = nullptr;
    DWORD gelesen = 0, gesamt = 0;
    if (NetUserEnum(nullptr, 1, FILTER_NORMAL_ACCOUNT, reinterpret_cast<BYTE**>(&benutzer), MAX_PREFERRED_LENGTH, &gelesen, &gesamt,
                    nullptr) != NERR_Success)
        return std::nullopt;
    for (DWORD i = 0; i < gelesen; ++i)
        r[L"Konto " + std::wstring(benutzer[i].usri1_name)] = {(benutzer[i].usri1_flags & UF_ACCOUNTDISABLE) ? L"deaktiviert" : L"aktiv", L""};
    NetApiBufferFree(benutzer);

    // Der Gruppenname ist je nach Sprache anders, deshalb über die feste Kennung suchen
    BYTE sid[SECURITY_MAX_SID_SIZE];
    DWORD sidGroesse = sizeof(sid);
    wchar_t gruppe[256], domaene[256];
    DWORD g = 256, d = 256;
    SID_NAME_USE art;
    if (!CreateWellKnownSid(WinBuiltinAdministratorsSid, nullptr, sid, &sidGroesse) ||
        !LookupAccountSidW(nullptr, sid, gruppe, &g, domaene, &d, &art))
        return std::nullopt;
    LOCALGROUP_MEMBERS_INFO_3* mitglieder = nullptr;
    if (NetLocalGroupGetMembers(nullptr, gruppe, 3, reinterpret_cast<BYTE**>(&mitglieder), MAX_PREFERRED_LENGTH, &gelesen, &gesamt,
                                nullptr) != NERR_Success)
        return std::nullopt;
    for (DWORD i = 0; i < gelesen; ++i)
        r[L"Administrator " + std::wstring(mitglieder[i].lgrmi3_domainandname)] = {L"Admin", L""};
    NetApiBufferFree(mitglieder);
    return r;
}

std::optional<VersteckStand> ZertifikateLesen() {
    VersteckStand r;
    bool gelesen = false;
    for (const DWORD ort : {CERT_SYSTEM_STORE_CURRENT_USER, CERT_SYSTEM_STORE_LOCAL_MACHINE}) {
        const bool nutzer = ort == CERT_SYSTEM_STORE_CURRENT_USER;
        HKEY h = nullptr;
        if (RegOpenKeyExW(nutzer ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE,
                          nutzer ? L"Software\\Microsoft\\SystemCertificates\\Root\\Certificates"
                                 : L"SOFTWARE\\Microsoft\\SystemCertificates\\ROOT\\Certificates",
                          0, KEY_READ | KEY_WOW64_64KEY, &h) != ERROR_SUCCESS)
            continue;
        gelesen = true;
        HCERTSTORE speicher = CertOpenStore(CERT_STORE_PROV_SYSTEM_W, 0, 0, ort | CERT_STORE_READONLY_FLAG, L"ROOT");
        for (DWORD i = 0; i < 2000; ++i) {
            wchar_t abdruck[128];
            DWORD n = static_cast<DWORD>(std::size(abdruck));
            if (RegEnumKeyExW(h, i, abdruck, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            BYTE hash[20] = {};
            DWORD laenge = sizeof(hash);
            std::wstring name;
            if (speicher && CryptStringToBinaryW(abdruck, 0, CRYPT_STRING_HEXRAW, hash, &laenge, nullptr, nullptr)) {
                CRYPT_HASH_BLOB blob{laenge, hash};
                if (PCCERT_CONTEXT c = CertFindCertificateInStore(speicher, X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, 0,
                                                                  CERT_FIND_SHA1_HASH, &blob, nullptr)) {
                    wchar_t text[256] = {};
                    CertGetNameStringW(c, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, nullptr, text, 256);
                    name = text;
                    CertFreeCertificateContext(c);
                }
            }
            const std::wstring kurz = std::wstring(abdruck).substr(0, 8);
            r[std::wstring(nutzer ? L"Benutzer: " : L"Computer: ") + (name.empty() ? kurz : name + L" [" + kurz + L"]")] = {abdruck, L""};
        }
        if (speicher) CertCloseStore(speicher, 0);
        RegCloseKey(h);
    }
    if (!gelesen) return std::nullopt;
    return r;
}

namespace {

const wchar_t* const kKoeder[] = {L"Kontoauszüge.xlsx", L"Passwörter.docx", L"Urlaubsfoto.jpg", L"Vertrag.pdf"};
const char kKoederInhalt[] =
    "Dies ist ein Koeder von Duncan's Watchdog. Er enthaelt nichts Echtes.\r\n"
    "Wird er veraendert oder geloescht, schlaegt der Wachhund an.\r\n"
    "Abschalten: Wachhund > Einstellungen > Bewachter Knochen.\r\n";
constexpr DWORD kKoederLaenge = sizeof(kKoederInhalt) - 1;

// 0 = fehlt, 1 = unverändert, 2 = verändert, 3 = gerade nicht lesbar
int KoederStand(const std::wstring& pfad) {
    HANDLE h = CreateFileW(pfad.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD f = GetLastError();
        return f == ERROR_FILE_NOT_FOUND || f == ERROR_PATH_NOT_FOUND ? 0 : 3;
    }
    char b[kKoederLaenge + 1];
    DWORD n = 0;
    const bool ok = ReadFile(h, b, sizeof(b), &n, nullptr) != FALSE;
    CloseHandle(h);
    if (!ok) return 3;
    return n == kKoederLaenge && memcmp(b, kKoederInhalt, n) == 0 ? 1 : 2;
}

} // namespace

std::wstring KnochenOrdner() {
    PWSTR p = nullptr;
    std::wstring r;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &p))) r = std::wstring(p) + L"\\_Wachhund-Knochen";
    CoTaskMemFree(p);
    return r;
}

bool KnochenAuslegen() {
    const std::wstring ordner = KnochenOrdner();
    if (ordner.empty()) return false;
    if (!CreateDirectoryW(ordner.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    bool alles = true;
    for (const wchar_t* name : kKoeder) {
        const std::wstring pfad = ordner + L"\\" + name;
        // CREATE_NEW: vorhandene Dateien werden nie überschrieben
        HANDLE h = CreateFileW(pfad.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            alles = alles && KoederStand(pfad) == 1;
            continue;
        }
        DWORD n = 0;
        alles = WriteFile(h, kKoederInhalt, kKoederLaenge, &n, nullptr) && n == kKoederLaenge && alles;
        CloseHandle(h);
    }
    return alles;
}

void KnochenEinsammeln() {
    const std::wstring ordner = KnochenOrdner();
    if (ordner.empty()) return;
    for (const wchar_t* name : kKoeder) {
        const std::wstring pfad = ordner + L"\\" + name;
        if (KoederStand(pfad) == 1) DeleteFileW(pfad.c_str());
    }
    RemoveDirectoryW(ordner.c_str()); // klappt nur, wenn leer
}

std::wstring KnochenPruefen() {
    const std::wstring ordner = KnochenOrdner();
    if (ordner.empty()) return {};
    for (const wchar_t* name : kKoeder) {
        const int stand = KoederStand(ordner + L"\\" + name);
        if (stand == 0) return std::wstring(name) + L" wurde gelöscht oder umbenannt";
        if (stand == 2) return std::wstring(name) + L" wurde verändert";
    }
    return {};
}

// ---------------------------------------------------------------------------
// Geschützte Orte
// ---------------------------------------------------------------------------
namespace {

// Gehört das Objekt Windows bzw. den Administratoren, und darf dieser (normale) Benutzer es nicht verändern?
// Der Besitzer zählt mit: Wer eine Datei selbst angelegt hat, kann die Rechte so setzen, dass sie nur geschützt aussieht.
DWORD RechtePruefen(const std::wstring& pfad, DWORD schreibrechte, bool& geschuetzt) {
    geschuetzt = false;
    static const PSID trustedInstaller = [] {
        PSID s = nullptr;
        ConvertStringSidToSidW(L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464", &s);
        return s;
    }();
    static const HANDLE marke = [] {
        HANDLE prozess = nullptr, kopie = nullptr;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE | TOKEN_QUERY, &prozess)) {
            if (!DuplicateToken(prozess, SecurityImpersonation, &kopie)) kopie = nullptr;
            CloseHandle(prozess);
        }
        return kopie;
    }();
    PSID besitzer = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    const DWORD r = GetNamedSecurityInfoW(pfad.c_str(), SE_FILE_OBJECT,
                                          OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION,
                                          &besitzer, nullptr, nullptr, nullptr, &sd);
    if (r != ERROR_SUCCESS) return r;
    if (marke && besitzer &&
        (IsWellKnownSid(besitzer, WinLocalSystemSid) || IsWellKnownSid(besitzer, WinBuiltinAdministratorsSid) ||
         (trustedInstaller && EqualSid(besitzer, trustedInstaller)))) {
        GENERIC_MAPPING karte{FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS};
        PRIVILEGE_SET privilegien{};
        DWORD n = sizeof(privilegien), erlaubt = 0;
        BOOL ok = FALSE;
        if (AccessCheck(sd, marke, MAXIMUM_ALLOWED, &karte, &privilegien, &n, &erlaubt, &ok))
            geschuetzt = !ok || !(erlaubt & (schreibrechte | WRITE_DAC | WRITE_OWNER));
    }
    LocalFree(sd);
    return ERROR_SUCCESS;
}

} // namespace

bool GeschuetzterOrt(const std::wstring& pfad) {
    static std::mutex mutex;
    static std::unordered_set<std::wstring> bekannt; // nur "geschützt": das kann ein normales Programm nicht mehr ändern
    {
        std::lock_guard lock(mutex);
        if (bekannt.contains(pfad)) return true;
    }
    bool datei = false, ordner = false;
    const DWORD r = RechtePruefen(pfad, FILE_WRITE_DATA | FILE_APPEND_DATA, datei);
    if (r == ERROR_SUCCESS && !datei) return false;

    // Fehlt die Datei schon oder sind ihre Rechte nicht lesbar, entscheidet der nächste vorhandene Ordner darüber
    std::wstring o = OrdnerVon(pfad);
    while (o.size() > 3) {
        const DWORD f = RechtePruefen(o, FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY | FILE_DELETE_CHILD, ordner);
        if (f != ERROR_FILE_NOT_FOUND && f != ERROR_PATH_NOT_FOUND) break;
        o = OrdnerVon(o);
    }
    if (r != ERROR_SUCCESS) return ordner;
    if (ordner) { // Datei und Ordner geschützt: niemand kann sie unbemerkt austauschen
        std::lock_guard lock(mutex);
        if (bekannt.size() > 5000) bekannt.clear();
        bekannt.insert(pfad);
    }
    return true;
}

} // namespace wd
