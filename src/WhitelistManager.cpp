// WhitelistManager.cpp – JSON-Speicherung der Rudel-Whitelist und der Einstellungen
#include "WhitelistManager.h"
#include "Common.h"
#include "Hash.h"
#include "WatchdogEngine.h"
#include "Json.h"
#include "Log.h"

#include <algorithm>
#include <mutex>

namespace wd {

namespace {
constexpr wchar_t kRunSchluessel[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

// Steam-Ordner aus der Registry (nur als Vorschlag beim allerersten Start)
std::wstring SteamOrdnerFinden() {
    wchar_t buf[MAX_PATH] = {};
    DWORD groesse = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, buf, &groesse) != ERROR_SUCCESS)
        return {};
    std::wstring p = buf;
    std::replace(p.begin(), p.end(), L'/', L'\\');
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) return {};
    return p;
}

void ListeLesen(const json::Wert& wurzel, const wchar_t* schluessel, std::vector<std::wstring>& ziel) {
    if (const json::Wert* l = wurzel.Finde(schluessel); l && l->IstListe())
        for (const auto& e : l->Elemente())
            if (e.typ() == json::Wert::Typ::Text && !e.AlsText().empty()) ziel.push_back(e.AlsText());
}
} // namespace

WhitelistManager::WhitelistManager() {
    m_whitelistPfad = DatenOrdner() + L"\\whitelist.json";
    m_settingsPfad  = DatenOrdner() + L"\\settings.json";
    m_siegelPfad    = DatenOrdner() + L"\\pruefsummen.json";
    std::lock_guard lock(m_siegelMutex);
    SiegelLesen(25);
}

void WhitelistManager::SiegelLesen(int versuche) const {
    json::Lesestatus s;
    const auto w = json::DateiLesen(m_siegelPfad, &s, versuche);
    m_siegelGesperrt = s == json::Lesestatus::Gesperrt;
    if (s == json::Lesestatus::Defekt) {
        json::DefektSichern(m_siegelPfad);
        log::Fehler(L"pruefsummen.json ist beschädigt – eine Kopie liegt als pruefsummen.json.defekt daneben.");
    }
    if (!w || !w->IstObjekt()) return;
    for (const auto& [pfad, o] : w->Eintraege()) {
        const json::Wert* sha = o.Finde(L"sha256");
        const json::Wert* h = o.Finde(L"herausgeber");
        if (sha) m_siegel.try_emplace(Klein(LangerPfad(pfad)), Siegel{sha->AlsText(), h ? h->AlsText() : std::wstring()});
    }
}

std::wstring WhitelistManager::OrdnerNormalisieren(const std::wstring& ordner) {
    std::wstring n = ordner;
    std::replace(n.begin(), n.end(), L'/', L'\\');
    n = Klein(LangerPfad(n));
    while (n.size() > 3 && n.back() == L'\\') n.pop_back();
    return n;
}

int WhitelistManager::WhitelistLesen(int versuche) {
    json::Lesestatus s;
    const auto w = json::DateiLesen(m_whitelistPfad, &s, versuche);
    m_listeGesperrt = s == json::Lesestatus::Gesperrt;
    if (w && !w->IstObjekt()) s = json::Lesestatus::Defekt;
    if (s != json::Lesestatus::Ok) return static_cast<int>(s);
    std::vector<std::wstring> ordner, programme;
    ListeLesen(*w, L"vertrauenswuerdigeOrdner", ordner);
    ListeLesen(*w, L"vertrauenswuerdigeProgramme", programme);
    std::vector<std::wstring> herausgeber;
    ListeLesen(*w, L"vertrauenswuerdigeHerausgeber", herausgeber);
    for (const auto& h : herausgeber)
        if (HerausgeberErlaubt(h) && std::find(m_herausgeber.begin(), m_herausgeber.end(), h) == m_herausgeber.end())
            m_herausgeber.push_back(h);
    auto ergaenzen = [](std::vector<std::wstring>& liste, std::vector<std::wstring>& norm, const std::wstring& e, std::wstring n) {
        if (std::find(norm.begin(), norm.end(), n) != norm.end()) return;
        liste.push_back(e);
        norm.push_back(std::move(n));
    };
    for (const auto& o : ordner) ergaenzen(m_ordner, m_ordnerNorm, o, OrdnerNormalisieren(o));
    for (const auto& p : programme) ergaenzen(m_programme, m_programmeNorm, p, Klein(LangerPfad(p)));
    return static_cast<int>(s);
}

