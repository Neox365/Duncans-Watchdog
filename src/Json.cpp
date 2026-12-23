// Json.cpp – Implementierung des minimalen JSON-Parsers
#include "Json.h"
#include "Common.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace wd::json {

const Wert* Wert::Finde(const std::wstring& schluessel) const {
    for (const auto& [k, v] : m_objekt)
        if (k == schluessel) return &v;
    return nullptr;
}

void Wert::Setzen(const std::wstring& schluessel, Wert w) {
    m_typ = Typ::Objekt;
    for (auto& [k, v] : m_objekt)
        if (k == schluessel) { v = std::move(w); return; }
    m_objekt.emplace_back(schluessel, std::move(w));
}

namespace {

void TextMaskieren(std::string& aus, const std::wstring& s) {
    aus += '"';
    for (char c : NachUtf8(s)) {
        switch (c) {
        case '"':  aus += "\\\""; break;
        case '\\': aus += "\\\\"; break;
        case '\n': aus += "\\n"; break;
        case '\r': aus += "\\r"; break;
        case '\t': aus += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char b[8];
                std::snprintf(b, sizeof(b), "\\u%04x", c);
                aus += b;
            } else {
                aus += c;
            }
        }
    }
    aus += '"';
}

class Leser {
public:
    explicit Leser(const std::string& s) : m_s(s) {}

    std::optional<Wert> Dokument() {
        Leerraum();
        auto w = WertLesen(0);
        Leerraum();
        if (!w || m_p != m_s.size()) return std::nullopt;
        return w;
    }

private:
    const std::string& m_s;
    size_t m_p = 0;

    void Leerraum() {
        while (m_p < m_s.size() && (m_s[m_p] == ' ' || m_s[m_p] == '\t' || m_s[m_p] == '\n' || m_s[m_p] == '\r'))
            ++m_p;
    }

    bool Wort(const char* w) {
        size_t n = std::strlen(w);
        if (m_s.compare(m_p, n, w) != 0) return false;
        m_p += n;
        return true;
    }

    std::optional<Wert> WertLesen(int tiefe) {
        if (tiefe > 64 || m_p >= m_s.size()) return std::nullopt;
        char c = m_s[m_p];
        if (c == '{') return ObjektLesen(tiefe);
        if (c == '[') return ListeLesen(tiefe);
        if (c == '"') {
            auto t = TextLesen();
            if (!t) return std::nullopt;
            return Wert::Text(*t);
        }
        if (Wort("true"))  return Wert::Bool(true);
        if (Wort("false")) return Wert::Bool(false);
        if (Wort("null"))  return Wert();
        // Zahl
        const char* start = m_s.c_str() + m_p;
        char* ende = nullptr;
        double d = std::strtod(start, &ende);
        if (ende == start) return std::nullopt;
        m_p += static_cast<size_t>(ende - start);
        return Wert::Zahl(d);
    }

    std::optional<std::wstring> TextLesen() {
        ++m_p; // "
        std::string roh;
        while (m_p < m_s.size()) {
            char c = m_s[m_p++];
            if (c == '"') return AusUtf8(roh);
            if (c != '\\') { roh += c; continue; }
            if (m_p >= m_s.size()) return std::nullopt;
            char e = m_s[m_p++];
            switch (e) {
            case '"': roh += '"'; break;
            case '\\': roh += '\\'; break;
            case '/': roh += '/'; break;
            case 'b': roh += '\b'; break;
            case 'f': roh += '\f'; break;
            case 'n': roh += '\n'; break;
            case 'r': roh += '\r'; break;
            case 't': roh += '\t'; break;
            case 'u': {
                if (m_p + 4 > m_s.size()) return std::nullopt;
                unsigned cp = static_cast<unsigned>(std::strtoul(m_s.substr(m_p, 4).c_str(), nullptr, 16));
                m_p += 4;
                // Surrogat-Paare zusammensetzen
                if (cp >= 0xD800 && cp <= 0xDBFF && m_p + 6 <= m_s.size() && m_s[m_p] == '\\' && m_s[m_p + 1] == 'u') {
                    unsigned lo = static_cast<unsigned>(std::strtoul(m_s.substr(m_p + 2, 4).c_str(), nullptr, 16));
                    if (lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        m_p += 6;
                    }
                }
                // als UTF-8 kodieren
                if (cp < 0x80) roh += static_cast<char>(cp);
                else if (cp < 0x800) { roh += static_cast<char>(0xC0 | (cp >> 6)); roh += static_cast<char>(0x80 | (cp & 0x3F)); }
                else if (cp < 0x10000) { roh += static_cast<char>(0xE0 | (cp >> 12)); roh += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); roh += static_cast<char>(0x80 | (cp & 0x3F)); }
                else { roh += static_cast<char>(0xF0 | (cp >> 18)); roh += static_cast<char>(0x80 | ((cp >> 12) & 0x3F)); roh += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); roh += static_cast<char>(0x80 | (cp & 0x3F)); }
                break;
            }
            default: return std::nullopt;
            }
        }
        return std::nullopt;
    }

    std::optional<Wert> ListeLesen(int tiefe) {
        ++m_p; // [
        Wert liste = Wert::Liste();
        Leerraum();
        if (m_p < m_s.size() && m_s[m_p] == ']') { ++m_p; return liste; }
        for (;;) {
            Leerraum();
            auto w = WertLesen(tiefe + 1);
            if (!w) return std::nullopt;
            liste.Anhaengen(std::move(*w));
            Leerraum();
            if (m_p >= m_s.size()) return std::nullopt;
            if (m_s[m_p] == ',') { ++m_p; continue; }
            if (m_s[m_p] == ']') { ++m_p; return liste; }
            return std::nullopt;
        }
    }

    std::optional<Wert> ObjektLesen(int tiefe) {
        ++m_p; // {
        Wert obj = Wert::Objekt();
        Leerraum();
        if (m_p < m_s.size() && m_s[m_p] == '}') { ++m_p; return obj; }
        for (;;) {
            Leerraum();
            if (m_p >= m_s.size() || m_s[m_p] != '"') return std::nullopt;
            auto k = TextLesen();
            if (!k) return std::nullopt;
            Leerraum();
            if (m_p >= m_s.size() || m_s[m_p] != ':') return std::nullopt;
            ++m_p;
            Leerraum();
            auto w = WertLesen(tiefe + 1);
            if (!w) return std::nullopt;
            obj.Setzen(*k, std::move(*w));
            Leerraum();
            if (m_p >= m_s.size()) return std::nullopt;
            if (m_s[m_p] == ',') { ++m_p; continue; }
            if (m_s[m_p] == '}') { ++m_p; return obj; }
            return std::nullopt;
        }
    }
};

} // namespace

