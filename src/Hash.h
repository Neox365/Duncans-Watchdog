// Hash.h – SHA-256 einer Datei (Windows CNG)
#pragma once

#include <stop_token>
#include <string>

namespace wd {

// Hexadezimal, klein geschrieben; leer, wenn die Datei nicht lesbar ist.
// Mit stop lässt sich das Lesen großer Dateien abbrechen (Ergebnis dann ebenfalls leer).
std::wstring Sha256(const std::wstring& pfad, std::stop_token stop = {});

} // namespace wd
