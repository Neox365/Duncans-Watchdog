// Hash.h – SHA-256 einer Datei (Windows CNG)
#pragma once

#include <string>

namespace wd {

// Hexadezimal, klein geschrieben; leer, wenn die Datei nicht lesbar ist.
std::wstring Sha256(const std::wstring& pfad);

} // namespace wd