int WhitelistManager::EinstellungenLesen(int versuche) {
    json::Lesestatus status;
    const auto s = json::DateiLesen(m_settingsPfad, &status, versuche);
    m_einstellungenGesperrt = status == json::Lesestatus::Gesperrt;
    if (m_einstellungenGesperrt) { // bisherige Werte behalten
        m_einstellungen.mitWindowsStarten = MitWindowsStartenAktiv();
        return static_cast<int>(status);
    }
    Einstellungen e;
    if (s && s->IstObjekt()) {
        auto b = [&](const wchar_t* k, bool standard) {
            const json::Wert* v = s->Finde(k);
            return v ? v->AlsBool(standard) : standard;
        };
        e.autostartWaechter  = b(L"autostartWaechter", true);
        e.prozessSpuerhund   = b(L"prozessSpuerhund", true);
        e.netzwerkWaechter   = b(L"netzwerkWaechter", true);
        e.pausiert           = b(L"pausiert", false);
        if (const json::Wert* v = s->Finde(L"pauseBis")) e.pauseBis = static_cast<long long>(std::clamp(v->AlsZahl(), 0.0, 1e12));
        e.benachrichtigungen = b(L"benachrichtigungen", true);
        e.einrichtungErledigt = b(L"einrichtungErledigt", false);
        e.updateHinweis      = b(L"updateHinweis", false);
        e.spielmodus         = b(L"spielmodus", true);
        e.knochen            = b(L"knochen", false);
        e.entwicklermodus    = b(L"entwicklermodus", false);
        e.zwischenablage     = b(L"zwischenablage", true);
        e.rundgangGezeigt    = b(L"rundgangGezeigt", false);
        if (const json::Wert* v = s->Finde(L"hundeName")) e.hundeName = v->AlsText().substr(0, 20);
        if (const json::Wert* v = s->Finde(L"rasse")) e.rasse = static_cast<int>(v->AlsZahl());
        if (const json::Wert* v = s->Finde(L"fell")) e.fell = static_cast<int>(v->AlsZahl());
    } else if (status != json::Lesestatus::Fehlt) {
        json::DefektSichern(m_settingsPfad);
        log::Fehler(L"settings.json ist beschädigt – es gelten die Standardwerte. Eine Kopie liegt als settings.json.defekt daneben.");
        status = json::Lesestatus::Defekt;
    }
    // "Mit Windows starten" spiegelt immer den echten Registry-Zustand wider
    e.mitWindowsStarten = MitWindowsStartenAktiv();
    m_einstellungen = e;
    return static_cast<int>(status);
}

void WhitelistManager::Laden() {
    m_beimStartGeaendert = VonAussenGeaendert();
    std::unique_lock lock(m_mutex);
    m_ordner.clear(); m_ordnerNorm.clear();
    m_programme.clear(); m_programmeNorm.clear();
    m_herausgeber.clear();

    switch (static_cast<json::Lesestatus>(WhitelistLesen(25))) {
    case json::Lesestatus::Ok:
        break;
    case json::Lesestatus::Gesperrt:
        log::Warnung(L"whitelist.json ist gerade gesperrt – sie wird nachgeladen, sobald sie frei ist.");
        break;
    case json::Lesestatus::Fehlt: // Erster Start: Steam vorschlagen, falls vorhanden
        if (auto steam = SteamOrdnerFinden(); !steam.empty()) {
            m_ordner.push_back(steam);
            m_ordnerNorm.push_back(OrdnerNormalisieren(steam));
        }
        log::Info(L"Neue whitelist.json angelegt.");
        WhitelistSpeichern();
        break;
    case json::Lesestatus::Defekt:
        json::DefektSichern(m_whitelistPfad);
        log::Fehler(L"whitelist.json ist beschädigt – es wird mit einer leeren Whitelist gestartet. "
                    L"Eine Kopie liegt als whitelist.json.defekt daneben.");
        WhitelistSpeichern();
        break;
    }
    if (static_cast<json::Lesestatus>(EinstellungenLesen(25)) == json::Lesestatus::Gesperrt)
        log::Warnung(L"settings.json ist gerade gesperrt – sie wird nachgeladen, sobald sie frei ist.");
    EinstellungenSpeichern();
}

