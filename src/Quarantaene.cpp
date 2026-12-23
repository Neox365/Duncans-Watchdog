// Quarantaene.cpp – Dateien werden umbenannt (.quarantaene) und sind so nicht mehr startbar
#include "Quarantaene.h"
#include "Common.h"
#include "Json.h"
#include "Log.h"
#include "WatchdogEngine.h"

#include <tlhelp32.h>

namespace wd {

namespace {

std::wstring Ordner() {
    const std::wstring o = DatenOrdner() + L"\\quarantaene";
    CreateDirectoryW(o.c_str(), nullptr);
    return o;
}

std::wstring IndexPfad() { return Ordner() + L"\\index.json"; }

bool IndexSpeichern(const std::vector<QuarantaeneEintrag>& liste) {
    json::Wert w = json::Wert::Liste();
    for (const auto& e : liste) {
        json::Wert o = json::Wert::Objekt();
        o.Setzen(L"datei", json::Wert::Text(e.datei));
        o.Setzen(L"original", json::Wert::Text(e.original));
        o.Setzen(L"zeit", json::Wert::Text(e.zeit));
        w.Anhaengen(std::move(o));
    }
    return json::DateiSchreiben(IndexPfad(), w);
}

std::wstring Voll(const std::wstring& p) {
    wchar_t voll[2048], lang[2048];
    DWORD n = GetFullPathNameW(p.c_str(), 2048, voll, nullptr);
    if (!n || n >= 2048) return p;
    n = GetLongPathNameW(voll, lang, 2048); // 8.3-Kurznamen dürfen den Schutz nicht umgehen
    return n && n < 2048 ? lang : voll;
}

void ProzesseBeenden(const std::wstring& pfad) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, DateiName(pfad).c_str()) != 0) continue;
        const std::wstring p = WatchdogEngine::ProzessPfad(pe.th32ProcessID);
        if (Klein(Voll(p)) != Klein(pfad)) continue;
        std::wstring egal;
        if (WatchdogEngine::ProzessBeenden(pe.th32ProcessID, p, egal))
            if (HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pe.th32ProcessID)) {
                WaitForSingleObject(h, 3000);
                CloseHandle(h);
            }
    }
    CloseHandle(snap);
}

} // namespace

