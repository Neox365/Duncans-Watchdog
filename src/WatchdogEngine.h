// WatchdogEngine.h – die drei Hintergrund-Sensoren des Wachhunds
//
//   1. Revier- & Autostart-Wächter  (RegNotifyChangeKeyValue + ReadDirectoryChangesW)
//   2. Prozess- & Signatur-Spürhund (Toolhelp-Snapshot im 500-ms-Takt, PID-Diffing, WinVerifyTrust)
//   3. Netzwerk-Wächter              (GetExtendedTcpTable, IPv4 + IPv6)
//
// Alle Sensoren laufen in eigenen std::jthreads und warten auf Win32-Events, damit die
// CPU-Last im Leerlauf praktisch null bleibt. Funde werden in einer thread-sicheren
// Warteschlange gesammelt; das Fenster wird per PostMessage benachrichtigt.
#pragma once

#include <windows.h>

#include "Herkunft.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace wd {

class WhitelistManager;

enum class Kategorie { System, Autostart, Prozess, Netzwerk, Geraet };
enum class Schwere { Info, Warnung, Alarm };
enum class SignaturStatus { Unbekannt, Signiert, Unsigniert, Ungueltig };
enum class Sensor { Autostart = 0, Prozess = 1, Netzwerk = 2 };

struct SignaturInfo {
    SignaturStatus status = SignaturStatus::Unbekannt;
    std::wstring herausgeber; // z. B. "Microsoft Corporation"
    bool IstSigniert() const { return status == SignaturStatus::Signiert; }
};

// Ein Fund des Wachhunds (eine Karte im Alarm-Log)
struct Ereignis {
    uint64_t id = 0;
    SYSTEMTIME zeit{};
    Kategorie kategorie = Kategorie::System;
    Schwere schwere = Schwere::Info;
    std::wstring titel;   // Kurzbeschreibung
    std::wstring detail;  // Zusätzliche Erklärung (Ort, Grund, Ziel-IP …)
    std::wstring pfad;    // Betroffene Datei (.exe)
    DWORD pid = 0;        // Laufender Prozess (0 = keiner)
    SignaturInfo signatur;
    bool vertraut = false; // vom Nutzer nachträglich als vertrauenswürdig markiert
    std::wstring eltern;   // Programm, das den Prozess gestartet hat
    std::wstring ursache;  // Warum lief es? (Klartext)
    std::wstring kette;    // Startkette
    int autostartOrt = -1;      // 0 HKCU, 1 HKLM, 2 HKLM 32-Bit, 3 Benutzer-Ordner, 4 gemeinsamer Ordner
    std::wstring autostartName; // Name des Registry-Werts bzw. der Datei
    std::wstring gruppe;   // gleicher Inhalt an wechselnden Orten: wird zu einem Fund zusammengefasst
    int anzahl = 1;        // so oft gemeldet
    int auch = -1;         // zweite Kategorie desselben Programms (etwa Prozess und Netzwerk), -1 = keine
    bool nurBefehl = false; // auffällig ist der Befehl, nicht das Programm: Vertrauen oder Wegsperren wäre falsch
    std::wstring befehl;    // Befehlszeile dazu (wird nie auf die Festplatte geschrieben)
    bool dringend = true;  // false: darf gebündelt gemeldet werden statt sofort
};

struct NetzVerbindung {
    std::wstring zielIp;
    uint16_t zielPort = 0;
    uint16_t lokalerPort = 0;
};

// Ein Programm mit mindestens einer externen, ausgehenden TCP-Verbindung
struct NetzProzess {
    DWORD pid = 0;
    std::wstring name;
    std::wstring pfad;
    SignaturInfo signatur;
    bool vertraut = false; // Whitelist oder Windows-Systempfad
    std::vector<NetzVerbindung> verbindungen;

    // Unsigniert oder ungültig signiert und nicht vertrauenswürdig
    bool IstAuffaellig() const {
        return !vertraut && (signatur.status == SignaturStatus::Unsigniert || signatur.status == SignaturStatus::Ungueltig);
    }
};

// Ein vorhandener Autostart-Eintrag (für die Übersicht)
struct AutostartEintrag {
    int ort = 0; // wie Ereignis::autostartOrt
    std::wstring name, befehl, ziel;
    SignaturInfo signatur;
    bool aktiv = true;
};

// Ein Programm, das auf Verbindungen aus dem Netz wartet
struct Lauscher {
    DWORD pid = 0;
    uint16_t port = 0;
    std::wstring name, pfad;
    SignaturInfo signatur;
    bool vertraut = false;
};