bool WhitelistManager::Nachladen() {
    std::unique_lock lock(m_mutex);
    bool geaendert = false;
    if (m_listeGesperrt && static_cast<json::Lesestatus>(WhitelistLesen(1)) == json::Lesestatus::Ok) {
        log::Info(L"whitelist.json nachgeladen.");
        WhitelistSpeichern(); // Einträge sichern, die während der Sperre dazukamen
        geaendert = true;
    }
    if (m_einstellungenGesperrt && static_cast<json::Lesestatus>(EinstellungenLesen(1)) == json::Lesestatus::Ok) {
        log::Info(L"settings.json nachgeladen.");
        geaendert = true;
    }
    return geaendert;
}

bool WhitelistManager::IstVertraut(const std::wstring& exePfad) const {
    if (exePfad.empty()) return false;
    const std::wstring p = Klein(LangerPfad(exePfad));
    bool einzeln = false;
    {
        std::shared_lock lock(m_mutex);
        for (const auto& o : m_ordnerNorm) {
            if (o.empty()) continue;
            if (BeginntMit(p, o) && (p.size() == o.size() || p[o.size()] == L'\\' || o.back() == L'\\'))
                return true;
        }
        einzeln = std::find(m_programmeNorm.begin(), m_programmeNorm.end(), p) != m_programmeNorm.end();
    }
    return einzeln && SiegelPruefen(exePfad, p) == Siegelstand::Ok;
}

bool WhitelistManager::IstVeraendert(const std::wstring& exePfad) const {
    const std::wstring p = Klein(LangerPfad(exePfad));
    {
        std::shared_lock lock(m_mutex);
        if (std::find(m_programmeNorm.begin(), m_programmeNorm.end(), p) == m_programmeNorm.end()) return false;
    }
    // Über einen vertrauten Ordner gedeckt oder gerade nicht lesbar = nicht "verändert"
    return !IstVertraut(exePfad) && SiegelPruefen(exePfad, p) == Siegelstand::Veraendert;
}

