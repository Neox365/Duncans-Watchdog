// MainWindow.h – Hauptfenster, System-Tray-Steuerung und Benachrichtigungen
//
// Die Oberfläche wird vollständig selbst mit GDI+ gezeichnet (doppelt gepuffert).
// Klickbare Flächen werden beim Zeichnen als "Klickbereiche" registriert und beim
// Mausklick ausgewertet – so bleibt alles ohne zusätzliche Steuerelemente schlank.
#pragma once

#include <windows.h>
#include <shellapi.h>
#include <objidl.h>
#include <gdiplus.h>

#include <atomic>
#include <deque>
#include <map>
#include <optional>
#include <memory>
#include <thread>
#include <string>
#include <vector>

#include "DogGraphics.h"
#include "Schnueffler.h"
#include "Updater.h"
#include "WatchdogEngine.h"

struct ITaskbarList3;

namespace wd {

class WhitelistManager;

class MainWindow {
public:
    MainWindow(HINSTANCE instanz, WhitelistManager& whitelist, WatchdogEngine& engine);
    ~MainWindow();

    bool Erstellen(bool imTrayStarten);
    HWND Hwnd() const { return m_hwnd; }

private:
    enum class Aktion {
        Keine, Tab, PauseUmschalten, Leeren,
        OrdnerOeffnen, Vertrauen, ProzessBeenden, AutostartUmschalten,
        OrdnerVertrauen, HerstellerVertrauen, ZwischenablageLeeren, WhitelistAufraeumen, FilterSetzen, SucheLeeren,
        LernHaken, LernFertig, LernAbbrechen, Blockiert,
        DetailsZeigen, DetailsSchliessen, ShaKopieren, VirusTotal, NetzAnsicht, Installieren, Exportieren, NameBearbeiten, RasseWaehlen, FellWaehlen, UpdatePruefen, UpdateHolen, InQuarantaene, Wiederherstellen, EndgueltigLoeschen, Gesehen, StartFilter, StartDetails,
        SensorUmschalten, OptionUmschalten, GassiStarten, GassiSchliessen, DateiWaehlen, SchnueffelnSchliessen,
        TestBellen, RundgangStart, RundgangWeiter, RundgangZurueck, RundgangEnde,
        OrdnerHinzufuegen, ProgrammHinzufuegen, WhitelistEntfernen, DatenordnerOeffnen,
    };

    struct Klickbereich {
        Gdiplus::RectF r;
        Aktion aktion = Aktion::Keine;
        uint64_t id = 0;      // Ereignis-ID, Tab-Index, Sensor-Nummer …
        DWORD pid = 0;
        std::wstring text;    // Pfad oder Whitelist-Eintrag
    };

    struct Schriften {
        std::unique_ptr<Gdiplus::FontFamily> normal, halbfett;
        std::unique_ptr<Gdiplus::Font> titel, zustand, ueberschrift, fett, normalText, klein, badge;
    };

