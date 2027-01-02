// Befehle.cpp – Faustregeln für typische Angriffsbefehle. Lieber wenige, eindeutige Muster als viel Gebell.
#include "Befehle.h"
#include "Common.h"

#include <shellapi.h>
#include <wincrypt.h>

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace wd {

namespace {

bool EinesVon(const std::wstring& text, std::initializer_list<const wchar_t*> muster) {
    for (const wchar_t* m : muster)
        if (Enthaelt(text, m)) return true;
    return false;
}

// Steht das Wort allein, also nicht als Teil eines längeren Namens?
bool AlsWort(const std::wstring& text, const std::wstring& wort) {
    auto teil = [](wchar_t c) { return iswalnum(c) || c == L'_' || c == L'-'; };
    for (size_t p = text.find(wort); p != std::wstring::npos; p = text.find(wort, p + 1)) {
        const size_t ende = p + wort.size();
        if ((p == 0 || !teil(text[p - 1])) && (ende >= text.size() || !teil(text[ende]))) return true;
    }
    return false;
}

std::vector<std::wstring> Teile(const std::wstring& zeile) {
    std::vector<std::wstring> r;
    int n = 0;
    if (wchar_t** t = zeile.empty() ? nullptr : CommandLineToArgvW(zeile.c_str(), &n)) {
        r.assign(t, t + n);
        LocalFree(t);
    }
    return r;
}

// PowerShell-Parameter dürfen abgekürzt werden: "-enc", "-w", auch mit "/" oder Gedankenstrich
bool IstParameter(const std::wstring& teil, const wchar_t* name, size_t mindestens) {
    if (teil.size() < 1 + mindestens || !wcschr(L"-/\u2013\u2014\u2015", teil[0])) return false;
    return BeginntMit(name, std::wstring_view(teil).substr(1));
}

// Base64 mit UTF-16-Text, wie ihn -EncodedCommand erwartet. Leer = nicht lesbar.
std::wstring Entschluesseln(const std::wstring& base64) {
    DWORD n = 0;
    if (!CryptStringToBinaryW(base64.c_str(), 0, CRYPT_STRING_BASE64, nullptr, &n, nullptr, nullptr) || n < 2) return {};
    std::vector<BYTE> d(n);
    if (!CryptStringToBinaryW(base64.c_str(), 0, CRYPT_STRING_BASE64, d.data(), &n, nullptr, nullptr)) return {};
    std::wstring r(n / 2, L'\0');
    memcpy(r.data(), d.data(), r.size() * sizeof(wchar_t));
    return r;
}

// Übliche Verschleierung entfernen: d`ownload, 'down'+'load'
std::wstring Glaetten(const std::wstring& s) {
    std::wstring r;
    for (wchar_t c : Klein(s))
        if (c != L'`' && c != L'^') r += c == L'\t' || c == L'\r' || c == L'\n' ? L' ' : c;
    for (const wchar_t* naht : {L"'+'", L"' + '", L"\"+\"", L"\" + \""})
        for (size_t p; (p = r.find(naht)) != std::wstring::npos;) r.erase(p, wcslen(naht));
    return r;
}

Befehlsbefund PowerShell(const std::wstring& zeile) {
    bool versteckt = false, kodiert = false, unlesbar = false;
    std::wstring text = zeile;
    const auto teile = Teile(zeile);
    for (size_t i = 1; i < teile.size(); ++i) {
        const std::wstring t = Klein(teile[i]);
        if (IstParameter(t, L"command", 1) || IstParameter(t, L"file", 1)) break; // ab hier gehört alles zum Befehl
        const std::wstring naechstes = i + 1 < teile.size() ? teile[i + 1] : std::wstring();
        if (IstParameter(t, L"windowstyle", 1)) {
            versteckt = versteckt || naechstes == L"1" || BeginntMit(L"hidden", Klein(naechstes).empty() ? L"-" : Klein(naechstes));
            ++i;
        } else if (IstParameter(t, L"encodedcommand", 1) || IstParameter(t, L"ec", 2)) {
            kodiert = true;
            const std::wstring klar = Entschluesseln(naechstes);
            unlesbar = klar.empty();
            text += L" " + klar;
            break;
        }
    }
    text = Glaetten(text);

    // "-Disable… $false" schaltet den Schutz gerade wieder ein
    const bool schaltetEin = Enthaelt(text, L"$false") && !EinesVon(text, {L"$true", L" 1"});
    if ((Enthaelt(text, L"add-mppreference") && Enthaelt(text, L"-exclusion")) ||
        (Enthaelt(text, L"set-mppreference") && ((Enthaelt(text, L"-disable") && !schaltetEin) || Enthaelt(text, L"-exclusion"))))
        return {2, L"PowerShell will den Windows Defender abschwächen (Schutz aus oder Ausnahme anlegen)."};
    if (Enthaelt(text, L"win32_shadowcopy") && EinesVon(text, {L"delete", L"remove-"}))
        return {2, L"Löscht die Sicherungskopien von Windows. Das tun Verschlüsselungstrojaner kurz vor dem Zuschlagen."};

    const bool laden = EinesVon(text, {L"downloadstring", L"downloaddata", L"downloadfile", L"invoke-webrequest", L"invoke-restmethod",
                                       L"start-bitstransfer", L"net.webclient", L"net.http.httpclient"}) ||
                       ((AlsWort(text, L"iwr") || AlsWort(text, L"irm") || AlsWort(text, L"curl") || AlsWort(text, L"wget")) &&
                        EinesVon(text, {L"http:", L"https:", L"| iex", L"|iex"}));
    const bool sofort = AlsWort(text, L"iex") || AlsWort(text, L"invoke-expression") || Enthaelt(text, L"[scriptblock]::create");
    const bool speicher = EinesVon(text, {L"assembly]::load", L"virtualalloc"});
    const bool verpackt = Enthaelt(text, L"frombase64string");
    const bool startet = EinesVon(text, {L"start-process", L"invoke-item", L"shellexecute"}) || AlsWort(text, L"saps");

    if (laden && (sofort || speicher)) return {2, L"PowerShell lädt etwas aus dem Internet und führt es sofort aus."};
    if (verpackt && (sofort || speicher)) return {2, L"PowerShell packt versteckten Code aus und führt ihn sofort aus."};
    if (laden && startet && (versteckt || kodiert))
        return {2, L"PowerShell lädt unsichtbar ein Programm aus dem Internet und startet es."};
    if (laden && (versteckt || kodiert)) return {1, L"PowerShell lädt unsichtbar oder verschlüsselt etwas aus dem Internet."};
    if (unlesbar) return {1, L"PowerShell bekam einen verschlüsselten Befehl, den der Wachhund nicht lesen kann."};
    return {};
}

} // namespace

Befehlsbefund BefehlBeurteilen(const std::wstring& programm, const std::wstring& befehlszeile) {
    if (befehlszeile.empty()) return {};
    const std::wstring p = Klein(DateiName(programm));
    if (p == L"powershell.exe" || p == L"pwsh.exe") return PowerShell(befehlszeile);

    const std::wstring z = Glaetten(befehlszeile);
    const bool netz = EinesVon(z, {L"http:", L"https:"});
    const bool skript = EinesVon(z, {L"javascript:", L"vbscript:"});
    const Befehlsbefund sicherungen{2, L"Löscht die Sicherungskopien von Windows oder schaltet die Wiederherstellung ab. "
                                       L"Das tun Verschlüsselungstrojaner kurz vor dem Zuschlagen."};

    if (p == L"mshta.exe" && (netz || skript))
        return {2, L"mshta führt Code direkt aus dem Internet oder aus der Befehlszeile aus. Seriöse Programme tun das kaum."};
    if (p == L"rundll32.exe" && skript) return {2, L"rundll32 wird benutzt, um versteckt ein Skript auszuführen."};
    if (p == L"regsvr32.exe" && netz) return {2, L"regsvr32 lädt Code aus dem Internet und führt ihn aus."};
    if (p == L"certutil.exe") {
        if (netz && EinesVon(z, {L"urlcache", L"verifyctl"}))
            return {2, L"certutil wird als Downloader missbraucht. Dafür ist es nicht gedacht."};
        if (EinesVon(z, {L"-decode", L"/decode"})) return {1, L"certutil packt eine getarnte Datei aus."};
    }
    if (p == L"bitsadmin.exe" && netz && Enthaelt(z, L"/transfer")) return {1, L"bitsadmin lädt im Hintergrund eine Datei herunter."};
    if (p == L"msiexec.exe" && netz) {
        for (const auto& t : Teile(befehlszeile))
            if (BeginntMit(Klein(t), L"/q") || BeginntMit(Klein(t), L"-q"))
                return {2, L"Ein Installationspaket wird unsichtbar direkt aus dem Internet installiert."};
        return {1, L"Ein Installationspaket wird direkt aus dem Internet installiert."};
    }
    if ((p == L"wscript.exe" || p == L"cscript.exe") && (netz || EinesVon(z, {L"\\temp\\", L"\\downloads\\"})))
        return {1, L"Ein Skript aus Temp, Downloads oder dem Internet wird ausgeführt."};

    if (p == L"vssadmin.exe" && Enthaelt(z, L"shadows") && AlsWort(z, L"delete")) return sicherungen;
    if (p == L"wmic.exe") {
        if (Enthaelt(z, L"shadowcopy") && AlsWort(z, L"delete")) return sicherungen;
        if (Enthaelt(z, L"process") && AlsWort(z, L"call") && AlsWort(z, L"create"))
            return {1, L"Ein Programm wird über den Umweg WMI gestartet. Das verschleiert, wer es gestartet hat."};
    }
    if (p == L"wbadmin.exe" && AlsWort(z, L"delete") && EinesVon(z, {L"catalog", L"backup"})) return sicherungen;
    if (p == L"bcdedit.exe" && ((Enthaelt(z, L"recoveryenabled") && AlsWort(z, L"no")) || Enthaelt(z, L"ignoreallfailures"))) return sicherungen;
    if (p == L"reg.exe" && AlsWort(z, L"add") && Enthaelt(z, L"windows defender") && EinesVon(z, {L"disable", L"exclusions"}))
        return {2, L"Ein Befehl will den Windows Defender über die Registry abschwächen."};
    return {};
}

namespace {

// Erstes Wort als nackter Programmname: "C:\...\PowerShell.exe" -c … -> powershell
std::wstring ErstesWort(const std::wstring& zeile) {
    size_t ende;
    std::wstring w;
    if (zeile[0] == L'"') {
        ende = zeile.find(L'"', 1);
        w = zeile.substr(1, ende == std::wstring::npos ? ende : ende - 1);
    } else {
        ende = zeile.find_first_of(L" \t");
        w = zeile.substr(0, ende);
    }
    w = Klein(DateiName(w));
    if (w.size() > 4 && w.compare(w.size() - 4, 4, L".exe") == 0) w.resize(w.size() - 4);
    return w;
}

constexpr const wchar_t* kWerkzeuge[] = {L"powershell", L"pwsh", L"mshta", L"rundll32", L"regsvr32", L"certutil", L"bitsadmin", L"msiexec",
                                         L"wscript", L"cscript", L"vssadmin", L"wmic", L"wbadmin", L"bcdedit", L"reg"};

bool WieBefehl(const std::wstring& wort, bool& powershell) {
    for (const wchar_t* w : kWerkzeuge)
        if (wort == w) return true;
    for (const wchar_t* w : {L"cmd", L"conhost", L"start", L"forfiles", L"curl", L"explorer", L"wt", L"runas", L"%comspec%"})
        if (wort == w) return true;
    for (const wchar_t* w : {L"iex", L"invoke-expression", L"irm", L"iwr", L"wget", L"invoke-webrequest", L"invoke-restmethod",
                             L"start-bitstransfer", L"set-mppreference", L"add-mppreference", L"start-process", L"get-wmiobject", L"gwmi"})
        if (BeginntMit(wort, w) && (wort.size() == wcslen(w) || !iswalnum(wort[wcslen(w)]))) return powershell = true;
    // Eine Klammer allein sagt nichts, so beginnt auch gewöhnlicher Quelltext
    if (wort.size() > 1 && wort[0] == L'(')
        return BeginntMit(wort, L"(new-object") || BeginntMit(wort, L"([") ? powershell = true : WieBefehl(wort.substr(1), powershell);
    return powershell = !wort.empty() && wcschr(L"$&[.", wort[0]) != nullptr;
}

Befehlsbefund ZeileBeurteilen(const std::wstring& roh) {
    std::wstring zeile;
    for (wchar_t c : roh)
        if (c != L'^') zeile += c; // cmd-Verschleierung: po^wershell
    bool powershell = false;
    if (!WieBefehl(ErstesWort(zeile), powershell)) return {};

    Befehlsbefund bester;
    auto merken = [&](Befehlsbefund b) {
        if (b.stufe > bester.stufe) bester = std::move(b);
    };
    const std::wstring klein = Klein(zeile);
    // Jedes genannte Werkzeug beurteilen, auch wenn cmd oder conhost davorsteht
    for (const wchar_t* w : kWerkzeuge) {
        const size_t p = klein.find(w);
        if (p == std::wstring::npos || !AlsWort(klein, w)) continue;
        // Der Rest hinter dem Programmnamen, ohne ".exe" und schließendes Anführungszeichen
        size_t ab = p + wcslen(w);
        if (klein.compare(ab, 4, L".exe") == 0) ab += 4;
        if (ab < zeile.size() && zeile[ab] == L'"') ++ab;
        merken(BefehlBeurteilen(std::wstring(w) + L".exe", std::wstring(w) + L" " + zeile.substr(ab)));
    }
    if (powershell || BeginntMit(klein, L"curl") || BeginntMit(klein, L"start"))
        merken(BefehlBeurteilen(L"powershell.exe", L"powershell -command " + zeile));

    // Fremder Server statt Webadresse, etwa rundll32 \\host@80\x.dll
    if (EinesVon(klein, {L"@ssl\\", L"@80\\", L"@443\\", L"davwwwroot"}) && EinesVon(klein, {L"rundll32", L"regsvr32", L"mshta", L"script"}))
        merken({2, L"Der Befehl startet Code direkt von einem fremden Server."});
    // cmd /c curl … -o x.exe && x.exe
    // (ein einzelnes & ohne Leerzeichen gehört meist zur Webadresse)
    if ((AlsWort(klein, L"curl") || AlsWort(klein, L"certutil") || AlsWort(klein, L"bitsadmin")) && EinesVon(klein, {L"http:", L"https:"})) {
        size_t danach = std::wstring::npos;
        for (const wchar_t* t : {L"&&", L" & ", L"|"}) danach = std::min(danach, klein.find(t));
        if (danach != std::wstring::npos) {
            const std::wstring rest = klein.substr(danach);
            if (AlsWort(rest, L"cmd") || EinesVon(rest, {L".exe", L".msi", L".bat", L".cmd", L".vbs", L".js", L".hta", L".ps1"}))
                merken({2, L"Der Befehl lädt etwas aus dem Internet und führt es sofort aus."});
        }
    }
    return bester;
}

} // namespace

Befehlsbefund TextBeurteilen(const std::wstring& text, std::wstring& zeile) {
    Befehlsbefund bester;
    std::wstring alles; // Befehle über mehrere Zeilen, etwa $x = … und darunter iex $x
    auto pruefen = [&](const std::wstring& z) {
        Befehlsbefund b = ZeileBeurteilen(z);
        if (b.stufe <= bester.stufe) return;
        bester = std::move(b);
        zeile = z;
    };
    for (size_t p = 0; p < text.size() && bester.stufe < 2;) {
        size_t ende = text.find_first_of(L"\r\n", p);
        if (ende == std::wstring::npos) ende = text.size();
        size_t a = p;
        while (a < ende && (iswspace(text[a]) || iswcntrl(text[a]) || text[a] == 0x200B || text[a] == 0xFEFF)) ++a;
        if (a < ende) {
            const std::wstring z = text.substr(a, ende - a);
            pruefen(z);
            if (alles.size() < 4000) alles += (alles.empty() ? L"" : L" ; ") + z;
        }
        p = ende + 1;
    }
    bool powershell = false;
    if (bester.stufe < 2 && !alles.empty() && alles.size() < 4000 && WieBefehl(ErstesWort(alles), powershell) && powershell) pruefen(alles);
    return bester;
}

bool IstBefehlsWerkzeug(const std::wstring& pfad) {
    std::wstring name = Klein(DateiName(pfad));
    if (name.size() > 4 && name.compare(name.size() - 4, 4, L".exe") == 0) name.resize(name.size() - 4);
    for (const wchar_t* k : {L"cmd", L"powershell", L"powershell_ise", L"pwsh", L"conhost", L"wt", L"windowsterminal", L"bash", L"sh",
                             L"wsl", L"py", L"pyw", L"node", L"electron", L"deno", L"bun", L"java", L"javaw", L"ruby", L"rubyw",
                             L"perl", L"php", L"wscript", L"cscript", L"mshta", L"rundll32", L"regsvr32", L"msiexec", L"wmic",
                             L"forfiles", L"pcalua", L"certutil", L"bitsadmin", L"schtasks", L"installutil", L"regasm", L"regsvcs",
                             L"msbuild"})
        if (name == k) return true;
    // python, pythonw, python3, python3.12 – aber nicht das Installationsprogramm python-3.12.1-amd64
    if (BeginntMit(name, L"python") && name.find_first_not_of(L"w.0123456789", 6) == std::wstring::npos) return true;
    return BeginntMit(name, L"autohotkey") || BeginntMit(name, L"autoit");
}

bool IstOneDriveAufraeumen(const std::wstring& befehlszeile) {
    // Nur exakt diese Form, alles andere könnte einen zweiten Befehl verstecken
    wchar_t system[MAX_PATH] = {}, lokal[MAX_PATH] = {};
    if (!GetSystemDirectoryW(system, MAX_PATH)) return false;
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", lokal, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    const std::wstring z = Klein(befehlszeile);
    const std::wstring ordner = Klein(lokal) + L"\\microsoft\\onedrive\\";
    for (const wchar_t* was : {L"del /q \"", L"rmdir /s /q \""}) {
        const std::wstring anfang = Klein(system) + L"\\cmd.exe /q /c " + was + ordner;
        if (!BeginntMit(z, anfang) || z.size() < anfang.size() + 2 || z.back() != L'"') continue;
        const std::wstring rest = z.substr(anfang.size(), z.size() - anfang.size() - 1);
        return rest.find_first_of(L"\"%&|<>^!/\r\n") == std::wstring::npos && !Enthaelt(rest, L"..");
    }
    return false;
}

std::wstring BefehlsKennung(const std::wstring& programm, const std::wstring& befehlszeile) {
    uint64_t h = 14695981039346656037ULL; // FNV-1a
    bool zahl = false;
    for (wchar_t c : Klein(DateiName(programm) + L"|" + befehlszeile)) {
        const bool ziffer = c >= L'0' && c <= L'9';
        if (ziffer && zahl) continue;
        zahl = ziffer;
        h = (h ^ (ziffer ? L'#' : c)) * 1099511628211ULL;
    }
    wchar_t b[20];
    swprintf_s(b, L"%016llx", h);
    return b;
}

} // namespace wd
