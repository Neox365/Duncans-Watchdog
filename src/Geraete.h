// Geraete.h – wer nutzt gerade Mikrofon oder Kamera? (Windows-Datenschutzprotokoll, nur lesend)
#pragma once

#include <string>
#include <vector>

namespace wd {

struct GeraetNutzer {
    std::wstring name; // Dateiname bzw. Name der Store-App
    std::wstring pfad; // vollständiger Pfad (leer bei Store-Apps)
};

// faehigkeit: L"microphone" oder L"webcam". Liefert die Programme, die gerade zugreifen.
std::vector<GeraetNutzer> GeraetInBenutzung(const wchar_t* faehigkeit);

} // namespace wd
