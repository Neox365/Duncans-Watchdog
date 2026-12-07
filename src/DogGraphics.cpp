// DogGraphics.cpp – geometrischer Dobermann-Kopf mit spitzen Ohren und Halsband
//
// Alle Formen sind in einem 100 × 100-Raster definiert und werden per Transformation
// auf die gewünschte Größe skaliert. Die Teile werden in der Zustandsfarbe gefüllt und
// mit einer Kontur in Hintergrundfarbe voneinander abgesetzt (Emblem-Stil).
#include "DogGraphics.h"
#include "Common.h"

#include <cmath>
#include <iterator>

using namespace Gdiplus;

namespace wd {

Color GdiFarbe(uint32_t rgb, BYTE alpha) {
    return Color(alpha, static_cast<BYTE>((rgb >> 16) & 0xFF), static_cast<BYTE>((rgb >> 8) & 0xFF),
                 static_cast<BYTE>(rgb & 0xFF));
}

uint32_t Mischen(uint32_t a, uint32_t b, float t) {
    auto kanal = [&](int shift) {
        float x = static_cast<float>((a >> shift) & 0xFF);
        float y = static_cast<float>((b >> shift) & 0xFF);
        return static_cast<uint32_t>(std::lround(x + (y - x) * t)) << shift;
    };
    return kanal(16) | kanal(8) | kanal(0);
}

uint32_t ZustandsFarbe(HundZustand z) {
    switch (z) {
    case HundZustand::Aufmerksam: return farbe::Warnung;
    case HundZustand::Alarm:      return farbe::Alarm;
    case HundZustand::Schlafend:  return farbe::Schlafend;
    default:                      return farbe::Akzent;
    }
}

const wchar_t* ZustandsTitel(HundZustand z) {
    switch (z) {
    case HundZustand::Aufmerksam: return L"Aufmerksam";
    case HundZustand::Alarm:      return L"Alarm";
    case HundZustand::Schlafend:  return L"Schlafend";
    default:                      return L"Wachsam";
    }
}

const wchar_t* ZustandsText(HundZustand z) {
    switch (z) {
    case HundZustand::Aufmerksam: return L"Wachhund schlägt an – Unbekannte Aktivität";
    case HundZustand::Alarm:      return L"Alarm! Verdächtige Änderung blockiert/gemeldet";
    case HundZustand::Schlafend:  return L"Wachhund pausiert";
    default:                      return L"Wachhund aktiv – Alles ruhig im Revier";
    }
}

namespace {

template <size_t N>
void Vieleck(Graphics& g, const Brush& pinsel, const Pen* kontur, const PointF (&p)[N]) {
    g.FillPolygon(&pinsel, p, static_cast<INT>(N));
    if (kontur) g.DrawPolygon(kontur, p, static_cast<INT>(N));
}

// Spiegelt Punkte an der senkrechten Mittelachse (x = 50)
template <size_t N>
void Spiegeln(const PointF (&quelle)[N], PointF (&ziel)[N]) {
    for (size_t i = 0; i < N; ++i) ziel[i] = PointF(100.0f - quelle[i].X, quelle[i].Y);
}

} // namespace

HundPose PoseBerechnen(HundZustand z, unsigned long long ms) {
    HundPose p;
    if (z == HundZustand::Schlafend) {
        p.traum = static_cast<float>(ms % 2800 / 100) / 28.0f; // 10 Bilder pro Sekunde reichen
        return p;
    }
    p.blinzeln = ms % 4200 < 150;
    const auto zucken = ms % 6700;
    if (zucken >= 2000 && zucken < 2300) p.ohr = std::sin((zucken - 2000) / 300.0f * 3.14159265f);
    if (z == HundZustand::Alarm) p.welle = static_cast<float>(ms % 800 / 50) / 16.0f;
    return p;
}

void HundZeichnen(Graphics& g, const RectF& bereich, HundZustand z, bool mitDetails, const HundPose& pose) {
    const uint32_t haupt   = ZustandsFarbe(z);
    const uint32_t dunkel  = Mischen(haupt, farbe::Hintergrund, 0.38f); // Schnauze, Innenohr
    const uint32_t grund   = farbe::Hintergrund;

    GraphicsState zustand = g.Save();
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);