bool QuarantaeneErlaubt(const std::wstring& pfad) {
    if (pfad.size() < 4 || pfad[1] != L':') return false; // keine Netzwerk- oder relativen Pfade
    const std::wstring p = Klein(Voll(pfad));
    const DWORD attribute = GetFileAttributesW(p.c_str());
    if (attribute == INVALID_FILE_ATTRIBUTES || (attribute & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return false;

    bool ausfuehrbar = false;
    for (const wchar_t* e : {L".exe", L".com", L".scr", L".bat", L".cmd", L".vbs", L".js", L".ps1", L".dll", L".msi"}) {
        const std::wstring endung = e;
        if (p.size() > endung.size() && p.compare(p.size() - endung.size(), endung.size(), endung) == 0) ausfuehrbar = true;
    }
    if (!ausfuehrbar) return false;

    for (const wchar_t* v : {L"%SystemRoot%", L"%ProgramW6432%", L"%ProgramFiles(x86)%"}) {
        wchar_t b[MAX_PATH] = {};
        ExpandEnvironmentStringsW(v, b, MAX_PATH);
        const std::wstring gesperrt = Klein(b) + L"\\";
        // Windows\Temp ist kein Systemprogramm
        if (BeginntMit(p, gesperrt) && !Enthaelt(p, L"\\windows\\temp\\")) return false;
    }
    return !BeginntMit(p, Klein(OrdnerVon(EigenerExePfad())) + L"\\data\\") && p != Klein(EigenerExePfad());
}

bool QuarantaeneAufnehmen(const std::wstring& pfad, std::wstring& fehler) {
    if (!QuarantaeneErlaubt(pfad)) {
        fehler = L"Diese Datei ist geschützt oder nicht mehr vorhanden.";
        return false;
    }
    const std::wstring voll = Voll(pfad);
    bool lesbar = false;
    auto liste = QuarantaeneListe(&lesbar);
    if (!lesbar) { // nicht überschreiben: darin steht, woher die anderen Dateien stammen
        fehler = L"Das Quarantäne-Verzeichnis ist gerade gesperrt. Versuch es gleich noch einmal.";
        return false;
    }
    ProzesseBeenden(voll);

    SYSTEMTIME t;
    GetLocalTime(&t);
    const std::wstring datei = std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(t.wSecond) + L"-" + DateiName(voll) + L".quarantaene";
    // Erst den Index schreiben: so ist nie eine Datei ohne Herkunftsvermerk in der Quarantäne
    liste.push_back({datei, voll, ZeitText(t, true)});
    if (!IndexSpeichern(liste)) {
        fehler = L"Das Quarantäne-Verzeichnis ist nicht beschreibbar.";
        return false;
    }
    if (!MoveFileExW(voll.c_str(), (Ordner() + L"\\" + datei).c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH)) {
        const DWORD code = GetLastError();
        liste.pop_back();
        IndexSpeichern(liste);
        fehler = L"Die Datei konnte nicht verschoben werden (Fehler " + std::to_wstring(code) +
                 L"). Läuft sie noch oder braucht sie Administratorrechte?";
        return false;
    }
    log::Warnung(L"In Quarantäne verschoben: " + voll);
    return true;
}

bool QuarantaeneWiederherstellen(const std::wstring& datei, std::wstring& fehler) {
    bool lesbar = false;
    auto liste = QuarantaeneListe(&lesbar);
    for (size_t i = 0; i < liste.size(); ++i) {
        if (liste[i].datei != datei) continue;
        if (!MoveFileExW((Ordner() + L"\\" + datei).c_str(), liste[i].original.c_str(), MOVEFILE_COPY_ALLOWED)) {
            fehler = L"Wiederherstellen nicht möglich. Der Zielordner fehlt oder dort liegt schon eine Datei:\n" + liste[i].original;
            return false;
        }
        log::Warnung(L"Aus Quarantäne wiederhergestellt: " + liste[i].original);
        liste.erase(liste.begin() + static_cast<ptrdiff_t>(i));
        IndexSpeichern(liste);
        return true;
    }
    fehler = lesbar ? L"Der Eintrag wurde nicht gefunden." : L"Das Quarantäne-Verzeichnis ist gerade gesperrt. Versuch es gleich noch einmal.";
    return false;
}

bool QuarantaeneLoeschen(const std::wstring& datei, std::wstring& fehler) {
    bool lesbar = false;
    auto liste = QuarantaeneListe(&lesbar);
    for (size_t i = 0; i < liste.size(); ++i) {
        if (liste[i].datei != datei) continue;
        if (!DeleteFileW((Ordner() + L"\\" + datei).c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) {
            fehler = L"Die Datei konnte nicht gelöscht werden.";
            return false;
        }
        log::Warnung(L"Endgültig gelöscht: " + liste[i].original);
        liste.erase(liste.begin() + static_cast<ptrdiff_t>(i));
        IndexSpeichern(liste);
        return true;
    }
    fehler = lesbar ? L"Der Eintrag wurde nicht gefunden." : L"Das Quarantäne-Verzeichnis ist gerade gesperrt. Versuch es gleich noch einmal.";
    return false;
}

std::vector<QuarantaeneEintrag> QuarantaeneListe(bool* lesbar) {
    std::vector<QuarantaeneEintrag> r;
    json::Lesestatus status;
    auto w = json::DateiLesen(IndexPfad(), &status, lesbar ? 10 : 1);
    if (lesbar) {
        *lesbar = status != json::Lesestatus::Gesperrt;
        if (status == json::Lesestatus::Defekt) {
            json::DefektSichern(IndexPfad());
            log::Fehler(L"Das Quarantäne-Verzeichnis ist beschädigt – eine Kopie liegt als index.json.defekt daneben.");
        }
    }
    if (!w || !w->IstListe()) return r;
    for (const auto& o : w->Elemente()) {
        auto text = [&](const wchar_t* k) { const json::Wert* v = o.Finde(k); return v ? v->AlsText() : std::wstring(); };
        const std::wstring datei = text(L"datei");
        // Nur reine Dateinamen zulassen, damit der Index nichts außerhalb des Ordners anfassen kann
        if (!datei.empty() && datei.find_first_of(L"\\/:") == std::wstring::npos) r.push_back({datei, text(L"original"), text(L"zeit")});
    }
    return r;
}

} // namespace wd
