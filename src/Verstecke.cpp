// Verstecke.cpp – RunOnce (Registry), Aufgabenplanung (COM) und Dienste (Registry), nur lesend
#include "Verstecke.h"
#include "Common.h"
#include "Json.h"
#include "Wachposten.h"

#include <taskschd.h>
#include <wbemidl.h>
#include <oleauto.h>

#include <vector>

namespace wd {

namespace {

std::wstring Umgebung(const std::wstring& s) {
    std::wstring buf(4096, L'\0');
    DWORD n = ExpandEnvironmentStringsW(s.c_str(), buf.data(), static_cast<DWORD>(buf.size()));
    if (n > buf.size()) { // sehr lange Befehle
        buf.resize(n);
        n = ExpandEnvironmentStringsW(s.c_str(), buf.data(), static_cast<DWORD>(buf.size()));
    }
    if (!n || n > buf.size()) return s;
    buf.resize(n - 1);
    return buf;
}

std::wstring RegText(HKEY h, const wchar_t* unter, const wchar_t* name) {
    constexpr DWORD art = RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND;
    wchar_t buf[2048] = {};
    DWORD n = sizeof(buf);
    LSTATUS s = RegGetValueW(h, unter, name, art, nullptr, buf, &n);
    if (s == ERROR_SUCCESS) return buf;
    // Überlange Befehle nie überspringen: genau so versteckt sich verschlüsselter PowerShell-Code
    std::wstring lang;
    for (int versuch = 0; s == ERROR_MORE_DATA && versuch < 4; ++versuch) {
        lang.assign(n / sizeof(wchar_t) + 2, L'\0');
        n = static_cast<DWORD>(lang.size() * sizeof(wchar_t));
        s = RegGetValueW(h, unter, name, art, nullptr, lang.data(), &n);
    }
    if (s != ERROR_SUCCESS) return {};
    lang.resize(wcsnlen(lang.c_str(), lang.size()));
    return lang;
}

void RunOnceLesen(VersteckStand& r, HKEY wurzel, REGSAM ansicht, const wchar_t* praefix) {
    HKEY h = nullptr;
    if (RegOpenKeyExW(wurzel, L"Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce", 0, KEY_READ | ansicht, &h) != ERROR_SUCCESS)
        return;
    for (DWORD i = 0;; ++i) {
        wchar_t name[16384]; // längster erlaubter Wertname: ein zu kurzer Puffer würde die Liste abbrechen
        DWORD n = static_cast<DWORD>(std::size(name));
        LSTATUS s = RegEnumValueW(h, i, name, &n, nullptr, nullptr, nullptr, nullptr);
        if (s != ERROR_SUCCESS) break;
        const std::wstring befehl = RegText(h, nullptr, name);
        if (!befehl.empty()) r[praefix + std::wstring(name)] = {befehl, ProgrammAusBefehl(befehl)};
    }
    RegCloseKey(h);
}

std::wstring DienstPfad(std::wstring p) {
    wchar_t win[MAX_PATH] = {};
    GetWindowsDirectoryW(win, MAX_PATH);
    if (BeginntMit(p, L"\\??\\")) p = p.substr(4);
    const std::wstring klein = Klein(p);
    if (BeginntMit(klein, L"\\systemroot\\")) return std::wstring(win) + p.substr(11);
    if (BeginntMit(klein, L"system32\\") || BeginntMit(klein, L"syswow64\\")) return std::wstring(win) + L"\\" + p;
    return ProgrammAusBefehl(p);
}

std::optional<VersteckStand> DiensteLesen() {
    HKEY dienste = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services", 0, KEY_READ, &dienste) != ERROR_SUCCESS)
        return std::nullopt;
    VersteckStand r;
    for (DWORD i = 0;; ++i) {
        wchar_t name[512];
        DWORD n = static_cast<DWORD>(std::size(name));
        if (RegEnumKeyExW(dienste, i, name, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
        DWORD typ = 0, groesse = sizeof(typ);
        if (RegGetValueW(dienste, name, L"Type", RRF_RT_REG_DWORD, nullptr, &typ, &groesse) != ERROR_SUCCESS) continue;
        // Nur echte Dienste und Treiber; Benutzer-Instanzen (0x80) ändern ihren Namen bei jeder Anmeldung
        if (!(typ & 0x33) || (typ & 0x80)) continue;
        std::wstring bild = RegText(dienste, name, L"ImagePath");
        if (bild.empty()) continue;
        std::wstring dll = RegText(dienste, (std::wstring(name) + L"\\Parameters").c_str(), L"ServiceDll");
        VersteckEintrag e;
        e.wert = dll.empty() ? bild : bild + L"  →  " + dll;
        e.ziel = DienstPfad(dll.empty() ? bild : dll);
        r[name] = std::move(e);
    }
    RegCloseKey(dienste);
    return r;
}

// Aktive Zeilen der hosts-Datei und die Proxy-Einstellungen des Benutzers
std::optional<VersteckStand> NetzLesen() {
    wchar_t pfad[MAX_PATH] = {};
    ExpandEnvironmentStringsW(L"%SystemRoot%\\System32\\drivers\\etc\\hosts", pfad, MAX_PATH);
    HANDLE f = CreateFileW(pfad, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    std::string inhalt;
    if (f != INVALID_HANDLE_VALUE) {
        char b[4096];
        DWORD n = 0;
        while (inhalt.size() < 4 * 1024 * 1024 && ReadFile(f, b, sizeof(b), &n, nullptr) && n) inhalt.append(b, n);
        CloseHandle(f);
    } else if (GetLastError() != ERROR_FILE_NOT_FOUND) {
        return std::nullopt;
    }
    VersteckStand r;
    size_t start = 0, anzahl = 0;
    while (start < inhalt.size() && anzahl < 500) {
        size_t ende = inhalt.find('\n', start);
        if (ende == std::string::npos) ende = inhalt.size();
        std::string zeile = inhalt.substr(start, ende - start);
        start = ende + 1;
        zeile = zeile.substr(0, zeile.find('#'));
        std::wstring text;
        for (wchar_t z : AusUtf8(zeile)) { // Leerraum vereinheitlichen
            const bool leer = z == L' ' || z == L'\t' || z == L'\r';
            if (!leer) text += z;
            else if (!text.empty() && text.back() != L' ') text += L' ';
        }
        while (!text.empty() && text.back() == L' ') text.pop_back();
        if (text.empty()) continue;
        r[L"hosts: " + text] = {text, pfad};
        ++anzahl;
    }

    const wchar_t* inet = L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings";
    DWORD an = 0, g = sizeof(an);
    RegGetValueW(HKEY_CURRENT_USER, inet, L"ProxyEnable", RRF_RT_REG_DWORD, nullptr, &an, &g);
    r[L"Proxy aktiv"] = {an ? L"ja" : L"nein", L""};
    r[L"Proxy-Server"] = {RegText(HKEY_CURRENT_USER, inet, L"ProxyServer"), L""};
    r[L"Proxy-Skript"] = {RegText(HKEY_CURRENT_USER, inet, L"AutoConfigURL"), L""};
    return r;
}

// Unterordner eines Ordners (nur Namen)
std::vector<std::wstring> Unterordner(const std::wstring& pfad) {
    std::vector<std::wstring> r;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((pfad + L"\\*").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return r;
    do {
        const std::wstring n = fd.cFileName;
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && n != L"." && n != L"..") r.push_back(n);
    } while (FindNextFileW(f, &fd));
    FindClose(f);
    return r;
}

// Erweiterungen von Chrome, Edge und Brave. Verglichen wird nur die ID, damit Updates still bleiben.
std::optional<VersteckStand> ErweiterungenLesen() {
    wchar_t lokal[MAX_PATH] = {};
    ExpandEnvironmentStringsW(L"%LOCALAPPDATA%", lokal, MAX_PATH);
    const struct { const wchar_t* name; const wchar_t* ordner; } browser[] = {
        {L"Chrome", L"\\Google\\Chrome\\User Data"},
        {L"Edge", L"\\Microsoft\\Edge\\User Data"},
        {L"Brave", L"\\BraveSoftware\\Brave-Browser\\User Data"},
    };
    VersteckStand r;
    for (const auto& b : browser) {
        const std::wstring basis = std::wstring(lokal) + b.ordner;
        for (const auto& profil : Unterordner(basis)) {
            const std::wstring erweiterungen = basis + L"\\" + profil + L"\\Extensions";
            for (const auto& id : Unterordner(erweiterungen)) {
                if (id.size() != 32) continue;
                const std::wstring ordner = erweiterungen + L"\\" + id;
                std::wstring name;
                for (const auto& version : Unterordner(ordner)) {
                    auto manifest = json::DateiLesen(ordner + L"\\" + version + L"\\manifest.json", nullptr, 1);
                    if (!manifest) continue;
                    const json::Wert* n = manifest->Finde(L"name");
                    if (n && !BeginntMit(n->AlsText(), L"__MSG_")) name = n->AlsText();
                }
                const std::wstring anzeige = std::wstring(b.name) + L" (" + profil + L"): " + (name.empty() ? id : name + L" [" + id.substr(0, 6) + L"]");
                r[anzeige] = {id, ordner};
            }
        }
    }
    return r;
}

// Tastaturen (auch getarnte USB-Sticks melden sich so) und USB-Speicher
std::optional<VersteckStand> GeraeteLesen() {
    VersteckStand r;
    UINT anzahl = 0;
    if (GetRawInputDeviceList(nullptr, &anzahl, sizeof(RAWINPUTDEVICELIST)) != 0) return std::nullopt;
    std::vector<RAWINPUTDEVICELIST> liste(anzahl + 8);
    anzahl = static_cast<UINT>(liste.size());
    const UINT n = GetRawInputDeviceList(liste.data(), &anzahl, sizeof(RAWINPUTDEVICELIST));
    if (n == static_cast<UINT>(-1)) return std::nullopt;
    for (UINT i = 0; i < n; ++i) {
        if (liste[i].dwType != RIM_TYPEKEYBOARD) continue;
        wchar_t name[512] = {};
        UINT laenge = 512;
        if (static_cast<int>(GetRawInputDeviceInfoW(liste[i].hDevice, RIDI_DEVICENAME, name, &laenge)) <= 0) continue;
        const std::wstring klein = Klein(name);
        const size_t vid = klein.find(L"vid_"), pid = klein.find(L"pid_");
        if (vid == std::wstring::npos || pid == std::wstring::npos) continue; // eingebaute und virtuelle Tastaturen
        const std::wstring kennung = klein.substr(vid, 8) + L" " + klein.substr(pid, 8);
        r[L"Tastatur " + kennung] = {kennung, L""};
    }
    HKEY usb = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Enum\\USBSTOR", 0, KEY_READ, &usb) == ERROR_SUCCESS) {
        for (DWORD i = 0;; ++i) {
            wchar_t name[256];
            DWORD l = 256;
            if (RegEnumKeyExW(usb, i, name, &l, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            r[L"USB-Speicher " + std::wstring(name)] = {name, L""};
        }
        RegCloseKey(usb);
    }
    return r;
}

// Kleiner RAII-Helfer für COM-Zeiger und BSTR
template <typename T> struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T* operator->() const { return p; }
};
struct Bstr {
    BSTR b = nullptr;
    Bstr() = default;
    explicit Bstr(const wchar_t* s) : b(SysAllocString(s)) {}
    ~Bstr() { SysFreeString(b); }
    std::wstring Text() const { return b ? std::wstring(b) : std::wstring(); }
};

void AufgabenOrdner(ITaskFolder* ordner, VersteckStand& r, int tiefe) {
    Com<IRegisteredTaskCollection> aufgaben;
    LONG anzahl = 0;
    if (SUCCEEDED(ordner->GetTasks(TASK_ENUM_HIDDEN, &aufgaben.p)) && SUCCEEDED(aufgaben->get_Count(&anzahl))) {
        for (LONG i = 1; i <= anzahl; ++i) {
            VARIANT index{};
            index.vt = VT_I4;
            index.lVal = i;
            Com<IRegisteredTask> aufgabe;
            Com<ITaskDefinition> definition;
            Com<IActionCollection> aktionen;
            Bstr pfad;
            LONG n = 0;
            if (FAILED(aufgaben->get_Item(index, &aufgabe.p)) || FAILED(aufgabe->get_Path(&pfad.b)) ||
                FAILED(aufgabe->get_Definition(&definition.p)) || FAILED(definition->get_Actions(&aktionen.p)) ||
                FAILED(aktionen->get_Count(&n)))
                continue;
            VersteckEintrag e;
            for (LONG a = 1; a <= n; ++a) {
                Com<IAction> aktion;
                Com<IExecAction> exec;
                if (FAILED(aktionen->get_Item(a, &aktion.p)) ||
                    FAILED(aktion->QueryInterface(IID_IExecAction, reinterpret_cast<void**>(&exec.p))))
                    continue;
                Bstr programm, argumente;
                exec->get_Path(&programm.b);
                exec->get_Arguments(&argumente.b);
                if (e.ziel.empty()) e.ziel = ProgrammAusBefehl(L"\"" + programm.Text() + L"\"");
                if (!e.wert.empty()) e.wert += L"  |  ";
                e.wert += programm.Text() + L" " + argumente.Text();
            }
            if (!e.wert.empty()) r[pfad.Text()] = std::move(e);
        }
    }
    if (tiefe > 8) return;
    Com<ITaskFolderCollection> unter;
    LONG u = 0;
    if (FAILED(ordner->GetFolders(0, &unter.p)) || FAILED(unter->get_Count(&u))) return;
    for (LONG i = 1; i <= u; ++i) {
        VARIANT index{};
        index.vt = VT_I4;
        index.lVal = i;
        Com<ITaskFolder> kind;
        if (SUCCEEDED(unter->get_Item(index, &kind.p))) AufgabenOrdner(kind.p, r, tiefe + 1);
    }
}

std::optional<VersteckStand> AufgabenLesen() {
    Com<ITaskService> dienst;
    if (FAILED(CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER, IID_ITaskService,
                                reinterpret_cast<void**>(&dienst.p))))
        return std::nullopt;
    VARIANT leer{};
    if (FAILED(dienst->Connect(leer, leer, leer, leer))) return std::nullopt;
    Com<ITaskFolder> wurzel;
    if (FAILED(dienst->GetFolder(Bstr(L"\\").b, &wurzel.p))) return std::nullopt;
    VersteckStand r;
    AufgabenOrdner(wurzel.p, r, 0);
    return r;
}

// Remotedesktop-Schalter und Netzwerkfreigaben
std::optional<VersteckStand> FernzugangLesen() {
    VersteckStand r;
    DWORD gesperrt = 1, g = sizeof(gesperrt);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Terminal Server", L"fDenyTSConnections",
                     RRF_RT_REG_DWORD, nullptr, &gesperrt, &g) != ERROR_SUCCESS)
        return std::nullopt;
    r[L"Remotedesktop"] = {gesperrt ? L"aus" : L"an", L""};

    HKEY h = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Services\\LanmanServer\\Shares", 0, KEY_READ, &h) !=
        ERROR_SUCCESS)
        return r;
    std::vector<wchar_t> daten(32768);
    for (DWORD i = 0; i < 500; ++i) {
        wchar_t name[512];
        DWORD n = static_cast<DWORD>(std::size(name));
        DWORD groesse = static_cast<DWORD>((daten.size() - 2) * sizeof(wchar_t)), typ = 0;
        const LSTATUS s = RegEnumValueW(h, i, name, &n, nullptr, &typ, reinterpret_cast<BYTE*>(daten.data()), &groesse);
        if (s == ERROR_NO_MORE_ITEMS) break;
        if (s != ERROR_SUCCESS || typ != REG_MULTI_SZ) continue;
        daten[groesse / sizeof(wchar_t)] = daten[groesse / sizeof(wchar_t) + 1] = 0;
        std::wstring ordner;
        for (const wchar_t* z = daten.data(); *z; z += wcslen(z) + 1)
            if (BeginntMit(z, L"Path=")) ordner = z + 5;
        r[L"Freigabe " + std::wstring(name)] = {ordner, L""};
    }
    RegCloseKey(h);
    return r;
}

// Image File Execution Options: ein „Debugger“ startet anstelle des aufgerufenen Programms
void KaperungenLesen(VersteckStand& r, const wchar_t* basis, const wchar_t* wertName, REGSAM ansicht, const wchar_t* zusatz) {
    HKEY h = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, basis, 0, KEY_READ | ansicht, &h) != ERROR_SUCCESS) return;
    for (DWORD i = 0;; ++i) {
        wchar_t name[512];
        DWORD n = static_cast<DWORD>(std::size(name));
        const LSTATUS s = RegEnumKeyExW(h, i, name, &n, nullptr, nullptr, nullptr, nullptr);
        if (s != ERROR_SUCCESS) break;
        const std::wstring befehl = RegText(h, name, wertName);
        if (!befehl.empty()) r[std::wstring(name) + zusatz] = {befehl, ProgrammAusBefehl(befehl)};
    }
    RegCloseKey(h);
}

