// Schnueffler.cpp – Faustregeln, kein Virenscanner. Es gibt bewusst kein "sicher sauber".
#include "Schnueffler.h"
#include "Common.h"
#include "Hash.h"
#include "WatchdogEngine.h"

#include <algorithm>

namespace wd {

namespace {

std::wstring Endung(const std::wstring& name) {
    const size_t p = name.find_last_of(L'.');
    return p == std::wstring::npos ? std::wstring() : name.substr(p);
}

bool EineVon(const std::wstring& e, std::initializer_list<const wchar_t*> liste) {
    return std::any_of(liste.begin(), liste.end(), [&](const wchar_t* x) { return e == x; });
}

// Nur der Rechnername: in vollständigen Download-Adressen stecken oft Zugangsschlüssel
std::wstring Rechner(const std::wstring& url) {
    const size_t s = url.find(L"://");
    if (s == std::wstring::npos) return {};
    std::wstring r = url.substr(s + 3, url.find_first_of(L"/?#", s + 3) - (s + 3));
    const size_t at = r.find_last_of(L'@');
    return at == std::wstring::npos ? r : r.substr(at + 1);
}

// Windows merkt sich bei Downloads die Quelle im Datenstrom "Zone.Identifier"
bool AusDemInternet(const std::wstring& pfad, std::wstring& quelle) {
    HANDLE h = CreateFileW((pfad + L":Zone.Identifier").c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    char b[4096];
    DWORD n = 0;
    const bool ok = ReadFile(h, b, sizeof(b), &n, nullptr) != FALSE;
    CloseHandle(h);
    if (!ok) return false;
    const std::wstring text = AusUtf8(std::string_view(b, n));
    auto wert = [&](const wchar_t* name) {
        const size_t p = text.find(name);
        if (p == std::wstring::npos) return std::wstring();
        const size_t von = p + wcslen(name);
        return text.substr(von, text.find_first_of(L"\r\n", von) - von);
    };
    const std::wstring zone = wert(L"ZoneId=");
    quelle = Rechner(wert(L"HostUrl="));
    if (quelle.empty()) quelle = Rechner(wert(L"ReferrerUrl="));
    return zone == L"3" || zone == L"4";
}

} // namespace

Befund Beschnuppern(const std::wstring& pfad, bool mitPruefsumme) {
    Befund r;
    r.pfad = pfad;
    const std::wstring name = Klein(DateiName(pfad));
    const std::wstring endung = Endung(name);
    auto grund = [&](int stufe, std::wstring text) {
        r.stufe = std::max(r.stufe, stufe);
        r.gruende.push_back(std::move(text));
    };

    WIN32_FILE_ATTRIBUTE_DATA f{};
    if (!GetFileAttributesExW(pfad.c_str(), GetFileExInfoStandard, &f) || (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        grund(1, L"Die Datei lässt sich nicht lesen (oder ist ein Ordner).");
        return r;
    }
    const ULONGLONG bytes = (static_cast<ULONGLONG>(f.nFileSizeHigh) << 32) | f.nFileSizeLow;
    r.groesse = bytes >= 1048576 ? std::to_wstring(bytes / 1048576) + L" MB" : std::to_wstring((bytes + 1023) / 1024) + L" KB";

    const bool programm = EineVon(endung, {L".exe", L".scr", L".com", L".msi", L".dll", L".cpl", L".sys", L".msix", L".appx"});
    const bool skript = EineVon(endung, {L".bat", L".cmd", L".ps1", L".vbs", L".vbe", L".js", L".jse", L".wsf", L".wsh", L".hta",
                                         L".reg", L".lnk", L".jar", L".scf", L".url", L".chm"});
    r.ausfuehrbar = programm || skript;

    // Tarnungen
    const std::wstring ohne = name.substr(0, name.size() - endung.size());
    std::wstring davor = Endung(ohne);
    while (!davor.empty() && davor.back() == L' ') davor.pop_back();
    if (r.ausfuehrbar && EineVon(davor, {L".pdf", L".doc", L".docx", L".xls", L".xlsx", L".jpg", L".jpeg", L".png", L".gif", L".txt",
                                         L".mp3", L".mp4", L".zip"}))
        grund(2, L"Getarnt: sieht aus wie " + davor + L", ist aber " + endung + L".");
    // Steuerzeichen für die Schreibrichtung (RLO u. a.) als Zahlen, damit sie nicht im Quelltext stehen
    static const wchar_t kVerdreher[] = {0x202E, 0x202D, 0x2067, 0};
    if (DateiName(pfad).find_first_of(kVerdreher) != std::wstring::npos)
        grund(2, L"Der Name enthält unsichtbare Zeichen, die die Endung verdrehen.");
    if (r.ausfuehrbar && name.find(L"          ") != std::wstring::npos)
        grund(2, L"Viele Leerzeichen im Namen verstecken die echte Endung.");

    std::wstring quelle;
    const bool internet = AusDemInternet(pfad, quelle);
    r.herkunft = internet ? (quelle.empty() ? std::wstring(L"Aus dem Internet (Adresse unbekannt)") : L"Aus dem Internet: " + quelle)
                          : std::wstring(L"Keine Internet-Markierung gefunden");

    if (programm) {
        const SignaturInfo s = WatchdogEngine::SignaturPruefen(pfad);
        r.signatur = SignaturText(s);
        if (!s.herausgeber.empty()) r.signatur += L" von " + s.herausgeber;
        if (s.status == SignaturStatus::Ungueltig) grund(2, L"Die Signatur ist ungültig – die Datei kann verändert worden sein.");
        else if (s.status == SignaturStatus::Unbekannt)
            grund(1, L"Die Signatur ließ sich gerade nicht prüfen, vielleicht ist die Datei noch in Benutzung. Versuch es gleich noch einmal.");
        else if (!s.IstSigniert()) grund(1, L"Programm ohne Signatur: niemand steht mit seinem Namen dafür ein.");
    } else {
        r.signatur = L"Bei dieser Dateiart nicht üblich";
    }
    if (skript) grund(1, L"Das ist ein Skript oder eine Verknüpfung: Ein Doppelklick führt Befehle aus.");
    if (EineVon(endung, {L".docm", L".xlsm", L".pptm", L".dotm", L".xlam"}))
        grund(1, L"Office-Datei mit Makros: Makros nur aktivieren, wenn du sie erwartest.");
    if (EineVon(endung, {L".iso", L".img", L".vhd", L".vhdx"}))
        grund(1, L"Abbild-Datei: Darin versteckte Programme tragen oft keine Internet-Markierung.");
    if (EineVon(endung, {L".zip", L".rar", L".7z"}))
        grund(0, L"Archiv: In den Inhalt schaut er nicht hinein.");
    if (internet && r.ausfuehrbar && r.stufe > 0) grund(r.stufe, L"Und sie kommt aus dem Internet.");

    // Riesige Dateien würden das Schnüffeln minutenlang aufhalten
    if (mitPruefsumme && bytes > 1ULL << 30) grund(0, L"Über 1 GB groß: Die Prüfsumme lässt er aus.");
    else if (mitPruefsumme) r.sha = Sha256(pfad);
    return r;
}

} // namespace wd
