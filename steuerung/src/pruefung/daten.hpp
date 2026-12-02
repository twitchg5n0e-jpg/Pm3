#pragma once

// Einstellungen und Daten des Pruefstands: was eine Probe, ein Messpunkt und ein Test ist.
// Benutzt von main.cpp (Zustandsmaschine) und von auswertung/ (Kennwerte, CSV).

#include <chrono>
#include <fstream>
#include <string>
#include <vector>

#include "hardware/pins.hpp"

// =============================================================================
// Einstellungen – hier kann man Werte aendern
// =============================================================================
namespace einstellung {

constexpr char ZUG_RICHTUNG = 'r';                // Motor dreht beim Ziehen rechts ('r') oder links ('l')
constexpr double MESSFREQUENZ_HZ = 10;            // so oft pro Sekunde wird gemessen (= Messrate des HX711,
                                                  // schneller gibt nur doppelte Kraftwerte)
constexpr double MESSFREQUENZ_MAX_HZ = 50;        // hoechstens so oft
constexpr double GESCHWINDIGKEIT_MM_MIN = 5;      // Zuggeschwindigkeit, wenn nichts eingegeben wird
// Hoechste Geschwindigkeit ergibt sich aus pins::SCHRITT_PERIODE_MIN_US und pins::WEG_PRO_SCHRITT_MM
constexpr double GESCHWINDIGKEIT_MAX_MM_MIN = 60e6 * pins::WEG_PRO_SCHRITT_MM / pins::SCHRITT_PERIODE_MIN_US;
constexpr double HANDFAHRT_MM_MIN = 30;           // Geschwindigkeit beim Fahren mit den Tastern Up / Down
constexpr double HANDFAHRT_MAX_KRAFT_N = 5;       // Handfahrt haelt an, sobald die Waegezelle so viel Kraft misst (Zug
                                                  // oder Druck). Weiter geht es dann nur in die entlastende Richtung
constexpr double VORKRAFT_N = 1.0;                // ab dieser Kraft zaehlt die Dehnung (0 = sofort)
constexpr int OPTIK_GUELTIG_MS = 500;             // ein Kamerawert ist so lange gueltig
constexpr int WAEGEZELLE_AUSFALL_MS = 1000;       // so lange kein Kraftwert -> Fehler
constexpr double UEBERLAST_N = 1000;              // mehr Kraft -> Fehler
constexpr double E_MODUL_VON_PROZENT = 0.05;      // E-Modul wird zwischen 0.05 % ...
constexpr double E_MODUL_BIS_PROZENT = 0.25;      // ... und 0.25 % Dehnung berechnet
constexpr double E_MODUL_WEG_FAKTOR = 3;          // Sieht die Kamera nach so viel mal dem Weg, den 0.25 % Dehnung
                                                  // der Probenlaenge braucht, immer noch keine 0.25 %, wird trotzdem
                                                  // auf die Pruefgeschwindigkeit umgeschaltet (sonst faehrt der
                                                  // ganze Test mit 1 mm/min, z. B. Linien auf Papier statt auf einer Probe)
constexpr double BRUCH_KRAFT_ANTEIL = 0.5;        // Bruch = Kraft faellt unter 50 % der Hoechstkraft ...
constexpr double BRUCH_MIN_KRAFT_N = 10;          // ... aber erst, wenn die Hoechstkraft mindestens so gross war
                                                  // (sonst waere Rauschen am Anfang schon ein "Bruch")
constexpr double RP_VERSATZ_PROZENT = 0.2;        // Dehngrenze Rp0.2: 0.2 % plastische Dehnung
constexpr int KAMERA_AUSFALL_ABBRUCH_MS = 3000;   // so lange kein Linienabstand in der Pruefung -> Test abbrechen
constexpr double VORLAUF_MAX_WEG_MM = 5;          // Vorkraft nach so viel Motorweg nicht erreicht -> Test abbrechen
                                                  // (Probe rutscht, Klemme offen, Waegezelle falsch kalibriert)
constexpr double KRAFT_NEGATIV_N = 5;             // im Vorlauf mehr Druck als das -> Fehler (Waegezelle verpolt?)
constexpr bool MARKER_NOETIG = true;              // false = Test geht auch ohne Kamera
constexpr bool LINIEN_NOETIG = true;              // false = Test geht auch ohne bestaetigtes Linienpaar
constexpr const char* ORDNER_MESSUNGEN = "daten/messungen";   // hier werden die CSV-Dateien gespeichert
constexpr unsigned short BEFEHL_PORT = 7000;      // TCP-Port fuer Befehle vom Webserver (gleich wie in webserver/cpp_verbindung.py)
constexpr int STATUS_MS = 200;                    // so oft Zustand und Messwerte ans Netz (ausser in der Pruefung)

}  // namespace einstellung

// =============================================================================
// Daten
// =============================================================================
using Uhr = std::chrono::steady_clock;

// Alle Zustaende des Pruefstands
enum class Zustand { BEREIT, EINSPANNEN, KAMERA, NULLEN, PRUEFUNG, AUSWERTEN, ENDE, FEHLER };

