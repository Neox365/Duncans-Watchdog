// WhitelistManager.h – "Rudel-Whitelist" (vertrauenswürdige Ordner/Programme) und Einstellungen.
// Beides wird portabel als JSON in ./data/ gespeichert:
//   data/whitelist.json  – vertrauenswürdige Ordner und Programme
//   data/settings.json   – Sensor-Schalter und Programm-Optionen
#pragma once

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <vector>
#include <shared_mutex>

namespace wd {

struct SignaturInfo;

struct Einstellungen {
    bool autostartWaechter  = true;  // Revier- & Autostart-Wächter
    bool prozessSpuerhund   = true;  // Prozess- & Signatur-Spürhund
    bool netzwerkWaechter   = true;  // Netzwerk-Wächter
    bool pausiert           = false; // Gesamte Überwachung pausiert
    long long pauseBis      = 0;     // Ende der Pause (Sekunden seit 1970), 0 = bis zum Fortsetzen
    bool mitWindowsStarten  = false; // HKCU\...\Run-Eintrag
    bool benachrichtigungen = true;  // Windows-Benachrichtigungen bei Alarm
    bool einrichtungErledigt = false; // Lernmodus beim ersten Start gezeigt
    bool updateHinweis = false;       // beim Start nach Updates suchen (aus, bis der Nutzer es will)
    bool spielmodus = true;           // bei Vollbild nur Alarme melden
    bool knochen = false;             // Köderdateien in „Dokumente“ bewachen
    bool rundgangGezeigt = false;     // Willkommens-Rundgang schon gesehen
    bool entwicklermodus = false;     // von Claude gestartete Programme nur still protokollieren
    bool zwischenablage = true;       // vor kopierten Angriffsbefehlen warnen
    std::wstring hundeName;           // leer = "Wachhund"
    int rasse = 0, fell = 0;
};

class WhitelistManager {
public:
    WhitelistManager();

    // Lädt whitelist.json und settings.json (legt beim ersten Start Standardwerte an).
    void Laden();
    // Waren die Dateien beim Start gesperrt? Dann holt Nachladen() sie nach (true = es hat sich etwas geändert).
    // Bis dahin wird nichts gespeichert, damit keine Einträge verloren gehen.
    bool NachladenNoetig() const { return m_listeGesperrt || m_einstellungenGesperrt; }
    bool Nachladen();

    // Thread-sicher: Ist diese .exe (vollständiger Pfad) vertrauenswürdig?
    bool IstVertraut(const std::wstring& exePfad) const;
    // Einzeln vertrautes Programm, dessen Inhalt sich seitdem verändert hat?
    bool IstVeraendert(const std::wstring& exePfad) const;

    // Änderungen werden sofort gespeichert. Rückgabe false = bereits vorhanden / ungültig.
    bool OrdnerHinzufuegen(const std::wstring& ordner);
    bool ProgrammHinzufuegen(const std::wstring& exePfad);
    bool HerausgeberHinzufuegen(const std::wstring& name);
    bool Entfernen(const std::wstring& eintrag);

    // Stammt die Datei laut bereits geprüfter Signatur von einem vertrauten Hersteller? Liest nichts von der Platte.
    // Bewusst getrennt von IstVertraut: Fernzugriff, getarnte Downloads und Befehle sollen sich trotzdem melden.
    bool HerausgeberVertraut(const std::wstring& exePfad, const SignaturInfo& signatur) const;
    // Darf man diesem Hersteller pauschal vertrauen?
    static bool HerausgeberErlaubt(const std::wstring& name);
    std::vector<std::wstring> Herausgeber() const;

    std::vector<std::wstring> Ordner() const;
    std::vector<std::wstring> Programme() const;

    // Wurden whitelist.json oder pruefsummen.json an uns vorbei geändert? Meldet jede Änderung nur einmal.
    std::wstring VonAussenGeaendert() const;
    const std::wstring& BeimStartGeaendert() const { return m_beimStartGeaendert; }
    void Versiegeln(const std::wstring& datei) const;

    Einstellungen HoleEinstellungen() const;
    void SetzeEinstellungen(const Einstellungen& e);

    // Schreibt/entfernt den eigenen Autostart-Eintrag (HKCU\...\Run\DuncansWatchdog).
    static bool MitWindowsStartenAnwenden(bool aktiv);
    static bool MitWindowsStartenAktiv();

private:
    void WhitelistSpeichern();         // Aufrufer hält die Sperre
    int WhitelistLesen(int versuche);  // Aufrufer hält die Sperre; ergänzt die Listen, Ergebnis: json::Lesestatus
    int EinstellungenLesen(int versuche);
    std::atomic<bool> m_listeGesperrt{false}, m_einstellungenGesperrt{false};
    void EinstellungenSpeichern() const;
    static std::wstring OrdnerNormalisieren(const std::wstring& ordner);

    mutable std::shared_mutex m_mutex;
    std::wstring m_whitelistPfad;
    std::wstring m_settingsPfad;

    // Anzeige-Form (Original-Schreibweise) und normalisierte Form (klein, ohne "\" am Ende)
    std::vector<std::wstring> m_ordner, m_ordnerNorm;
    std::vector<std::wstring> m_programme, m_programmeNorm;
    std::vector<std::wstring> m_herausgeber; // Name genau wie im Zertifikat
    Einstellungen m_einstellungen;
    std::wstring m_beimStartGeaendert;

    // Prüfsummen der einzeln vertrauten Programme (Schlüssel: Pfad klein)
    struct Siegel { std::wstring sha, herausgeber; };
    enum class Siegelstand { Ok, Veraendert, Unlesbar }; // Unlesbar: weder vertrauen noch "verändert" behaupten
    Siegelstand SiegelPruefen(const std::wstring& pfad, const std::wstring& norm) const;
    void SiegelLesen(int versuche) const; // Aufrufer hält m_siegelMutex
    mutable bool m_siegelGesperrt = false;
    mutable std::mutex m_siegelMutex;
    mutable std::map<std::wstring, Siegel> m_siegel;
    mutable std::map<std::wstring, std::pair<std::wstring, bool>> m_pruefCache; // Dateistand -> Ergebnis
    void SiegelSpeichern() const; // Aufrufer hält m_siegelMutex
    std::wstring m_siegelPfad;
};

} // namespace wd