std::string Wert::NachText(int einzug) const {
    std::string aus;
    std::string pad(static_cast<size_t>(einzug + 2), ' ');
    std::string padEnde(static_cast<size_t>(einzug), ' ');
    switch (m_typ) {
    case Typ::Null: aus = "null"; break;
    case Typ::Bool: aus = m_bool ? "true" : "false"; break;
    case Typ::Zahl: {
        char b[64];
        std::snprintf(b, sizeof(b), "%.15g", m_zahl);
        aus = b;
        break;
    }
    case Typ::Text: TextMaskieren(aus, m_text); break;
    case Typ::Liste:
        if (m_liste.empty()) { aus = "[]"; break; }
        aus = "[\n";
        for (size_t i = 0; i < m_liste.size(); ++i) {
            aus += pad + m_liste[i].NachText(einzug + 2);
            aus += (i + 1 < m_liste.size()) ? ",\n" : "\n";
        }
        aus += padEnde + "]";
        break;
    case Typ::Objekt:
        if (m_objekt.empty()) { aus = "{}"; break; }
        aus = "{\n";
        for (size_t i = 0; i < m_objekt.size(); ++i) {
            aus += pad;
            TextMaskieren(aus, m_objekt[i].first);
            aus += ": " + m_objekt[i].second.NachText(einzug + 2);
            aus += (i + 1 < m_objekt.size()) ? ",\n" : "\n";
        }
        aus += padEnde + "}";
        break;
    }
    return aus;
}

std::optional<Wert> Parsen(const std::string& utf8) {
    std::string s = utf8;
    if (s.size() >= 3 && static_cast<unsigned char>(s[0]) == 0xEF && static_cast<unsigned char>(s[1]) == 0xBB &&
        static_cast<unsigned char>(s[2]) == 0xBF)
        s.erase(0, 3); // BOM entfernen
    return Leser(s).Dokument();
}

std::optional<Wert> DateiLesen(const std::wstring& pfad, Lesestatus* status, int versuche) {
    Lesestatus egal = Lesestatus::Gesperrt;
    Lesestatus& s = status ? *status : egal;
    s = Lesestatus::Gesperrt;
    for (int i = 0; i < versuche; ++i) {
        if (i) Sleep(40);
        // Alle Freigaben erlauben: sonst scheitert das Lesen schon, wenn ein Editor oder Virenscanner sie offen hat
        HANDLE h = CreateFileW(pfad.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            const DWORD f = GetLastError();
            s = f == ERROR_FILE_NOT_FOUND || f == ERROR_PATH_NOT_FOUND ? Lesestatus::Fehlt : Lesestatus::Gesperrt;
            if (s == Lesestatus::Fehlt) return std::nullopt;
            continue;
        }
        LARGE_INTEGER groesse{};
        std::string inhalt;
        bool gelesenOk = true;
        if (GetFileSizeEx(h, &groesse) && groesse.QuadPart > 0 && groesse.QuadPart < 16 * 1024 * 1024) {
            inhalt.resize(static_cast<size_t>(groesse.QuadPart));
            DWORD gelesen = 0;
            gelesenOk = ReadFile(h, inhalt.data(), static_cast<DWORD>(inhalt.size()), &gelesen, nullptr) != FALSE;
            inhalt.resize(gelesenOk ? gelesen : 0);
        }
        CloseHandle(h);
        if (!gelesenOk) {
            s = Lesestatus::Gesperrt;
            continue;
        }
        if (auto w = Parsen(inhalt)) {
            s = Lesestatus::Ok;
            return w;
        }
        s = Lesestatus::Defekt; // vielleicht schreibt gerade jemand: noch einmal versuchen
    }
    return std::nullopt;
}

void DefektSichern(const std::wstring& pfad) {
    CopyFileW(pfad.c_str(), (pfad + L".defekt").c_str(), FALSE);
}

bool DateiSchreiben(const std::wstring& pfad, const Wert& wert) {
    std::string text = wert.NachText() + "\n";
    std::wstring tmp = pfad + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD geschrieben = 0;
    BOOL ok = WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &geschrieben, nullptr);
    FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok || geschrieben != text.size()) { DeleteFileW(tmp.c_str()); return false; }
    // Hat gerade jemand die alte Datei offen (Virenscanner, Editor), klappt das Ersetzen erst einen Moment später
    for (int i = 0; i < 5; ++i) {
        if (i) Sleep(40);
        if (MoveFileExW(tmp.c_str(), pfad.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
    }
    DeleteFileW(tmp.c_str());
    return false;
}

} // namespace wd::json