// Eine Zeile im Startprotokoll (nur im Arbeitsspeicher)
struct StartEintrag {
    SYSTEMTIME zeit{};
    DWORD pid = 0;
    std::wstring name, pfad;
    Herkunft herkunft;
    SignaturInfo signatur;
    bool konsole = false; // Konsole oder Skript – kann als Fenster aufblitzen
};

class WatchdogEngine {
public:
    explicit WatchdogEngine(WhitelistManager& whitelist);
    ~WatchdogEngine();

    WatchdogEngine(const WatchdogEngine&) = delete;
    WatchdogEngine& operator=(const WatchdogEngine&) = delete;

    // Startet alle Sensor-Threads. Neue Funde lösen WM_APP_ENGINE_EVENTS an fenster aus.
    void Starten(HWND fenster);
    void Stoppen();

    void SetzePausiert(bool pausiert);
    bool IstPausiert() const { return m_pausiert.load(); }
    void SetzeSensor(Sensor s, bool aktiv);
    void SetzeKnochen(bool aktiv) { m_knochen.store(aktiv); }
    void SetzeEntwicklermodus(bool aktiv) { m_entwicklermodus.store(aktiv); }
    bool SensorAktiv(Sensor s) const { return m_sensorAktiv[static_cast<int>(s)].load(); }

    // Holt alle seit dem letzten Aufruf gesammelten Ereignisse (UI-Thread).
    std::vector<Ereignis> NeueEreignisseHolen();

    std::vector<StartEintrag> StartProtokoll() const; // neueste zuerst
    uint64_t StartZaehler() const { return m_startZaehler.load(); } // wächst mit jedem Start

    // Aktuelle Liste der Programme mit Internetverbindungen.
    std::vector<NetzProzess> NetzwerkSchnappschuss() const;
    void NetzwerkJetztAktualisieren();
    std::vector<Lauscher> LauscherSchnappschuss() const;

    // Läuft der Prozess mit dieser PID noch (laut letztem Snapshot)?
    bool ProzessLaeuft(DWORD pid) const;

    // Vergisst bereits gemeldete Pfade, damit sie erneut gemeldet werden können (nach "Leeren").
    void GemeldeteZuruecksetzen();

    // Beendet einen Prozess – nur wenn die PID noch zur erwarteten .exe gehört.
    static bool ProzessBeenden(DWORD pid, const std::wstring& erwarteterPfad, std::wstring& fehler);

    // Signaturprüfung per WinVerifyTrust (eingebettet + Katalog), mit Zwischenspeicher.
    static SignaturInfo SignaturPruefen(const std::wstring& pfad);

    static std::wstring ProzessPfad(DWORD pid);

    // Steckt im kopierten Text ein Angriffsbefehl? Meldet ihn (jeden einmal pro Sitzung). true = ja
    bool ZwischenablagePruefen(const std::wstring& text, const std::wstring& quelle);

    // Autostart-Eintrag (de)aktivieren – wie der Task-Manager über "StartupApproved", jederzeit umkehrbar.
    // Unsignierte, noch nicht vertraute Programme (laufend, im Autostart) – für den Lernmodus
    std::vector<std::wstring> UnbekannteProgramme(std::stop_token stop = {}) const; // kann Sekunden dauern; braucht COM

    static std::vector<AutostartEintrag> AutostartListe(); // Aufrufer-Thread braucht COM
    static bool AutostartIstAktiv(int ort, const std::wstring& name);
    static bool AutostartSetzen(int ort, const std::wstring& name, bool aktiv, std::wstring& fehler, bool protokoll = true);

private:
    void AutostartSchleife(std::stop_token st);
    void ProzessSchleife(std::stop_token st);
    void NetzwerkSchleife(std::stop_token st);

