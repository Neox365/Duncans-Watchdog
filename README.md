# Duncan's Watchdog 🐕

Ein ultraleichter System-Wachhund für Windows 10/11 – in reinem **C++20** und der **nativen Win32-API**.
Komplett lokal: keine externen Abhängigkeiten, keine Telemetrie, kein Kernel-Treiber, keine Administratorrechte nötig.

Der Wachhund läuft lautlos im System-Tray und schlägt an, wenn sich in seinem Revier etwas tut.

![Alarm-Log mit dem Wachhund](bilder/alarm-log.png)

![Hilfe-Tab mit den Hundezuständen](bilder/hilfe.png)

*Die Bilder zeigen erfundene Beispieldaten.*

## Die drei Sensoren

| Sensor | Technik | Meldet |
|---|---|---|
| **Revier- & Autostart-Wächter** | `RegNotifyChangeKeyValue` auf `HKCU\…\Run`, `HKLM\…\Run` (64 + 32 Bit), `ReadDirectoryChangesW` auf die Autostart-Ordner | Neue oder geänderte Autostart-Einträge sofort als **Alarm** (mit Name, Befehl, Zielpfad, Signatur) |
| ↳ weitere Verstecke | `RunOnce`, Aufgabenplanung, Dienste/Treiber, gekaperte Programmstarts (IFEO), WMI-Ereignisse, Vergleich einmal pro Minute | Neues und Geändertes (unsigniert = **Alarm**) |
| **Prozess- & Signatur-Spürhund** | `CreateToolhelp32Snapshot` im 500-ms-Takt mit PID-Diffing, `WinVerifyTrust` (eingebettete und Katalog-Signaturen) | Unsignierte Programme (**Warnung**), Starts aus `\Temp\`, `\Downloads\`, `\AppData\Roaming\` (**Alarm**, wenn unsigniert) |
| **Netzwerk-Wächter** | `GetExtendedTcpTable` (IPv4 + IPv6) | Alle Programme mit ausgehenden Internetverbindungen; unsignierte werden hervorgehoben |

Windows-Systempfade, Store-Apps (`Program Files\WindowsApps`) und alles auf der **Rudel-Whitelist** wird stillschweigend durchgelassen. Jede auffällige `.exe` wird pro Sitzung nur einmal gemeldet – kein Fehlalarm-Spam.

Die Signaturprüfung läuft ohne Netzwerkzugriff (`WTD_CACHE_ONLY_URL_RETRIEVAL`, keine Online-Sperrlistenprüfung).

## Worauf er außerdem achtet

- **Fernzugriff:** AnyDesk, TeamViewer, Windows-Remotehilfe, RustDesk, Parsec, VNC u. a. sowie Remotedesktop-Sitzungen. Erkannt wird am Dateinamen, umbenannte Programme rutschen durch.
- **Verdächtige Befehle:** PowerShell, mshta, certutil, regsvr32, msiexec, vssadmin u. a., wenn sie Code aus dem Internet ausführen, den Defender abschwächen oder Sicherungskopien löschen. Verschlüsselte PowerShell-Befehle liest er mit. Der Befehl selbst steht nur in den Details und wird nie gespeichert. Grenze: In eine schon offene Konsole Getipptes sieht er nicht, und was nach einer halben Sekunde vorbei ist, kann ihm entgehen.
- **Zwischenablage:** warnt, wenn ein kopierter Text einen Angriffsbefehl enthält („Drücke Win+R und füge das ein“), also noch vor dem Einfügen. Mit „Zwischenablage leeren“ ist er weg. Geprüft wird nur im Arbeitsspeicher, gespeichert wird der Inhalt nie. Einträge, die Passwortmanager als geheim kennzeichnen, liest er nicht. Auch bekannte Installationsbefehle nach diesem Muster (laden und sofort ausführen) lösen die Warnung aus. Abschaltbar unter *Einstellungen*.
- **Windows-Schutz:** abgeschalteter Defender-Echtzeitschutz oder Firewall. Neue Defender-Ausnahmen nur, wenn Windows sie ohne Administratorrechte lesen lässt (meist nicht).
- **Hersteller vertrauen:** gilt für alle gültig signierten Programme eines Herstellers, in jedem Ordner und auch nach Updates. Fernzugriff, verdächtige Befehle, gekaperte Programmstarts und getarnte Downloads meldet er trotzdem. Nicht möglich für Microsoft und SignPath (signieren zu viel Verschiedenes); Skript-Programme wie `python.exe` oder `node.exe` sind ausgenommen. Grenze: Lädt ein vertrautes Programm eine untergeschobene DLL, fällt das nicht auf.
- **Konsolen im Autostart:** Trägt sich etwas über `cmd.exe`, PowerShell, `rundll32.exe`, Python, Node.js o. Ä. in den Autostart, eine Aufgabe oder einen Dienst ein, meldet er das immer, auch wenn das Werkzeug auf der Whitelist steht. Es zählt der Befehl dahinter. Die Aufräumbefehle von OneDrive nach einem Update notiert er nur.
- **Whitelist pflegen:** „Aufräumen“ entfernt Einträge, die es nicht mehr gibt; unsichere vertraute Ordner sind als „Riskant“ markiert.
- **Fernzugang:** Remotedesktop wird eingeschaltet oder eine neue Netzwerkfreigabe taucht auf.
- **Konten und Zertifikate:** neue Benutzer, neue Administratoren, neue Stammzertifikate.
- **Bewachter Knochen** (standardmäßig aus): vier Köderdateien in `Dokumente\_Wachhund-Knochen`. Ein Warnzeichen gegen Verschlüsselungstrojaner, kein Schutz davor.
- **Spielmodus:** bei Vollbild nur Alarme, der Rest folgt danach.
- **Entwicklermodus** (standardmäßig aus): Programme, die Claude startet (von Anthropic signierte `claude.exe` in der Startkette), erscheinen nur als Info, auch nach einem Neubau. Autostart-Einträge und ungültige Signaturen melden sich weiterhin. Das lockert den Schutz: auch Schädliches, das Claude ausführt, bleibt leise.
- **Rundgang und Test-Bellen:** beim ersten Öffnen erklärt ein kurzer Rundgang in vier Schritten, was der Hund tut. „Test-Bellen“ löst einen harmlosen Übungsalarm aus, damit man einmal sieht, wie ein Fund aussieht. Beides jederzeit unter „Hilfe“ und auf der Statusseite.
- **Heute:** die Statusseite zeigt, wie lange der Hund heute auf Wache war, wie viele Programmstarts er beobachtet hat und wie oft er angeschlagen hat. Gezählt wird nur lokal in `data\statistik.json`.
- **Windows-Sicherheit:** liest nur und ändert nichts: Benutzerkontensteuerung (UAC), Alter der Defender-Virendefinitionen, SmartScreen, Remotedesktop, SMB1, automatische Anmeldung, Secure Boot, Netzwerkfreigaben und hosts-Datei. Eine abgeschaltete UAC meldet der Hund wie einen abgeschalteten Defender.
- **Gassi-Runde:** alles auf Knopfdruck prüfen, mit Schulnote (enthält die Windows-Sicherheit).
- **Netzwerk:** bekannte Ports stehen in Klartext, zum Beispiel „:443 (Web, verschlüsselt)“.
- **Datei beschnuppern:** Datei ins Fenster ziehen und Signatur, Internet-Herkunft (nur der Rechnername), SHA-256 und Tarnungen sehen. Alles lokal; kein Virenscanner.
- **Downloads-Schnüffler:** meldet neue getarnte Dateien, Skripte und unsignierte Programme in `Downloads`, bevor du sie startest. Archive öffnet er nicht.

## Stimmungen des Wachhunds

| Zustand | Farbe | Bedeutung |
|---|---|---|
| Wachsam | `#74C7EC` | Wachhund aktiv – Alles ruhig im Revier |
| Aufmerksam | `#F9E2AF` | Wachhund schlägt an – Unbekannte Aktivität |
| Alarm | `#F38BA8` | Alarm! Verdächtige Änderung gemeldet |
| Schlafend | `#6C7086` | Wachhund pausiert |

