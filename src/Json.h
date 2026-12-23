// Json.h – minimaler, abhängigkeitsfreier JSON-Leser/-Schreiber (UTF-8 <-> std::wstring)
#pragma once

#include <string>
#include <vector>
#include <utility>
#include <optional>

namespace wd::json {

class Wert {
public:
    enum class Typ { Null, Bool, Zahl, Text, Liste, Objekt };

    Wert() = default;
    static Wert Bool(bool b)                 { Wert w; w.m_typ = Typ::Bool; w.m_bool = b; return w; }
    static Wert Zahl(double d)               { Wert w; w.m_typ = Typ::Zahl; w.m_zahl = d; return w; }
    static Wert Text(std::wstring s)         { Wert w; w.m_typ = Typ::Text; w.m_text = std::move(s); return w; }
    static Wert Liste()                      { Wert w; w.m_typ = Typ::Liste; return w; }
    static Wert Objekt()                     { Wert w; w.m_typ = Typ::Objekt; return w; }

    Typ typ() const { return m_typ; }
    bool IstObjekt() const { return m_typ == Typ::Objekt; }
    bool IstListe() const  { return m_typ == Typ::Liste; }

    bool AlsBool(bool standard = false) const          { return m_typ == Typ::Bool ? m_bool : standard; }
    double AlsZahl(double standard = 0) const          { return m_typ == Typ::Zahl ? m_zahl : standard; }
    const std::wstring& AlsText() const                { return m_text; }
    const std::vector<Wert>& Elemente() const          { return m_liste; }
    const std::vector<std::pair<std::wstring, Wert>>& Eintraege() const { return m_objekt; }

    // Objekt-Zugriff (nullptr, wenn Schlüssel fehlt)
    const Wert* Finde(const std::wstring& schluessel) const;
    void Setzen(const std::wstring& schluessel, Wert w);
    void Anhaengen(Wert w) { m_liste.push_back(std::move(w)); }

    // Serialisierung (eingerückt, UTF-8)
    std::string NachText(int einzug = 0) const;

private:
    Typ m_typ = Typ::Null;
    bool m_bool = false;
    double m_zahl = 0;
    std::wstring m_text;
    std::vector<Wert> m_liste;
    std::vector<std::pair<std::wstring, Wert>> m_objekt;
};

// Liest JSON aus UTF-8. Gibt std::nullopt bei Syntaxfehler zurück.
std::optional<Wert> Parsen(const std::string& utf8);

// Datei-Hilfen (atomares Schreiben über .tmp + MoveFileEx)
// Gesperrt oder defekt heißt nicht leer: Wer danach speichert, würde fremde Einträge überschreiben.
enum class Lesestatus { Ok, Fehlt, Gesperrt, Defekt };
// Versucht es bei gesperrten oder halb geschriebenen Dateien mehrmals (je 40 ms Abstand).
std::optional<Wert> DateiLesen(const std::wstring& pfad, Lesestatus* status = nullptr, int versuche = 5);
// Legt eine unlesbare Datei als "<name>.defekt" beiseite, bevor sie neu geschrieben wird
void DefektSichern(const std::wstring& pfad);
bool DateiSchreiben(const std::wstring& pfad, const Wert& wert);

} // namespace wd::json