    static LRESULT CALLBACK FensterProzedur(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT Behandeln(UINT msg, WPARAM wp, LPARAM lp);

    // --- Zeichnen ---------------------------------------------------------------
    void Zeichnen(HDC hdc, const RECT& bereich);  // zeichnet nur, was in bereich liegt
    bool m_teilbild = false;                      // es wird gerade nur ein Ausschnitt neu gezeichnet
    void BereichNeuZeichnen(int index);           // nur diese Klickfläche (Hover)
    void KopfzeileZeichnen(Gdiplus::Graphics& g, float breite);
    void StatusZeichnen(Gdiplus::Graphics& g, float breite, float hoehe);
    void AlarmLogZeichnen(Gdiplus::Graphics& g, float breite, float hoehe);
    void EreignisKarteZeichnen(Gdiplus::Graphics& g, const Ereignis& e, const Gdiplus::RectF& karte);
    void NetzwerkZeichnen(Gdiplus::Graphics& g, float breite, float hoehe);
    void AutostartZeichnen(Gdiplus::Graphics& g, float breite, float hoehe);
    void EinstellungenZeichnen(Gdiplus::Graphics& g, float breite, float hoehe);
    void ScrollleisteZeichnen(Gdiplus::Graphics& g);
    void DetailsZeichnen(Gdiplus::Graphics& g, float breite, float hoehe);
    void DetailsOeffnen(uint64_t ereignisId);
    void DetailsFertig(uint64_t auftrag);
    // Prüfsumme und Signatur großer Dateien dauern: ein eigener Thread je Auftrag, damit nie auf den vorigen
    // gewartet werden muss. Das Ergebnis gehört bis WM_APP_DETAILS dem Thread.
    struct DetailErgebnis { std::wstring sha; SignaturInfo signatur; };
    struct DetailAuftrag { std::shared_ptr<DetailErgebnis> ergebnis; std::jthread thread; };
    std::map<uint64_t, DetailAuftrag> m_detailAuftraege;
    uint64_t m_detailAuftrag = 0; // der zuletzt gestartete; nur er zählt
    bool m_detailLaeuft = false;
    void HilfeZeichnen(Gdiplus::Graphics& g, float breite, float hoehe);
    void UpdateStarten(bool installieren);
    void StilAnwenden();          // Name, Rasse und Fell übernehmen, Icons neu zeichnen
    bool m_nameBearbeiten = false;
    void UpdateFertig();
    // Update-Zustand; m_threadInfo/m_threadFehler gehören bis WM_APP_UPDATE dem Thread
    UpdateInfo m_update, m_threadInfo;
    std::wstring m_updateMeldung, m_threadFehler;
    bool m_updateLaeuft = false, m_updateInstalliert = false, m_threadInstalliert = false;
    std::jthread m_updateThread;
    void StartsZeichnen(Gdiplus::Graphics& g, float breite, float hoehe);
    void LauscherZeichnen(Gdiplus::Graphics& g, float breite, float hoehe);
    void LernmodusZeichnen(Gdiplus::Graphics& g, float breite, float hoehe);
    // Beim ersten Start prüft ein eigener Thread alle laufenden Programme; das Fenster ist sofort da
    void LernmodusSuchen();
    void LernmodusGefunden();
    bool m_lernSuche = false;
    std::vector<std::wstring> m_lernFunde;        // gehört bis WM_APP_LERNEN dem Thread
    std::jthread m_lernThread;
    void EinstellungenAnwenden();                 // Schalter an Engine und Hund weitergeben
    bool UeberlagerungOffen() const;              // ein Fenster im Fenster sperrt alles dahinter

    // Gassi-Runde: alles auf einmal prüfen; die Prüfung läuft in einem eigenen Thread
    struct Pruefpunkt { int stufe = 0; std::wstring text; }; // 0 gut, 1 kurz ansehen, 2 ernst
    void GassiStarten();
    void GassiSchritt();
    void GassiZeichnen(Gdiplus::Graphics& g, float breite, float hoehe);
    bool m_gassi = false;
    ULONGLONG m_gassiStart = 0;                 // 0 = fertig
    std::vector<Pruefpunkt> m_gassiPunkte, m_gassiThreadPunkte;
    std::atomic<bool> m_gassiGeprueft{false};
    std::jthread m_gassiThread;

    // Datei beschnuppern (auch per Hineinziehen); m_threadBefund gehört bis m_schnuefGeprueft dem Thread
    void SchnueffelnStarten(const std::wstring& pfad);
    void SchnueffelnSchritt();
    void SchnueffelnZeichnen(Gdiplus::Graphics& g, float breite, float hoehe);
    std::wstring m_schnuefDatei;                // leer = Fenster zu
    ULONGLONG m_schnuefStart = 0;               // 0 = nicht am Schnüffeln
    std::optional<Befund> m_befund;
    Befund m_threadBefund;
    std::atomic<bool> m_schnuefGeprueft{false};
    std::jthread m_schnuefThread;

    // Willkommens-Rundgang (Seite 1 bis kRundgangSeiten, 0 = aus), Test-Bellen und Tagesbericht
    void RundgangZeichnen(Gdiplus::Graphics& g, float breite, float hoehe);
    void RundgangPruefen();       // beim ersten Öffnen einmal zeigen
    void RundgangBeenden();
    void TestBellen();
    void TagesberichtSchritt();   // jede Sekunde: zählt Wachminuten und Programmstarts
    void SicherheitZeichnen(Gdiplus::Graphics& g, float x, float& y, float breite);
    int m_rundgang = 0;
    ULONGLONG m_wachSekunden = 0;
    uint64_t m_startStandGezaehlt = 0;
    uint64_t m_uebungId = 1ULL << 62;
    std::vector<Pruefpunkt> m_sicherheit;
    ULONGLONG m_sicherheitZeit = 0;

    static bool VollbildAktiv();
    void NachholenPruefen();
    int m_zurueckgehalten = 0;

    // Bausteine
    float Knopf(Gdiplus::Graphics& g, float rechts, float y, const std::wstring& text, int stil,
                Aktion a, uint64_t id = 0, DWORD pid = 0, const std::wstring& daten = {});
    float KnopfLinks(Gdiplus::Graphics& g, float x, float y, const std::wstring& text, int stil,
                     Aktion a, uint64_t id = 0, const std::wstring& daten = {});
    float Abzeichen(Gdiplus::Graphics& g, float x, float y, const std::wstring& text, uint32_t farbe);
    void Schalter(Gdiplus::Graphics& g, float x, float y, bool an, Aktion a, uint64_t id);
    void Text(Gdiplus::Graphics& g, const std::wstring& t, const Gdiplus::Font* f, uint32_t farbe,
              const Gdiplus::RectF& r, bool pfadKuerzen = false, Gdiplus::StringAlignment h = Gdiplus::StringAlignmentNear);
    float TextBreite(Gdiplus::Graphics& g, const std::wstring& t, const Gdiplus::Font* f);
    void BereichMerken(const Gdiplus::RectF& r, Aktion a, uint64_t id = 0, DWORD pid = 0, const std::wstring& t = {});
    bool Hover(const Gdiplus::RectF& r) const;

    // --- Logik ------------------------------------------------------------------
    void Klicken(const Klickbereich& b);
    void EreignisseAbholen();
    void QuarantaeneFragen(const std::wstring& pfad);
    void BerichtExportieren();    // Funde und Startprotokoll als Textdatei
    void VerlaufLaden();          // data\verlauf.json – Funde überleben Neustarts
    void VerlaufSpeichern() const;
    bool m_verlaufGesperrt = false; // beim Start nicht lesbar: nicht überschreiben
    void AutostartUmschalten(int ort, const std::wstring& name);
    void AutostartListeLaden();
    void ZustandAktualisieren();
    HundZustand ZustandBerechnen() const;
    void PauseSetzen(bool pausiert, long long bis = 0); // bis = Sekunden seit 1970, 0 = bis zum Fortsetzen
    void PauseMenue();                 // fragt am Mauszeiger, wie lange
    void PauseBefehl(UINT menuePunkt);
    void PauseSchritt();               // jede Sekunde: Pause beenden oder an sie erinnern
    static bool PauseVorbei(long long bis);
    std::wstring PauseEnde() const;    // "bis 15:30 Uhr" – leer ohne Ende
    std::wstring m_pauseText;          // zuletzt angezeigtes Ende
    ULONGLONG m_pauseErinnerung = 0;   // Zeitpunkt der nächsten Erinnerung (GetTickCount64)

    // Gewöhnliche Alarme werden gebündelt: kurz sammeln, dann höchstens alle fünf Minuten ein Hinweis.
    // Dringendes (Ereignis::dringend) meldet sich immer sofort.
    struct WartenderAlarm { std::wstring gruppe, titel, pfad; };
    void AlarmVormerken(const Ereignis& e);
    void AlarmeBuendeln();             // jede Sekunde
    void GemeldeteLaden();
    void GemeldeteSpeichern() const;
    std::vector<WartenderAlarm> m_wartendeAlarme;
    ULONGLONG m_alarmFrei = 0;         // ab dann darf der nächste gebündelte Hinweis erscheinen
    std::map<std::wstring, long long> m_alarmGemeldet; // Gruppe -> wann zuletzt gemeldet (data/gemeldet.json)
    void FundEinsortieren(Ereignis e); // fasst Funde zum selben Programm zu einer Karte zusammen
    void VertrauenHinzufuegen(const std::wstring& pfad);
    void DateiVertrauen(const std::wstring& pfad);
    void WhitelistAufraeumen();
    void OrdnerVertrauen(const std::wstring& ordner);
    void HerstellerVertrauen(const std::wstring& name);
    static bool VertrauenHilft(const Ereignis& e);          // falsch bei Konsolen im Autostart: da zählt der Befehl
    bool FundVertraut(const Ereignis& e) const;             // laut Whitelist oder Hersteller
    static bool HerstellerZaehlt(const Ereignis& e);        // ist es ein Fund, den ein vertrauter Hersteller erledigt?
    void ZwischenablageLesen();
    int m_ablageVersuche = 0;
    DWORD m_ablageNummer = 0;                               // Stand der Zwischenablage beim letzten Fund, 0 = keiner
    void ProzessBeendenFragen(DWORD pid, const std::wstring& pfad);
    void Zeigen(int tab = -1);
    void Beenden();

    // --- Tray -------------------------------------------------------------------
    void TrayHinzufuegen();
    void TrayAktualisieren();
    void TrayMenue();
    void Benachrichtigen(const std::wstring& titel, const std::wstring& text, bool alarm);

    void HundAnimieren();         // zeichnet nur den Hund der Status-Karte neu
    void BissStarten(HundZustand vorher); // einmaliges Zuschnappen nach "Wegräumen"
    void BissSchritt();
    ULONGLONG m_bissStart = 0;    // 0 = kein Biss
    HundZustand m_bissZustand = HundZustand::Wachsam;
    HundPose AktuellerBiss() const;
    // Die Bilder des Zitterns wiederholen sich: einmal gezeichnet, danach nur noch kopiert (spart ~6 % eines Kerns)
    struct HundBild { HundPose pose; HBITMAP bild = nullptr; };
    std::vector<HundBild> m_hundBilder;
    size_t m_hundBildNaechstes = 0;
    void HundBilderLeeren();
    uint64_t m_anzeigeStand = 0;  // was beim letzten Neuzeichnen im Sekundentakt zu sehen war
    uint64_t AnzeigeStand() const;
    void HundTimerStellen();      // Animations-Timer starten, takten oder ganz stoppen
    void HundTimerStoppen();
    UINT m_hundTakt = 0;          // 0 = Timer aus
    void HintergrundMerken(HDC quelle);
    void IconZeigen(bool bellend); // Tray- und Fenster-Icon setzen
    void IconTimerStellen();       // läuft nur bei ungesehenem Alarm
    void OverlaySetzen();          // Statuspunkt auf dem Taskleisten-Symbol
    ITaskbarList3* m_taskleiste = nullptr;
    UINT m_knopfErstellt = 0;      // Nachricht "TaskbarButtonCreated"
    HICON m_punktWarnung = nullptr, m_punktAlarm = nullptr, m_punktBellen = nullptr;
    HICON m_bellIcon = nullptr, m_bellIconGross = nullptr;
    bool m_bellt = false;
    void DpiAnwenden(UINT dpi);
    void IconsErzeugen();
    void IconsFreigeben();
    float S(float v) const { return v * static_cast<float>(m_dpi) / 96.0f; }
    void Scrollen(float delta);
    int AktuellerBereich(POINT p) const;

    HINSTANCE m_instanz;
    HWND m_hwnd = nullptr;
    WhitelistManager& m_whitelist;
    WatchdogEngine& m_engine;

    UINT m_dpi = 96;
    Schriften m_schrift;
    int m_tab = 6;                     // 6 = Statusseite (Startbild)
    float m_scroll[7] = {};
    int m_startFilter = 0; // 0 alle, 1 Konsolen & Skripte, 2 unsigniert
    float m_inhaltHoehe = 0;
    Gdiplus::RectF m_listenRect;
    Gdiplus::RectF m_daumen;     // Scrollleisten-Daumen
    bool m_listeGeclippt = false;

    std::vector<Klickbereich> m_bereiche;
    POINT m_maus{-1, -1};
    bool m_mausVerfolgt = false;
    int m_hoverIndex = -1;
    int m_gedruecktIndex = -1;
    bool m_daumenZiehen = false;
    float m_ziehStartY = 0, m_ziehStartScroll = 0;

    std::deque<Ereignis> m_ereignisse;      // neueste zuerst
    size_t m_ereignisseGesamt = 0;
    int m_filter = 0;       // 0 alle, sonst static_cast<int>(Kategorie)
    std::wstring m_suche;   // Suchtext im Alarm-Log
    std::vector<std::pair<std::wstring, bool>> m_lernen; // Lernmodus: Pfad, angehakt (leer = aus)
    size_t m_lernSeite = 0;
    struct Details { Ereignis e; std::wstring sha, groesse, erstellt, geaendert; };
    std::optional<Details> m_details;
    bool m_zeigeLauscher = false;
    std::wstring m_geraete; // "Mikrofon: x.exe" – leer, wenn nichts aufnimmt
    std::vector<NetzProzess> m_netz;
    SYSTEMTIME m_netzZeit{};
    std::vector<AutostartEintrag> m_autostart;

    HundZustand m_zustand = HundZustand::Wachsam;
    RECT m_hundRect{};                  // Lage des großen Hundes (leer = nicht sichtbar)
    HBITMAP m_hundHintergrund = nullptr; // Karte ohne Hund
    HundPose m_pose;
    HICON m_trayIcons[4] = {};
    HICON m_grosseIcons[4] = {};
    HICON m_ballonIcon = nullptr;
    NOTIFYICONDATAW m_nid{};
    UINT m_taskbarErstellt = 0;
    bool m_trayHinweisGezeigt = false;
    bool m_beendet = false;
};

} // namespace wd
