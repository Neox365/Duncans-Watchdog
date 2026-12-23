// Statistik.cpp – Tageszähler in data\statistik.json
#include "Statistik.h"
#include "Common.h"
#include "Json.h"

namespace wd {

namespace {

const wchar_t* const kNamen[] = {L"geknurrt", L"gebellt", L"gebissen", L"programmstarts", L"wachminuten"};

std::wstring Pfad() { return DatenOrdner() + L"\\statistik.json"; }

// Datum vor "zurueck" Tagen als JJJJ-MM-TT
std::wstring Tag(int zurueck) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    FILETIME f;
    SystemTimeToFileTime(&t, &f);
    ULARGE_INTEGER u{};
    u.LowPart = f.dwLowDateTime;
    u.HighPart = f.dwHighDateTime;
    u.QuadPart -= static_cast<ULONGLONG>(zurueck) * 24ULL * 60 * 60 * 10000000ULL;
    f.dwLowDateTime = u.LowPart;
    f.dwHighDateTime = u.HighPart;
    FileTimeToSystemTime(&f, &t);
    wchar_t b[16];
    swprintf_s(b, L"%04u-%02u-%02u", t.wYear, t.wMonth, t.wDay);
    return b;
}

json::Wert Laden(json::Lesestatus* status = nullptr) {
    if (auto w = json::DateiLesen(Pfad(), status, status ? 5 : 2); w && w->IstObjekt()) return *w;
    return json::Wert::Objekt();
}

int Zahl(const json::Wert& tag, const wchar_t* name) {
    const json::Wert* v = tag.Finde(name);
    return v ? static_cast<int>(v->AlsZahl()) : 0;
}

} // namespace

void TatZaehlen(Tat tat, int anzahl) {
    if (anzahl <= 0) return;
    json::Lesestatus status;
    json::Wert alt = Laden(&status), neu = json::Wert::Objekt();
    if (status == json::Lesestatus::Gesperrt) return; // lieber einmal nicht zählen als alle Tage verlieren
    // Nur die letzten 30 Tage behalten
    for (int i = 29; i >= 0; --i) {
        const std::wstring tag = Tag(i);
        const json::Wert* w = alt.Finde(tag);
        json::Wert o = w ? *w : json::Wert::Objekt();
        if (i == 0) {
            const wchar_t* name = kNamen[static_cast<int>(tat)];
            o.Setzen(name, json::Wert::Zahl(Zahl(o, name) + anzahl));
        } else if (!w) {
            continue;
        }
        neu.Setzen(tag, std::move(o));
    }
    json::DateiSchreiben(Pfad(), neu);
}

Tagesbericht Heute() {
    Tagesbericht r;
    const json::Wert alle = Laden();
    if (const json::Wert* o = alle.Finde(Tag(0))) {
        r.geknurrt = Zahl(*o, kNamen[0]);
        r.gebellt = Zahl(*o, kNamen[1]);
        r.gebissen = Zahl(*o, kNamen[2]);
        r.programmstarts = Zahl(*o, kNamen[3]);
        r.wachminuten = Zahl(*o, kNamen[4]);
    }
    return r;
}

Wochenbericht LetzteSiebenTage() {
    Wochenbericht r;
    const json::Wert alle = Laden();
    for (int i = 0; i < 7; ++i)
        if (const json::Wert* o = alle.Finde(Tag(i))) {
            r.geknurrt += Zahl(*o, kNamen[0]);
            r.gebellt += Zahl(*o, kNamen[1]);
            r.gebissen += Zahl(*o, kNamen[2]);
        }
    return r;
}

} // namespace wd
