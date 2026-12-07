// Geraete.h – wer nutzt gerade Mikrofon oder Kamera? (Windows-Datenschutzprotokoll, nur lesend)
#pragma once

#include <string>
#include <vector>

namespace wd {

// faehigkeit: L"microphone" oder L"webcam". Liefert die Namen der Programme, die gerade zugreifen.
std::vector<std::wstring> GeraetInBenutzung(const wchar_t* faehigkeit);

} // namespace wd
