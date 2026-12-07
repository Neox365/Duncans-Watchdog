// Log.h – einfache, thread-sichere Protokollierung nach ./data/watchdog.log
#pragma once

#include <string_view>

namespace wd::log {

// Schreibt eine Zeile mit Zeitstempel. Ab 2 MB wird die Datei nach watchdog.old.log rotiert.
void Schreiben(std::wstring_view ebene, std::wstring_view text);

inline void Info(std::wstring_view t)    { Schreiben(L"INFO ", t); }
inline void Warnung(std::wstring_view t) { Schreiben(L"WARN ", t); }
inline void Alarm(std::wstring_view t)   { Schreiben(L"ALARM", t); }
inline void Fehler(std::wstring_view t)  { Schreiben(L"FEHLER", t); }

} // namespace wd::log
