// DogGraphics.h – das Wachhund-Emblem, komplett als GDI+-Vektorgrafik (keine Bilddateien)
#pragma once

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstdint>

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

uint32_t ZustandsFarbe(HundZustand z);
const wchar_t* ZustandsTitel(HundZustand z);   // "Wachsam", "Aufmerksam" …
const wchar_t* ZustandsText(HundZustand z);    // "Wachhund aktiv – Alles ruhig im Revier" …

// Momentaufnahme der Animation (Standard = ruhiges Standbild)
struct HundPose {
    bool blinzeln = false;
    float ohr = 0;    // 0..1: Zucken des rechten Ohrs
    float welle = 0;  // 0..1: Pulsieren der Bellwellen
    float traum = 0;  // 0..1: Aufsteigen der "Zz"
    bool operator==(const HundPose&) const = default;
};

// Pose zum Zeitpunkt ms (z. B. GetTickCount64)
HundPose PoseBerechnen(HundZustand z, unsigned long long ms);

// Abzeichen (dunkler Hintergrund + Hund) in Pixelgröße, für Tray- und Programm-Icon
void HundAbzeichenZeichnen(Gdiplus::Graphics& g, int groesse, HundZustand z);

// Zeichnet den Hundekopf in das Quadrat 'bereich'.
//  mitDetails: Bell-Schallwellen (Alarm) bzw. "Zz" (Schlafend) – nur für große Darstellungen.
void HundZeichnen(Gdiplus::Graphics& g, const Gdiplus::RectF& bereich, HundZustand z, bool mitDetails, const HundPose& pose = {});

// Erzeugt ein Icon (Tray / Fenster) mit dunklem Abzeichen-Hintergrund. Aufrufer gibt es mit DestroyIcon frei.
HICON HundIconErzeugen(HundZustand z, int groesse);

} // namespace wd