std::optional<VersteckStand> ProgrammstartsLesen() {
    const wchar_t* ifeo = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Image File Execution Options";
    const wchar_t* ende = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\SilentProcessExit";
    VersteckStand r;
    KaperungenLesen(r, ifeo, L"Debugger", KEY_WOW64_64KEY, L"");
    KaperungenLesen(r, ifeo, L"Debugger", KEY_WOW64_32KEY, L" (32-Bit)");
    KaperungenLesen(r, ende, L"MonitorProcess", KEY_WOW64_64KEY, L" (beim Beenden)");
    return r;
}

std::wstring WmiText(IWbemClassObject* objekt, const wchar_t* feld) {
    VARIANT v;
    VariantInit(&v);
    std::wstring r;
    if (SUCCEEDED(objekt->Get(feld, 0, &v, nullptr, nullptr)) && v.vt == VT_BSTR && v.bstrVal) r = v.bstrVal;
    VariantClear(&v);
    return r;
}

// WMI-Ereignisverbraucher in root\subscription: startet Programme, ohne irgendwo im Autostart zu stehen
std::optional<VersteckStand> WmiLesen() {
    Com<IWbemLocator> sucher;
    if (FAILED(CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_IWbemLocator,
                                reinterpret_cast<void**>(&sucher.p))))
        return std::nullopt;
    Com<IWbemServices> dienst;
    if (FAILED(sucher->ConnectServer(Bstr(L"ROOT\\subscription").b, nullptr, nullptr, nullptr, WBEM_FLAG_CONNECT_USE_MAX_WAIT,
                                     nullptr, nullptr, &dienst.p)))
        return std::nullopt;
    if (FAILED(CoSetProxyBlanket(dienst.p, RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                                 RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE)))
        return std::nullopt;
    Com<IEnumWbemClassObject> liste;
    if (FAILED(dienst->CreateInstanceEnum(Bstr(L"__EventConsumer").b, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY,
                                          nullptr, &liste.p)))
        return std::nullopt;
    VersteckStand r;
    for (;;) {
        Com<IWbemClassObject> objekt;
        ULONG anzahl = 0;
        const HRESULT hr = liste->Next(5000, 1, &objekt.p, &anzahl);
        if (hr == WBEM_S_FALSE) break;
        if (hr != WBEM_S_NO_ERROR || !anzahl) return std::nullopt; // unvollständig: lieber nicht vergleichen
        const std::wstring klasse = WmiText(objekt.p, L"__CLASS");
        std::wstring befehl = WmiText(objekt.p, L"CommandLineTemplate");
        const std::wstring programm = WmiText(objekt.p, L"ExecutablePath");
        if (befehl.empty()) befehl = programm;
        if (befehl.empty()) befehl = WmiText(objekt.p, L"ScriptFileName");
        const std::wstring ziel = befehl.empty() ? std::wstring() : ProgrammAusBefehl(programm.empty() ? befehl : L"\"" + programm + L"\"");
        if (befehl.empty()) befehl = WmiText(objekt.p, L"ScriptText");
        r[klasse + L" „" + WmiText(objekt.p, L"Name") + L"“"] = {befehl.empty() ? klasse : befehl, ziel};
    }
    return r;
}

} // namespace