    void SiegelMelden(const std::wstring& datei);
    void GeraetePruefen();   // Mikrofon- und Kamerazugriffe unbekannter Programme
    void FernzugriffPruefen(const std::unordered_map<DWORD, std::pair<std::wstring, DWORD>>& prozesse, bool erstmals);
    void KnochenBewachen();
    void DownloadsSchnueffeln(); // neue Dateien in „Downloads“, nur im Prozess-Thread
    struct DownloadStand {
        ULONGLONG groesse = 0, zeit = 0;
        bool offen = false;   // noch nicht beschnuppert
        bool ersetzt = false; // war schon bekannt und wurde überschrieben
    };
    std::unordered_map<std::wstring, DownloadStand> m_downloads;
    bool m_downloadsBekannt = false;
    std::atomic<bool> m_knochen{false};
    std::atomic<bool> m_entwicklermodus{false};
    // Programme, deren letzter Start von Claude kam (Pfad klein)
    mutable std::mutex m_vonClaudeMutex;
    std::unordered_set<std::wstring> m_vonClaude;
    bool VonClaude(const std::wstring& pfadKlein) const; // false, wenn der Entwicklermodus aus ist
    bool m_knochenGemeldet = false;             // nur im Prozess-Thread
    std::unordered_set<std::wstring> m_fernAktiv; // nur im Prozess-Thread
    bool m_rdpAktiv = false;
    void ProzessPruefen(DWORD pid, const std::wstring& exeName, DWORD elternPid);
    struct Startpruefung {
        DWORD pid = 0;
        std::wstring name, pfad, eltern;
        Herkunft herkunft;
        bool vonClaude = false;
        int versuche = 0;
    };
    bool StartBewerten(const Startpruefung& p, bool letzterVersuch);
    static bool IstClaude(const std::wstring& pfad); // echtes, von Anthropic signiertes Claude
    bool HatClaudeAlsVorfahr(const Herkunft& herkunft) const;
    bool VomVertrautenInstaller(const Startpruefung& p) const;
    void BefehlPruefen(DWORD pid, const std::wstring& exeName, const std::wstring& pfad, DWORD elternPid, const Herkunft& herkunft);
    void NachpruefenSchritt();
    std::vector<Startpruefung> m_nachpruefen;              // gerade nicht lesbar; nur im Prozess-Thread
    std::unordered_map<std::wstring, int> m_geraetUnklar;  // wie oft schon nicht lesbar; nur im Prozess-Thread
    HerkunftErmittler m_herkunft; // nur im Prozess-Thread
    mutable std::mutex m_startMutex;
    std::deque<StartEintrag> m_starts;
    std::atomic<uint64_t> m_startZaehler{0};
    bool VeraenderungMelden(const std::wstring& pfad, DWORD pid, Kategorie k);
    void NetzwerkScannen(bool melden);

    void Melden(Ereignis e);
    bool SensorLaeuft(Sensor s) const { return !m_pausiert.load() && SensorAktiv(s); }
    bool IstSystemPfad(const std::wstring& pfadKlein) const;
    // true = noch nie gemeldet. merken = auch über Neustarts hinweg nicht erneut melden.
    bool ErstmalsGemeldet(const std::wstring& schluessel, const std::wstring& pfad, bool merken);
    void GesehenSpeichern() const; // Aufrufer hält m_gemeldetMutex

    WhitelistManager& m_whitelist;
    HWND m_fenster = nullptr;
    HANDLE m_stopEvent = nullptr;      // manuell, beendet alle Wartezustände
    HANDLE m_netzRefreshEvent = nullptr;
    DWORD m_eigenePid = 0;
    std::wstring m_eigenerPfadKlein;
    std::wstring m_windowsOrdnerKlein;
    std::wstring m_windowsAppsKlein;

    std::atomic<bool> m_pausiert{false};
    std::atomic<bool> m_sensorAktiv[3] = {true, true, true};
    std::atomic<bool> m_nachrichtAusstehend{false};
    std::atomic<uint64_t> m_naechsteId{1};

    mutable std::mutex m_ereignisMutex;
    std::vector<Ereignis> m_warteschlange;

    std::mutex m_gemeldetMutex;
    std::unordered_set<std::wstring> m_gemeldet;
    bool m_gesehenGesperrt = false;
    struct Gesehen { std::wstring stand; int tag = 0; }; // tag = zuletzt gesehen, Tage seit 1970
    std::unordered_map<std::wstring, Gesehen> m_gesehen;  // data/gesehen.json
    void GesehenLaden();
    // Prüfsummen von Programmen aus Sammelordnern, solange die Datei gleich bleibt; nur im Prozess-Thread
    std::unordered_map<std::wstring, std::pair<std::wstring, std::wstring>> m_inhalte;
    std::wstring InhaltsSumme(const std::wstring& pfad);

    mutable std::shared_mutex m_pidMutex;
    std::unordered_set<DWORD> m_lebendePids;

    mutable std::mutex m_netzMutex;
    std::vector<NetzProzess> m_netz;
    std::vector<Lauscher> m_lauscher;
    std::unordered_map<DWORD, std::wstring> m_pidPfadCache; // nur im Netzwerk-Thread

    std::jthread m_autostartThread;
    std::jthread m_prozessThread;
    std::jthread m_netzThread;
};

const wchar_t* KategorieText(Kategorie k);
const wchar_t* SignaturText(const SignaturInfo& s);

} // namespace wd
