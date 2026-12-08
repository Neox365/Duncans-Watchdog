// Erklaerung.h – beantwortet zu jedem Fund in einem Satz: "Ist das schlimm?"
#pragma once

#include <string>

namespace wd {

struct Ereignis;
std::wstring Einschaetzung(const Ereignis& e);

} // namespace wd