Das Hunde-Emblem (Tray-Icon, Fenster-Icon, Status-Karte) wird zur Laufzeit per GDI+ als Vektorgrafik gezeichnet – es gibt keine Bilddateien. Auch das `.exe`-Icon entsteht beim Bauen aus derselben Grafik. In der Status-Karte blinzelt der Hund, knurrt bei „Aufmerksam“, bellt bei Alarm sichtbar („Wuff-Wuff“, auch im Tray- und Taskleisten-Icon), zeigt beim Alarm pulsierende Bellwellen und träumt.

## Bedienung

- **X** schließt das Fenster in den System-Tray. Rechtsklick auf das Hunde-Symbol: *Wachhund öffnen*, *Überwachung pausieren* (15 Minuten, 1 Stunde, bis morgen früh oder bis zum Wecken), *Beenden*. Eine Pause ohne Ende bringt sich in Erinnerung.
- Bei Alarmen erscheint eine Windows-Benachrichtigung (abschaltbar). Dringendes meldet er sofort, Ähnliches zusammengefasst höchstens alle fünf Minuten.
- **Status** (Startbild): Gesamtlage, die drei Wächter und die offenen Funde auf einen Blick.
- **Bei VirusTotal nachschlagen** (in den Details eines Fundes): öffnet im Browser die Suche nach der SHA-256. Die Datei wird nicht hochgeladen; nur beim Klick geht die Prüfsumme an VirusTotal.
- **Alarm-Log:** Status-Karte, Zähler, Pause/Leeren, Kartenliste aller Funde mit Filter und Suche (einfach lostippen), *Hersteller vertrauen* (bei signierten Programmen) oder *Ordner vertrauen*, *Ordner öffnen*, *Vertrauen (Whitelist)* und *Prozess beenden*.
- **Starts:** jeder neue Prozess mit Auslöser (geplante Aufgabe, Dienst, Autostart, Explorer, Elternprogramm), Startkette und Befehlszeile (nur im Arbeitsspeicher).
- **Quarantäne:** verdächtige Dateien (nicht aus Windows/Program Files) nach `data\\quarantaene` verschieben; unter *Einstellungen* wiederherstellen oder löschen.
- **Hilfe:** Kurzanleitung und *Fährte prüfen* – sucht nur auf Klick nach einem neuen GitHub-Release; eingesetzt wird nur bei gültiger Signatur (ECDSA P-256), passender SHA-256 und höherer Version. Ein Release braucht die Anhänge `DuncansWatchdog.exe` und `DuncansWatchdog.exe.sig` (erzeugt mit `Release.ps1`).
- **„Ist das schlimm?“** steht bei jedem Fund in einem Satz.
- **Weitere Wächter:** neue Browser-Erweiterungen (Chrome, Edge, Brave), neue Tastaturen und USB-Speicher, Änderungen an der Whitelist von außen.
- **Dein Hund:** Name, Rasse (Dobermann/Beagle), Fellfarbe und ein Wochenbericht.
- **Mikrofon/Kamera:** greift ein nicht vertrautes Programm zu, gibt es einen Fund mit Benachrichtigung.
- **Bericht exportieren:** Funde und Startprotokoll (ohne Befehlszeilen) als Textdatei in `data\\export`.
- **Netzwerk-Monitor:** Programme mit Internetverbindungen, Ziel-IP:Port, Signatur, *Vertrauen* / *Beenden*.
- **Autostart:** alle vorhandenen Autostart-Einträge mit Signatur, deaktivieren und wieder aktivieren.
- **Einstellungen:** die drei Wächter einzeln schalten, *Mit Windows starten*, vertrauenswürdige Ordner, Programme und Hersteller verwalten.
- **Installieren** (unter *Einstellungen*) kopiert das Programm nach `%LOCALAPPDATA%\\Programs\\DuncansWatchdog` und legt einen Startmenü-Eintrag an.
- `DuncansWatchdog.exe --tray` startet direkt unsichtbar im Tray (so trägt sich der Autostart ein).

