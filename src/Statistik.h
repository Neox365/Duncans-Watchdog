// Statistik.h – kleiner Wochenbericht: wie oft hat der Hund geknurrt, gebellt, gebissen? (nur lokal)
#pragma once

namespace wd {

enum class Tat { Geknurrt = 0, Gebellt = 1, Gebissen = 2, Programmstarts = 3, Wachminuten = 4 };

struct Wochenbericht {
    int geknurrt = 0, gebellt = 0, gebissen = 0;
};

// Was heute (seit Mitternacht) zusammengekommen ist
struct Tagesbericht {
    int geknurrt = 0, gebellt = 0, gebissen = 0, programmstarts = 0, wachminuten = 0;
};

Tagesbericht Heute();
void TatZaehlen(Tat tat, int anzahl = 1); // nur aus dem Fenster-Thread
Wochenbericht LetzteSiebenTage();

} // namespace wd