// Die Probe, die geprueft wird
struct Probe {
    std::string name = "test";                 // Name des Tests = Name der CSV-Datei
    std::string material;                      // z. B. PLA
    std::string farbe;                         // Farbe der Probe, z. B. schwarz
    double laenge = 0, breite = 0, dicke = 0;  // in mm (laenge = Probenlaenge, nur zur Information
                                               // und als Ersatz, wenn die Kamera keine Messlaenge liefert)
    double spannungMPa(double kraft) const { return kraft / (breite * dicke); }  // Kraft -> Spannung in MPa
};

// Einstellungen fuer einen Test
struct Pruefparameter {
    double maxWeg = 0;       // Test endet bei diesem Weg (mm), 0 = keine Grenze
    double maxDehnung = 0;   // Test endet bei dieser Dehnung (%), 0 = keine Grenze
    double maxKraft = 0;  // Test endet bei dieser Kraft (N), 0 = keine Grenze
    double geschwindigkeit = einstellung::GESCHWINDIGKEIT_MM_MIN;  // mm/min
    double messfrequenz = einstellung::MESSFREQUENZ_HZ;            // Messungen pro Sekunde
    double vorkraft = einstellung::VORKRAFT_N;                     // N, ab hier zaehlt die Dehnung
    double geschwindigkeitE = 0;   // mm/min bis E_MODUL_BIS_PROZENT Dehnung, 0 = immer `geschwindigkeit`

    // Zeit pro Motorschritt fuer eine Geschwindigkeit in mm/min
    static double schrittPeriodeUs(double mmProMin) { return 60e6 * pins::WEG_PRO_SCHRITT_MM / mmProMin; }
    // Geschwindigkeit am Anfang des Tests
    double startGeschwindigkeit() const { return geschwindigkeitE > 0 ? geschwindigkeitE : geschwindigkeit; }
};

// Was schon eingegeben wurde. Erst wenn alles da ist, geht es weiter.
struct Eingabe {
    bool nameOk = false, probeOk = false, materialOk = false, maxWegOk = false;
    bool bestaetigt = false;  // Probe ist gut zu sehen
    bool marker = false;      // Kamera sieht die 4 Marker
    bool linien = false;      // Linienpaar ist auf dem Handy bestaetigt und wird verfolgt (sonst kein Weg)
    std::string ungueltig;    // zuletzt abgelehnte Einstellung (z. B. "geschwindigkeit"), "" = keine
    std::string ungueltigText;  // Hinweis dazu
};

// Die aktuellen Messwerte. Werden in jedem Durchlauf neu gelesen.
struct Messwerte {
    double kraftRoh = 0;          // Kraft von der Waegezelle (N)
    double kraftNull = 0;         // Kraft beim Nullen, wird abgezogen
    Uhr::time_point kraftZeit;    // wann der letzte Kraftwert kam

    bool optikDa = false;         // schon ein Wert von der Kamera da?
    double optik = 0;             // Abstand der zwei Linien auf der Probe, gemessen von der Kamera (mm)
    double optikNull = 0;         // Linienabstand beim Nullen, wird abgezogen
    Uhr::time_point optikZeit;    // wann der letzte Kamerawert kam

    // Kraft seit dem Nullen
    double kraft() const { return kraftRoh - kraftNull; }

    // Ist der letzte Kamerawert noch frisch? (sonst: Kamera verdeckt, Marker oder Linien nicht gefunden)
    bool optikAktuell() const {
        return optikDa && Uhr::now() - optikZeit < std::chrono::milliseconds(einstellung::OPTIK_GUELTIG_MS);
    }

    // Weg = wie viel weiter die zwei Linien seit dem Nullen auseinander sind (mm).
    // Faellt die Kamera kurz aus, bleibt der letzte Wert stehen (statt auf 0 zu springen, was in
    // der CSV und bei der Bruch-Erkennung falsch waere). Noch gar kein Kamerawert: 0.
    double weg() const { return optikDa ? optik - optikNull : 0; }  // TODO: bei Ausfall Weg vom Motor nehmen
};

// Eine einzelne Messung waehrend des Tests
struct Messpunkt {
    double zeit = 0, weg = 0, kraft = 0, dehnung = 0, spannung = 0;
};

// Alles zum laufenden (oder letzten) Test
struct Test {
    std::vector<Messpunkt> reihe;                                      // alle Messungen
    bool vorkraftErreicht = false;                                     // false = noch im Vorlauf
    bool bruch = false;                                                // Test endete mit Bruch
    bool schnell = false;                                              // schon auf Pruefgeschwindigkeit umgeschaltet
    double messlaenge = 0;                                             // L0 in mm (Linienabstand bei Vorkraft)
    double maxKraft = 0, maxSpannung = 0, maxDehnung = 0, eModul = 0;  // Ergebnis
    double dehnungBeiMaxKraft = 0;                                     // Dehnung bei Hoechstkraft (%)
    double bruchSpannung = 0, bruchDehnung = 0;                        // letzter Punkt vor dem Bruch
    double rp02 = 0;                                                   // Dehngrenze Rp0.2 (MPa), 0 = nicht bestimmbar
    std::string grund;                                                 // warum der Test aufgehoert hat
    std::ofstream csv;                                                 // offene CSV-Datei
    std::string csvDatei;                                              // Name der CSV-Datei
    std::string datum;                                                 // Start des Tests, fuer die CSV
    Uhr::time_point start, naechsteMessung;                            // Zeiten
};
