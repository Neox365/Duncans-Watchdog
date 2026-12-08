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

namespace {
std::wstring g_name;
int g_rasse = 0, g_fell = 0;
} // namespace

void HundStilSetzen(const std::wstring& name, int rasse, int fell) {
    g_name = name;
    g_rasse = rasse == 1 ? 1 : 0;
    g_fell = fell >= 0 && fell < static_cast<int>(std::size(kFellFarben)) ? fell : 0;
}

std::wstring HundName() { return g_name; }

uint32_t ZustandsFarbe(HundZustand z) {
    switch (z) {
    case HundZustand::Aufmerksam: return farbe::Warnung;
    case HundZustand::Alarm:      return farbe::Alarm;
    case HundZustand::Schlafend:  return farbe::Schlafend;
    default:                      return kFellFarben[g_fell];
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

std::wstring ZustandsText(HundZustand z) {
    const std::wstring wer = g_name.empty() ? std::wstring(L"Wachhund") : g_name;
    switch (z) {
    case HundZustand::Aufmerksam: return wer + L" schlägt an – Unbekannte Aktivität";
    case HundZustand::Alarm:      return L"Alarm! Verdächtige Änderung gemeldet";
    case HundZustand::Schlafend:  return wer + L" pausiert";
    default:                      return wer + L" aktiv – Alles ruhig im Revier";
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

bool BelltGerade(unsigned long long ms) {
    const unsigned t = static_cast<unsigned>(ms % kBellPeriode);
    return t < kBellDauer || (t >= kBellZweiter && t < kBellZweiter + kBellDauer);
}

unsigned MsBisBellwechsel(unsigned long long ms) {
    const unsigned t = static_cast<unsigned>(ms % kBellPeriode);
    for (unsigned grenze : {kBellDauer, kBellZweiter, kBellZweiter + kBellDauer})
        if (t < grenze) return grenze - t;
    return kBellPeriode - t;
}

HundPose BissPose(float t) {
    HundPose p;
    p.knurrt = true;
    p.biss = std::fmin(std::fmax(t, 0.0f), 1.0f);
    if (p.biss < 0.35f) {          // ausholen: Maul weit auf, Kopf kommt
        p.maul = p.biss / 0.35f;
        p.ruck = 0.7f * p.maul;
    } else if (p.biss < 0.46f) {   // zuschnappen
        const float k = (p.biss - 0.35f) / 0.11f;
        p.maul = 1.0f - k;
        p.ruck = 0.7f + 0.3f * k;
    } else {                       // festhalten, dann zurück
        p.maul = 0;
        p.ruck = p.biss < 0.65f ? 1.0f : (1.0f - p.biss) / 0.35f;
    }
    return p;
}

HundPose PoseBerechnen(HundZustand z, unsigned long long ms) {
    HundPose p;
    if (z == HundZustand::Schlafend) return p; // schläft ruhig, ohne Timer
    p.blinzeln = ms % 4200 < 150;
    if (z == HundZustand::Wachsam) return p;

    // Knurren: leicht offene Schnauze, schnelles Zittern
    p.knurrt = true;
    p.maul = 0.25f;
    static const float muster[][2] = {{0.9f, 0.0f}, {-0.8f, 0.5f}, {0.3f, -0.7f}, {-0.9f, -0.2f}, {0.7f, 0.6f}, {-0.2f, -0.5f}};
    const auto bild = (ms / 33) % std::size(muster);
    p.zitterX = muster[bild][0];
    p.zitterY = muster[bild][1];

    if (z == HundZustand::Alarm) {
        const auto t = ms % kBellPeriode; // alle 3,2 s ein "Wuff-Wuff"
        for (unsigned start : {0u, kBellZweiter}) {
            if (t < start || t >= start + kBellDauer) continue;
            const float k = std::sin((t - start) / static_cast<float>(kBellDauer) * 3.14159265f);
            p.maul = 0.25f + 0.75f * k;
            p.ruck = k;
            p.zitterX = p.zitterY = 0;
            p.blinzeln = false;
        }
        if (t < 1000) p.welle = t / 1000.0f;
    }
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

    // Kopf zittert beim Knurren und ruckt beim Bellen nach vorne/oben
    const GraphicsState ohneKopfbewegung = g.Save();
    if (pose.knurrt) {
        const bool beisst = pose.biss >= 0;
        const float vor = 1.0f + (beisst ? 0.15f : 0.05f) * pose.ruck;
        g.TranslateTransform(50.0f + pose.zitterX, 55.0f + pose.zitterY + (beisst ? 3.0f : -4.0f) * pose.ruck);
        g.ScaleTransform(vor, vor);
        g.TranslateTransform(-50.0f, -55.0f);
    }

    // --- Ohren ---------------------------------------------------------------------
    PointF ohrL[] = {{14, 1}, {45, 25}, {22, 44}};
    PointF innenL[] = {{19, 10}, {37, 27}, {25, 37}};
    PointF ohrR[3], innenR[3];
    Spiegeln(ohrL, ohrR);
    Spiegeln(innenL, innenR);
    if (g_rasse == 1) {
        const float heben = 7.0f * pose.ruck, zucken = 5.0f * pose.ohr;
        const PointF lappenL[] = {{34, 24}, {17, 27}, {7.0f - heben * 0.6f, 48.0f - heben}, {9.0f - heben * 0.6f, 66.0f - heben},
                                  {20, 70.0f - heben}, {28, 46}};
        PointF lappenR[6];
        Spiegeln(lappenL, lappenR);
        lappenR[2].Y -= zucken;
        lappenR[3].Y -= zucken;
        Vieleck(g, fuellungDunkel, &kontur, lappenL);
        Vieleck(g, fuellungDunkel, &kontur, lappenR);
    } else if (z == HundZustand::Schlafend) {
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
        innenR[0].X += pose.ohr * 4.5f - 3.0f * pose.ruck;
        innenR[0].Y -= 5.0f * pose.ruck;
        innenL[0].X += 3.0f * pose.ruck;
        innenL[0].Y -= 5.0f * pose.ruck;
        innenR[0].Y += pose.ohr * 3.5f;
        const float auf = pose.ruck; // beim Bellen stellen sich die Ohren auf
        ohrL[0] = PointF(14 + 4 * auf, 1 - 6 * auf);
        ohrR[0].X -= 4 * auf;
        ohrR[0].Y -= 6 * auf;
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

    // Zusammengezogene Augenbrauen beim Knurren
    if (pose.knurrt) {
        Pen braue(GdiFarbe(grund), 3.4f);
        braue.SetStartCap(LineCapRound);
        braue.SetEndCap(LineCapRound);
        const float tief = 1.5f * pose.ruck;
        g.DrawLine(&braue, 29.0f, 35.5f, 45.0f, 41.0f + tief);
        g.DrawLine(&braue, 71.0f, 35.5f, 55.0f, 41.0f + tief);
    }

    // --- Nase und Maul ------------------------------------------------------------
    if (pose.knurrt) {
        const float unten = 77.0f + 11.0f * pose.maul;
        const PointF kiefer[] = {{40, 73}, {60, 73}, {56, unten + 3}, {44, unten + 3}};
        Vieleck(g, fuellungDunkel, &kontur, kiefer);
        const PointF rachen[] = {{42, 74}, {58, 74}, {54.5f, unten}, {45.5f, unten}};
        Vieleck(g, grundPinsel, nullptr, rachen);
        SolidBrush zahn(GdiFarbe(farbe::Text));
        const bool zugebissen = pose.biss >= 0.42f && pose.biss < 0.8f;
        const float lang = zugebissen ? 7.0f : 3.0f + 2.5f * pose.maul; // Eckzähne blitzen beim Zubeißen
        const PointF obenL[] = {{43, 74}, {47.5f, 74}, {45, 74 + lang}};
        const PointF obenR[] = {{52.5f, 74}, {57, 74}, {55, 74 + lang}};
        const PointF untenL[] = {{46, unten}, {49, unten}, {47.5f, unten - lang * 0.6f}};
        const PointF untenR[] = {{51, unten}, {54, unten}, {52.5f, unten - lang * 0.6f}};
        Vieleck(g, zahn, nullptr, obenL);
        Vieleck(g, zahn, nullptr, obenR);
        Vieleck(g, zahn, nullptr, untenL);
        Vieleck(g, zahn, nullptr, untenR);
    } else if (z == HundZustand::Alarm) {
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

    if (pose.knurrt) g.TranslateTransform(0.0f, 8.0f * pose.maul + (pose.biss >= 0.42f && pose.biss < 0.8f ? 5.0f : 0.0f));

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

    g.Restore(ohneKopfbewegung);

    // --- Funken beim Zubeißen: fliegen nach vorne weg und verglühen ------------------
    if (pose.biss >= 0.44f) {
        const float k = (pose.biss - 0.44f) / 0.56f;
        const BYTE deckung = static_cast<BYTE>(255 * std::fmax(0.0f, 1.0f - k * k));
        const struct { float x, y, d; uint32_t f; } funken[] = {
            {-46, 6, 9.0f, farbe::Alarm}, {44, -4, 10.0f, farbe::Warnung}, {30, 24, 8.0f, farbe::Alarm}};
        for (const auto& f : funken) {
            SolidBrush pinsel(GdiFarbe(f.f, deckung));
            const float x = 50 + f.x * (0.5f + 1.0f * k), y = 79 + f.y * (0.5f + 0.8f * k), d = f.d * (1.0f - 0.4f * k);
            g.FillEllipse(&pinsel, x - d / 2, y - d / 2, d, d);
        }
    }

    // --- Schallwellen beim Bellen (rechts, leuchten auf und verblassen) -----------
    if (mitDetails && pose.knurrt && pose.welle >= 0) {
        for (int i = 0; i < 3; ++i) {
            const float t = (pose.welle - i * 0.14f) / 0.65f;
            if (t <= 0 || t >= 1) continue;
            Pen bogen(GdiFarbe(farbe::Alarm, static_cast<BYTE>(255 * std::sin(t * 3.14159265f))), 3.4f);
            bogen.SetStartCap(LineCapRound);
            bogen.SetEndCap(LineCapRound);
            const float r = 34.0f + i * 9.0f + 5.0f * t;
            g.DrawArc(&bogen, 62 - r, 60 - r, 2 * r, 2 * r, -27.0f, 54.0f);
        }
    }

    // --- Details für große Darstellung -----------------------------------------------
    if (mitDetails && z == HundZustand::Alarm && !pose.knurrt) {
        // Bell-Schallwellen links und rechts
        for (int i = 0; i < 2; ++i) {
            Pen welle(GdiFarbe(haupt, static_cast<BYTE>(i == 0 ? 230 : 140)), 3.2f);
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

HICON HundIconErzeugen(HundZustand z, int groesse, bool bellend) {
    if (groesse < 16) groesse = 16;
    Bitmap bild(groesse, groesse, PixelFormat32bppARGB);
    {
        Graphics g(&bild);
        HundAbzeichenZeichnen(g, groesse, z, bellend);
    }
    HICON icon = nullptr;
    bild.GetHICON(&icon);
    return icon;
}

void HundAbzeichenZeichnen(Graphics& g, int groesse, HundZustand z, bool bellend) {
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
        HundPose pose;
        if (bellend) {
            pose.knurrt = true;
            pose.maul = 1.0f;
            pose.ruck = 0.8f;
        }
        HundZeichnen(g, RectF(innen, innen * 0.8f, s - 2 * innen, s - 2 * innen), z, false, pose);
        if (bellend) { // Alarm-Punkt oben rechts, mit hellem Ring auch in 16 px erkennbar
            const float d = s * 0.40f;
            SolidBrush ring(GdiFarbe(0xFFFFFF)), punkt(GdiFarbe(0xE5173F));
            g.FillEllipse(&ring, s - d, 0.0f, d, d);
            g.FillEllipse(&punkt, s - d * 0.86f, d * 0.14f, d * 0.72f, d * 0.72f);
        }
}

HICON PunktIconErzeugen(uint32_t farbe, int groesse, bool gross) {
    Bitmap bild(groesse, groesse, PixelFormat32bppARGB);
    {
        Graphics g(&bild);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        const float s = static_cast<float>(groesse);
        const float d = gross ? s : s * 0.82f; // beim Bellen "springt" der Punkt auf volle Größe
        const float x = (s - d) / 2;
        SolidBrush ring(GdiFarbe(gross ? 0xFFFFFF : farbe::Hintergrund)), punkt(GdiFarbe(farbe));
        g.FillEllipse(&ring, x, x, d, d);
        g.FillEllipse(&punkt, x + d * 0.12f, x + d * 0.12f, d * 0.76f, d * 0.76f);
    }
    HICON icon = nullptr;
    bild.GetHICON(&icon);
    return icon;
}

} // namespace wd