    // Bei Details etwas Rand für Schallwellen / "Zz" lassen
    const float rand = mitDetails ? 0.14f : 0.0f;
    const float seite = std::fmin(bereich.Width, bereich.Height);
    const float masstab = seite * (1.0f - 2.0f * rand) / 100.0f;
    g.TranslateTransform(bereich.X + (bereich.Width - seite) / 2 + seite * rand,
                         bereich.Y + (bereich.Height - seite) / 2 + seite * rand);
    g.ScaleTransform(masstab, masstab);

    SolidBrush fuellung(GdiFarbe(haupt));
    SolidBrush fuellungDunkel(GdiFarbe(dunkel));
    SolidBrush grundPinsel(GdiFarbe(grund));
    Pen kontur(GdiFarbe(grund), 2.6f);
    kontur.SetLineJoin(LineJoinRound);

    // --- Ohren ---------------------------------------------------------------------
    const PointF ohrL[] = {{14, 1}, {45, 25}, {22, 44}};
    const PointF innenL[] = {{19, 10}, {37, 27}, {25, 37}};
    PointF ohrR[3], innenR[3];
    Spiegeln(ohrL, ohrR);
    Spiegeln(innenL, innenR);
    if (z == HundZustand::Schlafend) {
        // Schlafend: Ohren leicht nach außen geklappt
        const PointF schlafL[] = {{4, 14}, {45, 25}, {22, 44}};
        const PointF schlafInnenL[] = {{12, 18}, {37, 27}, {25, 37}};
        PointF schlafR[3], schlafInnenR[3];
        Spiegeln(schlafL, schlafR);
        Spiegeln(schlafInnenL, schlafInnenR);
        Vieleck(g, fuellung, &kontur, schlafL);
        Vieleck(g, fuellung, &kontur, schlafR);
        Vieleck(g, fuellungDunkel, nullptr, schlafInnenL);
        Vieleck(g, fuellungDunkel, nullptr, schlafInnenR);
    } else {
        ohrR[0].X += pose.ohr * 6.0f; // Zucken: Spitze des rechten Ohrs kippt
        ohrR[0].Y += pose.ohr * 5.0f;
        innenR[0].X += pose.ohr * 4.5f;
        innenR[0].Y += pose.ohr * 3.5f;
        Vieleck(g, fuellung, &kontur, ohrL);
        Vieleck(g, fuellung, &kontur, ohrR);
        Vieleck(g, fuellungDunkel, nullptr, innenL);
        Vieleck(g, fuellungDunkel, nullptr, innenR);
    }

    // --- Kopf ----------------------------------------------------------------------
    const PointF kopf[] = {{30, 24}, {70, 24}, {80, 38}, {78, 52}, {65, 66}, {60, 80}, {50, 85},
                           {40, 80}, {35, 66}, {22, 52}, {20, 38}};
    Vieleck(g, fuellung, &kontur, kopf);

    // Schnauze (dunklerer Ton, typische Dobermann-Zeichnung)
    const PointF schnauze[] = {{43, 53}, {57, 53}, {61, 71}, {56, 80}, {50, 83}, {44, 80}, {39, 71}};
    Vieleck(g, fuellungDunkel, nullptr, schnauze);

    // Stirn-Kerbe
    const PointF stirn[] = {{50, 30}, {53, 40}, {50, 46}, {47, 40}};
    Vieleck(g, fuellungDunkel, nullptr, stirn);