WhitelistManager::Siegelstand WhitelistManager::SiegelPruefen(const std::wstring& pfad, const std::wstring& norm) const {
    // Änderungszeit des Dateisystems (ChangeTime) lässt sich schwerer fälschen als das Dateidatum
    HANDLE h = CreateFileW(pfad.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { // Datei fehlt: es kann nichts ausgeführt werden
        const DWORD f = GetLastError();
        return f == ERROR_FILE_NOT_FOUND || f == ERROR_PATH_NOT_FOUND ? Siegelstand::Ok : Siegelstand::Unlesbar;
    }
    FILE_BASIC_INFO info{};
    LARGE_INTEGER groesse{};
    GetFileInformationByHandleEx(h, FileBasicInfo, &info, sizeof(info));
    GetFileSizeEx(h, &groesse);
    CloseHandle(h);
    const std::wstring stand = std::to_wstring(info.ChangeTime.QuadPart) + L"-" + std::to_wstring(groesse.QuadPart);

    std::lock_guard lock(m_siegelMutex);
    if (m_siegelGesperrt) SiegelLesen(1);
    if (m_siegelGesperrt) return Siegelstand::Unlesbar; // sonst würde ein veränderter Inhalt neu versiegelt
    if (auto it = m_pruefCache.find(norm); it != m_pruefCache.end() && it->second.first == stand)
        return it->second.second ? Siegelstand::Ok : Siegelstand::Veraendert;
    const std::wstring sha = Sha256(pfad);
    if (sha.empty()) return Siegelstand::Unlesbar;
    bool ok = true;
    auto it = m_siegel.find(norm);
    if (it == m_siegel.end() || it->second.sha != sha) {
        const SignaturInfo sig = WatchdogEngine::SignaturPruefen(pfad);
        if (it != m_siegel.end() && sig.status == SignaturStatus::Unbekannt) return Siegelstand::Unlesbar; // später noch einmal
        // Erstes Siegel, oder ein Update desselben Herausgebers: neu versiegeln
        if (it == m_siegel.end() || (sig.IstSigniert() && !it->second.herausgeber.empty() && sig.herausgeber == it->second.herausgeber)) {
            m_siegel[norm] = {sha, sig.IstSigniert() ? sig.herausgeber : std::wstring()};
            SiegelSpeichern();
        } else {
            ok = false;
        }
    }
    m_pruefCache[norm] = {stand, ok};
    return ok ? Siegelstand::Ok : Siegelstand::Veraendert;
}

void WhitelistManager::SiegelSpeichern() const {
    json::Wert w = json::Wert::Objekt();
    for (const auto& [pfad, s] : m_siegel) {
        json::Wert o = json::Wert::Objekt();
        o.Setzen(L"sha256", json::Wert::Text(s.sha));
        o.Setzen(L"herausgeber", json::Wert::Text(s.herausgeber));
        w.Setzen(pfad, std::move(o));
    }
    if (!json::DateiSchreiben(m_siegelPfad, w)) log::Fehler(L"pruefsummen.json konnte nicht gespeichert werden.");
    else Versiegeln(m_siegelPfad);
}

bool WhitelistManager::OrdnerHinzufuegen(const std::wstring& ordner) {
    if (ordner.empty()) return false;
    std::unique_lock lock(m_mutex);
    std::wstring n = OrdnerNormalisieren(ordner);
    if (std::find(m_ordnerNorm.begin(), m_ordnerNorm.end(), n) != m_ordnerNorm.end()) return false;
    m_ordner.push_back(ordner);
    m_ordnerNorm.push_back(n);
    WhitelistSpeichern();
    log::Info(L"Whitelist: Ordner hinzugefügt – " + ordner);
    return true;
}

bool WhitelistManager::ProgrammHinzufuegen(const std::wstring& exePfad) {
    if (exePfad.empty()) return false;
    std::wstring n = Klein(LangerPfad(exePfad));
    {   // Erneutes Vertrauen versiegelt den jetzigen Inhalt
        std::lock_guard siegel(m_siegelMutex);
        m_siegel.erase(n);
        m_pruefCache.erase(n);
    }
    SiegelPruefen(exePfad, n);
    std::unique_lock lock(m_mutex);
    if (std::find(m_programmeNorm.begin(), m_programmeNorm.end(), n) != m_programmeNorm.end()) return false;
    m_programme.push_back(exePfad);
    m_programmeNorm.push_back(n);
    WhitelistSpeichern();
    log::Info(L"Whitelist: Programm hinzugefügt – " + exePfad);
    return true;
}

// Microsoft signiert auch die Werkzeuge, die Angreifer am liebsten missbrauchen; SignPath signiert für viele fremde Projekte.
bool WhitelistManager::HerausgeberErlaubt(const std::wstring& name) {
    const std::wstring n = Klein(name);
    return !n.empty() && !BeginntMit(n, L"microsoft") && !BeginntMit(n, L"signpath");
}

bool WhitelistManager::HerausgeberHinzufuegen(const std::wstring& name) {
    if (!HerausgeberErlaubt(name)) return false;
    std::unique_lock lock(m_mutex);
    if (std::find(m_herausgeber.begin(), m_herausgeber.end(), name) != m_herausgeber.end()) return false;
    m_herausgeber.push_back(name);
    WhitelistSpeichern();
    log::Info(L"Whitelist: Hersteller hinzugefügt – " + name);
    return true;
}

bool WhitelistManager::HerausgeberVertraut(const std::wstring& exePfad, const SignaturInfo& signatur) const {
    if (exePfad.empty() || !signatur.IstSigniert() || signatur.herausgeber.empty()) return false;
    {
        std::shared_lock lock(m_mutex);
        if (std::find(m_herausgeber.begin(), m_herausgeber.end(), signatur.herausgeber) == m_herausgeber.end()) return false;
    }
    // Wer beliebige Skripte ausführt, sagt mit seiner Signatur nichts darüber, was er gerade tut
    const std::wstring name = Klein(DateiName(exePfad));
    for (const wchar_t* k : {L"cmd.exe", L"powershell.exe", L"pwsh.exe", L"bash.exe", L"sh.exe", L"python.exe", L"python3.exe",
                             L"pythonw.exe", L"py.exe", L"pyw.exe", L"node.exe", L"electron.exe", L"wscript.exe", L"cscript.exe",
                             L"mshta.exe", L"java.exe", L"javaw.exe", L"ruby.exe", L"perl.exe", L"php.exe", L"deno.exe", L"bun.exe"})
        if (name == k) return false;
    return !BeginntMit(name, L"autohotkey") && !BeginntMit(name, L"autoit");
}

std::vector<std::wstring> WhitelistManager::Herausgeber() const {
    std::shared_lock lock(m_mutex);
    return m_herausgeber;
}

bool WhitelistManager::Entfernen(const std::wstring& eintrag) {
    std::unique_lock lock(m_mutex);
    bool entfernt = false;
    for (size_t i = 0; i < m_ordner.size(); ++i)
        if (m_ordner[i] == eintrag) {
            m_ordner.erase(m_ordner.begin() + static_cast<ptrdiff_t>(i));
            m_ordnerNorm.erase(m_ordnerNorm.begin() + static_cast<ptrdiff_t>(i));
            entfernt = true;
            break;
        }
    if (!entfernt)
        for (size_t i = 0; i < m_programme.size(); ++i)
            if (m_programme[i] == eintrag) {
                m_programme.erase(m_programme.begin() + static_cast<ptrdiff_t>(i));
                m_programmeNorm.erase(m_programmeNorm.begin() + static_cast<ptrdiff_t>(i));
                entfernt = true;
                break;
            }
    if (!entfernt) entfernt = std::erase(m_herausgeber, eintrag) > 0;
    if (entfernt) {
        WhitelistSpeichern();
        log::Info(L"Whitelist: Eintrag entfernt – " + eintrag);
    }
    return entfernt;
}

std::vector<std::wstring> WhitelistManager::Ordner() const {
    std::shared_lock lock(m_mutex);
    return m_ordner;
}

std::vector<std::wstring> WhitelistManager::Programme() const {
    std::shared_lock lock(m_mutex);
    return m_programme;
}

namespace {
constexpr wchar_t kSiegelSchluessel[] = L"Software\\DuncansWatchdog\\Siegel";
} // namespace

// Das Siegel liegt in der Registry, getrennt vom Datenordner. Es entlarvt unbedachte oder plumpe
// Eingriffe – ein gezielter Angreifer mit denselben Rechten könnte auch das Siegel fälschen.
void WhitelistManager::Versiegeln(const std::wstring& datei) const {
    const std::wstring sha = Sha256(datei);
    if (sha.empty()) return;
    RegSetKeyValueW(HKEY_CURRENT_USER, kSiegelSchluessel, Klein(datei).c_str(), REG_SZ, sha.c_str(),
                    static_cast<DWORD>((sha.size() + 1) * sizeof(wchar_t)));
}

std::wstring WhitelistManager::VonAussenGeaendert() const {
    std::shared_lock lock(m_mutex);
    std::lock_guard siegel(m_siegelMutex);
    for (const std::wstring& datei : {m_whitelistPfad, m_siegelPfad}) {
        const std::wstring jetzt = Sha256(datei);
        if (jetzt.empty()) continue;
        wchar_t alt[80] = {};
        DWORD n = sizeof(alt);
        const bool bekannt = RegGetValueW(HKEY_CURRENT_USER, kSiegelSchluessel, Klein(datei).c_str(), RRF_RT_REG_SZ, nullptr, alt, &n) ==
                             ERROR_SUCCESS;
        if (bekannt && jetzt == alt) continue;
        Versiegeln(datei);
        if (bekannt) return datei;
    }
    return {};
}

Einstellungen WhitelistManager::HoleEinstellungen() const {
    std::shared_lock lock(m_mutex);
    return m_einstellungen;
}

void WhitelistManager::SetzeEinstellungen(const Einstellungen& e) {
    std::unique_lock lock(m_mutex);
    m_einstellungen = e;
    EinstellungenSpeichern();
}

void WhitelistManager::WhitelistSpeichern() {
    // War die Datei beim Start gesperrt, zuerst ihren Inhalt dazuholen: sonst gingen alle alten Einträge verloren
    if (m_listeGesperrt && static_cast<json::Lesestatus>(WhitelistLesen(5)) == json::Lesestatus::Gesperrt) {
        log::Fehler(L"whitelist.json ist noch gesperrt – der neue Eintrag gilt vorerst nur bis zum Beenden.");
        return;
    }
    json::Wert w = json::Wert::Objekt();
    json::Wert ordner = json::Wert::Liste();
    for (const auto& o : m_ordner) ordner.Anhaengen(json::Wert::Text(o));
    json::Wert programme = json::Wert::Liste();
    for (const auto& p : m_programme) programme.Anhaengen(json::Wert::Text(p));
    w.Setzen(L"vertrauenswuerdigeOrdner", std::move(ordner));
    w.Setzen(L"vertrauenswuerdigeProgramme", std::move(programme));
    json::Wert herausgeber = json::Wert::Liste();
    for (const auto& h : m_herausgeber) herausgeber.Anhaengen(json::Wert::Text(h));
    w.Setzen(L"vertrauenswuerdigeHerausgeber", std::move(herausgeber));
    if (!json::DateiSchreiben(m_whitelistPfad, w))
        log::Fehler(L"whitelist.json konnte nicht gespeichert werden.");
    else
        Versiegeln(m_whitelistPfad);
}

void WhitelistManager::EinstellungenSpeichern() const {
    if (m_einstellungenGesperrt) return; // noch nicht gelesen: nicht mit Standardwerten überschreiben
    json::Wert s = json::Wert::Objekt();
    s.Setzen(L"autostartWaechter", json::Wert::Bool(m_einstellungen.autostartWaechter));
    s.Setzen(L"prozessSpuerhund", json::Wert::Bool(m_einstellungen.prozessSpuerhund));
    s.Setzen(L"netzwerkWaechter", json::Wert::Bool(m_einstellungen.netzwerkWaechter));
    s.Setzen(L"pausiert", json::Wert::Bool(m_einstellungen.pausiert));
    s.Setzen(L"pauseBis", json::Wert::Zahl(static_cast<double>(m_einstellungen.pauseBis)));
    s.Setzen(L"mitWindowsStarten", json::Wert::Bool(m_einstellungen.mitWindowsStarten));
    s.Setzen(L"benachrichtigungen", json::Wert::Bool(m_einstellungen.benachrichtigungen));
    s.Setzen(L"einrichtungErledigt", json::Wert::Bool(m_einstellungen.einrichtungErledigt));
    s.Setzen(L"updateHinweis", json::Wert::Bool(m_einstellungen.updateHinweis));
    s.Setzen(L"spielmodus", json::Wert::Bool(m_einstellungen.spielmodus));
    s.Setzen(L"knochen", json::Wert::Bool(m_einstellungen.knochen));
    s.Setzen(L"entwicklermodus", json::Wert::Bool(m_einstellungen.entwicklermodus));
    s.Setzen(L"zwischenablage", json::Wert::Bool(m_einstellungen.zwischenablage));
    s.Setzen(L"rundgangGezeigt", json::Wert::Bool(m_einstellungen.rundgangGezeigt));
    s.Setzen(L"hundeName", json::Wert::Text(m_einstellungen.hundeName));
    s.Setzen(L"rasse", json::Wert::Zahl(m_einstellungen.rasse));
    s.Setzen(L"fell", json::Wert::Zahl(m_einstellungen.fell));
    if (!json::DateiSchreiben(m_settingsPfad, s))
        log::Fehler(L"settings.json konnte nicht gespeichert werden.");
}

bool WhitelistManager::MitWindowsStartenAnwenden(bool aktiv) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunSchluessel, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return false;
    LSTATUS r;
    if (aktiv) {
        std::wstring befehl = L"\"" + EigenerExePfad() + L"\" --tray";
        r = RegSetValueExW(key, kAutostartName, 0, REG_SZ, reinterpret_cast<const BYTE*>(befehl.c_str()),
                           static_cast<DWORD>((befehl.size() + 1) * sizeof(wchar_t)));
    } else {
        r = RegDeleteValueW(key, kAutostartName);
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

bool WhitelistManager::MitWindowsStartenAktiv() {
    wchar_t buf[2048] = {};
    DWORD groesse = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, kRunSchluessel, kAutostartName, RRF_RT_REG_SZ, nullptr, buf, &groesse) != ERROR_SUCCESS)
        return false;
    return Enthaelt(Klein(buf), Klein(EigenerExePfad()));
}

} // namespace wd