std::wstring ProgrammAusBefehl(const std::wstring& befehl) {
    std::wstring b = Umgebung(befehl);
    size_t start = b.find_first_not_of(L" \t");
    if (start == std::wstring::npos) return {};
    b = b.substr(start);
    if (b[0] == L'"') {
        size_t ende = b.find(L'"', 1);
        return b.substr(1, ende == std::wstring::npos ? std::wstring::npos : ende - 1);
    }
    const std::wstring klein = Klein(b);
    for (const wchar_t* endung : {L".exe", L".com", L".bat", L".cmd", L".vbs", L".js", L".ps1", L".scr", L".sys", L".dll"}) {
        size_t p = klein.find(endung);
        if (p != std::wstring::npos) return b.substr(0, p + wcslen(endung));
    }
    return b.substr(0, b.find(L' '));
}

std::optional<VersteckStand> VersteckLesen(Versteck v) {
    switch (v) {
    case Versteck::Aufgaben: return AufgabenLesen();
    case Versteck::Dienste:  return DiensteLesen();
    case Versteck::Netzeinstellungen: return NetzLesen();
    case Versteck::Erweiterungen: return ErweiterungenLesen();
    case Versteck::Geraete: return GeraeteLesen();
    case Versteck::Konten: return KontenLesen();
    case Versteck::Zertifikate: return ZertifikateLesen();
    case Versteck::Schutz: return SchutzLesen();
    case Versteck::Fernzugang: return FernzugangLesen();
    case Versteck::Programmstarts: return ProgrammstartsLesen();
    case Versteck::Wmi: return WmiLesen();
    default: {
        VersteckStand r;
        RunOnceLesen(r, HKEY_CURRENT_USER, 0, L"HKCU: ");
        RunOnceLesen(r, HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY, L"HKLM: ");
        RunOnceLesen(r, HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY, L"HKLM 32-Bit: ");
        return r;
    }
    }
}

} // namespace wd