    // --- Augen je nach Stimmung ------------------------------------------------------
    if (pose.blinzeln && z != HundZustand::Schlafend) {
        Pen lid(GdiFarbe(grund), 2.4f);
        lid.SetStartCap(LineCapRound);
        lid.SetEndCap(LineCapRound);
        g.DrawLine(&lid, 32.0f, 46.0f, 43.0f, 47.5f);
        g.DrawLine(&lid, 68.0f, 46.0f, 57.0f, 47.5f);
    } else switch (z) {
    case HundZustand::Wachsam: {
        const PointF augeL[] = {{30, 43}, {44, 47}, {42, 51}, {33, 48}};
        PointF augeR[4];
        Spiegeln(augeL, augeR);
        Vieleck(g, grundPinsel, nullptr, augeL);
        Vieleck(g, grundPinsel, nullptr, augeR);
        break;
    }
    case HundZustand::Aufmerksam: {
        // Weit geöffnet und aufmerksam
        g.FillEllipse(&grundPinsel, 32.0f, 41.5f, 10.5f, 9.0f);
        g.FillEllipse(&grundPinsel, 57.5f, 41.5f, 10.5f, 9.0f);
        SolidBrush glanz(GdiFarbe(haupt));
        g.FillEllipse(&glanz, 37.0f, 43.0f, 3.0f, 3.0f);
        g.FillEllipse(&glanz, 62.0f, 43.0f, 3.0f, 3.0f);
        break;
    }
    case HundZustand::Alarm: {
        // Böse, schräg nach innen abfallend
        const PointF augeL[] = {{29, 40}, {46, 47}, {43, 51}, {32, 46}};
        PointF augeR[4];
        Spiegeln(augeL, augeR);
        Vieleck(g, grundPinsel, nullptr, augeL);
        Vieleck(g, grundPinsel, nullptr, augeR);
        break;
    }
    case HundZustand::Schlafend: {
        Pen lid(GdiFarbe(grund), 2.6f);
        lid.SetStartCap(LineCapRound);
        lid.SetEndCap(LineCapRound);
        g.DrawArc(&lid, 31.0f, 41.0f, 13.0f, 8.0f, 20.0f, 140.0f);
        g.DrawArc(&lid, 56.0f, 41.0f, 13.0f, 8.0f, 20.0f, 140.0f);
        break;
    }
    }

    // --- Nase und Maul ------------------------------------------------------------
    if (z == HundZustand::Alarm) {
        // Geöffnetes, bellendes Maul mit Zähnen
        const PointF maul[] = {{42, 74}, {58, 74}, {55, 84}, {45, 84}};
        Vieleck(g, grundPinsel, nullptr, maul);
        SolidBrush zahn(GdiFarbe(farbe::Text));
        const PointF zahnL[] = {{43.5f, 74}, {47, 74}, {45, 78}};
        const PointF zahnR[] = {{53, 74}, {56.5f, 74}, {55, 78}};
        Vieleck(g, zahn, nullptr, zahnL);
        Vieleck(g, zahn, nullptr, zahnR);
    }
    GraphicsPath nase;
    nase.AddBezier(PointF(44, 69), PointF(46, 66), PointF(54, 66), PointF(56, 69));
    nase.AddBezier(PointF(56, 69), PointF(56, 73), PointF(52, 75), PointF(50, 75));
    nase.AddBezier(PointF(50, 75), PointF(48, 75), PointF(44, 73), PointF(44, 69));
    nase.CloseFigure();
    g.FillPath(&grundPinsel, &nase);

    // --- Halsband: gebogenes Band unter dem Kinn, mit Nieten und Marke -------------
    {
        const RectF bogen(22.0f, 34.0f, 56.0f, 54.0f); // Ellipse, deren Unterkante das Band bildet
        Pen bandKontur(GdiFarbe(grund), 11.5f);
        bandKontur.SetStartCap(LineCapRound);
        bandKontur.SetEndCap(LineCapRound);
        g.DrawArc(&bandKontur, bogen, 28.0f, 124.0f);
        Pen band(GdiFarbe(haupt), 7.0f);
        band.SetStartCap(LineCapRound);
        band.SetEndCap(LineCapRound);
        g.DrawArc(&band, bogen, 28.0f, 124.0f);
        // Nieten auf dem Band
        const float cx = bogen.X + bogen.Width / 2, cy = bogen.Y + bogen.Height / 2;
        for (float winkel : {45.0f, 65.0f, 115.0f, 135.0f}) {
            float rad = winkel * 3.14159265f / 180.0f;
            float nx = cx + bogen.Width / 2 * std::cos(rad), ny = cy + bogen.Height / 2 * std::sin(rad);
            g.FillEllipse(&fuellungDunkel, nx - 1.6f, ny - 1.6f, 3.2f, 3.2f);
        }
    }
    g.FillEllipse(&fuellung, 44.0f, 85.0f, 12.0f, 12.0f);
    g.DrawEllipse(&kontur, 44.0f, 85.0f, 12.0f, 12.0f);
    g.FillEllipse(&grundPinsel, 48.5f, 89.5f, 3.0f, 3.0f);

