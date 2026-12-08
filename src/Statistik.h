// Statistik.h – kleiner Wochenbericht: wie oft hat der Hund geknurrt, gebellt, gebissen? (nur lokal)
#pragma once

namespace wd {

enum class Tat { Geknurrt = 0, Gebellt = 1, Gebissen = 2 };

struct Wochenbericht {
    int geknurrt = 0, gebellt = 0, gebissen = 0;
};

void TatZaehlen(Tat tat, int anzahl = 1); // nur aus dem Fenster-Thread
Wochenbericht LetzteSiebenTage();

} // namespace wd
