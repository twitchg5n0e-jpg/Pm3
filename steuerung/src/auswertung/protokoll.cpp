// =============================================================================
// CSV-Protokoll. Aufbau (Trennzeichen ";", Dezimalpunkt, UTF-8 mit BOM, damit Excel die Umlaute erkennt):
//
//   Zugpruefung - Pruefprotokoll
//   (leer)
//   PROBE / EINSTELLUNGEN / ERGEBNIS   je ein Block "Name;Wert;Einheit"
//   (leer)
//   MESSDATEN;<Anzahl> Punkte
//   Zeit;Weg;Kraft;Dehnung;Spannung    Spaltennamen
//   s;mm;N;%;MPa                       Einheiten
//   0.000;0.0000;1.277;0.0000;0.0255   ein Messpunkt pro Zeile, beliebig viele
//
// Eine neue Angabe: einfach eine Zeile in den passenden Block. Eine neue Messgroesse: in MESS_SPALTEN.
// =============================================================================
#include "auswertung/protokoll.hpp"

#include <cstdio>
#include <iterator>
#include <ostream>
#include <string>
#include <vector>

namespace {

struct Zeile {
    std::string name, wert, einheit;
};

// Zahl mit fester Anzahl Nachkommastellen, immer mit Punkt
std::string zahl(double wert, int stellen) {
    char text[48];
    std::snprintf(text, sizeof text, "%.*f", stellen, wert);
    return text;
}
std::string grenze(double wert, int stellen) { return wert > 0 ? zahl(wert, stellen) : "keine"; }
std::string oderNichtBestimmbar(double wert, int stellen) { return wert > 0 ? zahl(wert, stellen) : "nicht bestimmbar"; }

// Spalten der Messdaten: Name, Einheit, wie der Wert aus dem Messpunkt kommt, Nachkommastellen
struct Spalte {
    const char* name;
    const char* einheit;
    double Messpunkt::*feld;
    int stellen;
};
constexpr Spalte MESS_SPALTEN[] = {
    {"Zeit", "s", &Messpunkt::zeit, 3},
    {"Weg", "mm", &Messpunkt::weg, 4},
    {"Kraft", "N", &Messpunkt::kraft, 3},
    {"Dehnung", "%", &Messpunkt::dehnung, 4},
    {"Spannung", "MPa", &Messpunkt::spannung, 4},
};

void block(std::ostream& aus, const char* titel, const std::vector<Zeile>& zeilen) {
    aus << titel << "\n";
    for (const auto& z : zeilen) aus << z.name << ';' << z.wert << (z.einheit.empty() ? "" : ";" + z.einheit) << '\n';
    aus << '\n';
}

}  // namespace

namespace protokoll {

bool schreiben(Test& test, const Probe& probe, const Pruefparameter& parameter, bool mitKennwerte) {
    if (test.csv.is_open()) test.csv.close();
    std::ofstream aus(test.csvDatei, std::ios::trunc);
    if (!aus) return false;

    aus << "\xEF\xBB\xBF";   // UTF-8-BOM: Excel zeigt sonst "Ã¼" statt "ü"
    aus << "Zugprüfung – Prüfprotokoll\n\n";
    block(aus, "PROBE", {
        {"Prüfung", probe.name, ""},
        {"Datum", test.datum, ""},
        {"Material", probe.material, ""},
        {"Farbe", probe.farbe, ""},
        {"Probenlänge", zahl(probe.laenge, 2), "mm"},
        {"Breite", zahl(probe.breite, 2), "mm"},
        {"Dicke", zahl(probe.dicke, 2), "mm"},
        {"Querschnitt", zahl(probe.breite * probe.dicke, 3), "mm²"},
    });
    block(aus, "EINSTELLUNGEN", {
        {"Prüfgeschwindigkeit", zahl(parameter.geschwindigkeit, 2), "mm/min"},
        {"E-Modul-Geschwindigkeit", parameter.geschwindigkeitE > 0 ? zahl(parameter.geschwindigkeitE, 2) : "aus", "mm/min"},
        {"Vorkraft", zahl(parameter.vorkraft, 2), "N"},
        {"Messfrequenz", zahl(parameter.messfrequenz, 1), "Hz"},
        {"Grenze Dehnung", grenze(parameter.maxDehnung, 2), "%"},
        {"Grenze Weg", grenze(parameter.maxWeg, 2), "mm"},
        {"Grenze Kraft", grenze(parameter.maxKraft, 1), "N"},
        {"E-Modul-Bereich", zahl(einstellung::E_MODUL_VON_PROZENT, 2) + " - " + zahl(einstellung::E_MODUL_BIS_PROZENT, 2), "%"},
        {"Weg pro Motorschritt", zahl(pins::WEG_PRO_SCHRITT_MM, 6), "mm"},
    });
    std::vector<Zeile> ergebnis = {
        {"Ende", test.grund, ""},
        {"Messlänge L0", zahl(test.messlaenge, 3), "mm"},
        {"Höchstkraft Fmax", zahl(test.maxKraft, 2), "N"},
        {"Zugfestigkeit Rm", zahl(test.maxSpannung, 3), "MPa"},
        {"Dehnung bei Fmax", zahl(test.dehnungBeiMaxKraft, 3), "%"},
        {"Grösste Dehnung", zahl(test.maxDehnung, 3), "%"},
    };
    if (mitKennwerte) {
        ergebnis.push_back({"Bruch", test.bruch ? "ja" : "nein", ""});
        if (test.bruch) {
            ergebnis.push_back({"Bruchspannung", zahl(test.bruchSpannung, 3), "MPa"});
            ergebnis.push_back({"Bruchdehnung", zahl(test.bruchDehnung, 3), "%"});
        }
        ergebnis.push_back({"E-Modul", oderNichtBestimmbar(test.eModul, 0), "MPa"});
        ergebnis.push_back({"Dehngrenze Rp0.2", oderNichtBestimmbar(test.rp02, 3), "MPa"});
    }
    block(aus, "ERGEBNIS", ergebnis);

    aus << "MESSDATEN;" << test.reihe.size() << " Punkte;Dehnung ab Vorkraft, Kraft ab Testbeginn genullt\n";
    for (const auto& sp : MESS_SPALTEN) aus << sp.name << (&sp == std::end(MESS_SPALTEN) - 1 ? "\n" : ";");
    for (const auto& sp : MESS_SPALTEN) aus << sp.einheit << (&sp == std::end(MESS_SPALTEN) - 1 ? "\n" : ";");
    for (const auto& p : test.reihe)
        for (const auto& sp : MESS_SPALTEN) aus << zahl(p.*sp.feld, sp.stellen) << (&sp == std::end(MESS_SPALTEN) - 1 ? "\n" : ";");
    return static_cast<bool>(aus.flush());
}

}  // namespace protokoll