    // --- Details für große Darstellung -----------------------------------------------
    if (mitDetails && z == HundZustand::Alarm) {
        // Bell-Schallwellen links und rechts
        for (int i = 0; i < 2; ++i) {
            const float puls = 0.5f + 0.5f * std::cos((pose.welle - i * 0.3f) * 6.2831853f);
            Pen welle(GdiFarbe(haupt, static_cast<BYTE>((i == 0 ? 230 : 160) * (0.35f + 0.65f * puls))), 3.2f);
            welle.SetStartCap(LineCapRound);
            welle.SetEndCap(LineCapRound);
            float r = 52.0f + i * 9.0f;
            g.DrawArc(&welle, 50 - r, 60 - r, 2 * r, 2 * r, -28.0f, 36.0f);
            g.DrawArc(&welle, 50 - r, 60 - r, 2 * r, 2 * r, 172.0f, 36.0f);
        }
    } else if (mitDetails && z == HundZustand::Schlafend) {
        FontFamily familie(L"Segoe UI");
        SolidBrush zPinsel(GdiFarbe(farbe::TextGedimmt));
        Font gross(&familie, 18.0f, FontStyleBold, UnitPixel);
        Font klein(&familie, 13.0f, FontStyleBold, UnitPixel);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        const float hub = std::sin(pose.traum * 6.2831853f) * 3.0f;
        g.DrawString(L"Z", 1, &gross, PointF(86, -10 - hub), &zPinsel);
        g.DrawString(L"z", 1, &klein, PointF(102, -20 + hub), &zPinsel);
    }

    g.Restore(zustand);
}

HICON HundIconErzeugen(HundZustand z, int groesse) {
    if (groesse < 16) groesse = 16;
    Bitmap bild(groesse, groesse, PixelFormat32bppARGB);
    {
        Graphics g(&bild);
        HundAbzeichenZeichnen(g, groesse, z);
    }
    HICON icon = nullptr;
    bild.GetHICON(&icon);
    return icon;
}

void HundAbzeichenZeichnen(Graphics& g, int groesse, HundZustand z) {
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        g.Clear(Color(0, 0, 0, 0));

        // Abgerundetes, dunkles Abzeichen – auf hellen und dunklen Taskleisten gut lesbar
        const float s = static_cast<float>(groesse);
        const float r = s * 0.22f;
        GraphicsPath abzeichen;
        abzeichen.AddArc(0.0f, 0.0f, 2 * r, 2 * r, 180, 90);
        abzeichen.AddArc(s - 2 * r - 0.5f, 0.0f, 2 * r, 2 * r, 270, 90);
        abzeichen.AddArc(s - 2 * r - 0.5f, s - 2 * r - 0.5f, 2 * r, 2 * r, 0, 90);
        abzeichen.AddArc(0.0f, s - 2 * r - 0.5f, 2 * r, 2 * r, 90, 90);
        abzeichen.CloseFigure();
        SolidBrush hg(GdiFarbe(farbe::Hintergrund));
        g.FillPath(&hg, &abzeichen);

        const float innen = s * 0.08f;
        HundZeichnen(g, RectF(innen, innen * 0.8f, s - 2 * innen, s - 2 * innen), z, false);
}

} // namespace wd