## Daten (portabel)

Alles liegt neben der `.exe` im Ordner `data\` und wird **nicht** ins Repository übernommen:

```
data\settings.json    Sensor-Schalter und Optionen
data\whitelist.json   vertrauenswürdige Ordner, Programme und Hersteller
data\watchdog.log     Protokoll aller Funde (rotiert ab 2 MB nach watchdog.old.log)
data\verlauf.json     Funde des Alarm-Logs (bleiben nach Neustart erhalten)
data\autostart.json   letzter Autostart-Stand (erkennt Änderungen bei beendetem Wachhund)
data\gesehen.json     schon gemeldete Funde (werden nach Neustart nicht erneut gemeldet)
data\pruefsummen.json Siegel, erkennt Änderungen an der Whitelist von außen
data\statistik.json   Tageszähler für den Wochenbericht
data\quarantaene\     verschobene Dateien
data\export\          exportierte Berichte
```

## Bauen

Voraussetzung: Visual Studio 2022 oder 2026 mit „Desktopentwicklung mit C++“ (bringt CMake mit).

```powershell
.\build.ps1
```

Ergebnis: `bin\Release\DuncansWatchdog.exe` (statisch gelinkt, keine Laufzeit-DLLs nötig).
Alternativ den Ordner direkt in Visual Studio öffnen (*Datei → Öffnen → Ordner*) – das CMake-Projekt wird automatisch erkannt.

Gelinkt werden ausschließlich Windows-Systembibliotheken: `advapi32`, `iphlpapi`, `wintrust`, `crypt32`, `gdiplus`, `shell32`, `ole32`, `user32`, `gdi32`, `dwmapi`, `ws2_32`, `shlwapi`, `taskschd`, `oleaut32`, `bcrypt`, `winhttp` (nur Update-Knopf), `version`, `netapi32`.

## Projektstruktur

```
src\main.cpp               Einstiegspunkt, Einzelinstanz, GDI+/COM
src\WatchdogEngine.*       die drei Sensoren, Signaturprüfung, Prozess beenden
src\Wachposten.*           Fernzugriff, Windows-Schutz, Konten, Zertifikate, Knochen
src\Verstecke.*            weitere Autostart-Verstecke: RunOnce, Aufgaben, Dienste, IFEO, WMI, Fernzugang
src\Herkunft.*             wer einen Prozess gestartet hat und warum
src\Befehle.*              beurteilt Befehlszeilen von PowerShell, mshta & Co.
src\Geraete.*              Mikrofon- und Kamerazugriffe
src\Schnueffler.*          Datei beschnuppern: Signatur, Herkunft, Tarnungen
src\Erklaerung.*           „Ist das schlimm?“ zu jedem Fund
src\Quarantaene.*          Dateien wegsperren und wiederherstellen
src\WhitelistManager.*     Rudel-Whitelist und Einstellungen (JSON)
src\Statistik.*            Zähler für den Wochenbericht
src\Updater.*              Update über GitHub-Releases
src\UpdateSchluessel.h     öffentlicher Schlüssel für die Update-Signatur
src\Installer.*            Installation pro Benutzer
src\MainWindow*            Oberfläche (7 Tabs), Dialoge, Tray, Benachrichtigungen
src\DogGraphics.*          Wachhund-Emblem in 4 Zuständen, Icons
src\Hash.*                 SHA-256
src\Json.*, Log.*          kleiner JSON-Parser, Protokoll
src\Common.h               Farben, Hilfsfunktionen
tools\IconErzeugen.cpp     erzeugt beim Bauen das .exe-Icon
tools\Schluessel.ps1       erzeugt den Update-Signaturschlüssel
Release.ps1                baut und signiert ein Release
```
