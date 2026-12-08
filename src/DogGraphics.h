// DogGraphics.h – das Wachhund-Emblem, komplett als GDI+-Vektorgrafik (keine Bilddateien)
#pragma once

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstdint>
#include <string>

namespace wd {

enum class HundZustand {
    Wachsam,    // Blau  – alles ruhig im Revier
    Aufmerksam, // Gelb  – unbekannte Aktivität
    Alarm,      // Rot   – verdächtige Änderung
    Schlafend,  // Grau  – Überwachung pausiert
};

// Farb-Hilfen (0xRRGGBB -> GDI+)
Gdiplus::Color GdiFarbe(uint32_t rgb, BYTE alpha = 255);
uint32_t Mischen(uint32_t a, uint32_t b, float anteilB);

// Persönlicher Stil: Name, Rasse (0 Dobermann, 1 Beagle) und Fellfarbe im ruhigen Zustand
inline constexpr uint32_t kFellFarben[] = {0x74C7EC, 0xCBA6F7, 0x94E2D5, 0xE6E9F5};
inline constexpr const wchar_t* kFellNamen[] = {L"Blau", L"Lila", L"Türkis", L"Weiß"};
void HundStilSetzen(const std::wstring& name, int rasse, int fell);
std::wstring HundName(); // leer, wenn keiner vergeben ist

uint32_t ZustandsFarbe(HundZustand z);
const wchar_t* ZustandsTitel(HundZustand z);   // "Wachsam", "Aufmerksam" …
std::wstring ZustandsText(HundZustand z);    // "Wachhund aktiv – Alles ruhig im Revier" …

// Momentaufnahme der Animation (Standard = ruhiges Standbild)
struct HundPose {
    bool blinzeln = false;
    float ohr = 0;    // 0..1: Zucken des rechten Ohrs
    float traum = 0;  // 0..1: Aufsteigen der "Zz"
    bool knurrt = false;   // lebendige Knurr-/Bell-Darstellung (sonst Standbild)
    float maul = 0;        // 0..1: wie weit die Schnauze offen ist
    float ruck = 0;        // 0..1: Kopfruck und aufgestellte Ohren beim Bellen
    float zitterX = 0, zitterY = 0; // Vibrieren des Kopfes (Rastereinheiten)
    float welle = -1;      // 0..1: Verlauf der Schallwellen, -1 = keine
    float biss = -1;       // 0..1: Verlauf des Zuschnappens, -1 = keines
    bool operator==(const HundPose&) const = default;
};

// Takt des Bellens: alle kBellPeriode ms zwei Stöße ("Wuff-Wuff"). Header und Icons nutzen denselben.
inline constexpr unsigned kBellPeriode = 3200, kBellDauer = 260, kBellZweiter = 320;
bool BelltGerade(unsigned long long ms);
unsigned MsBisBellwechsel(unsigned long long ms); // bis der Stoß beginnt oder endet

// Zuschnappen: dauert kBissDauer ms, t läuft von 0 bis 1
inline constexpr unsigned kBissDauer = 600;
HundPose BissPose(float t);

// Pose zum Zeitpunkt ms (z. B. GetTickCount64)
HundPose PoseBerechnen(HundZustand z, unsigned long long ms);

// Abzeichen (dunkler Hintergrund + Hund) in Pixelgröße, für Tray- und Programm-Icon
void HundAbzeichenZeichnen(Gdiplus::Graphics& g, int groesse, HundZustand z, bool bellend = false);

// Zeichnet den Hundekopf in das Quadrat 'bereich'.
//  mitDetails: Bell-Schallwellen (Alarm) bzw. "Zz" (Schlafend) – nur für große Darstellungen.
void HundZeichnen(Gdiplus::Graphics& g, const Gdiplus::RectF& bereich, HundZustand z, bool mitDetails, const HundPose& pose = {});

// Erzeugt ein Icon (Tray / Fenster) mit dunklem Abzeichen-Hintergrund. Aufrufer gibt es mit DestroyIcon frei.
HICON HundIconErzeugen(HundZustand z, int groesse, bool bellend = false);

// Kleiner Statuspunkt für das Taskleisten-Overlay. Aufrufer gibt ihn mit DestroyIcon frei.
HICON PunktIconErzeugen(uint32_t farbe, int groesse, bool gross);

} // namespace wd
