#pragma once
// =============================================================================
// Daten der Steuerung: Zustand, Probe, Einstellungen des Tests, Messwerte, laufender Test
// =============================================================================
// Es gibt von allem genau eines (ein Pruefstand, eine Probe, ein Test). Darum sind es einfache Variablen,
// die ueberall gelten (unten, angelegt in daten.cpp). Wer sie benutzt, bindet diese Datei ein.
#include <algorithm>
#include <chrono>
#include <fstream>
#include <string>
#include <vector>

#include "einstellungen.hpp"

using Uhr = std::chrono::steady_clock;

// Alle Zustaende des Pruefstands. Gewechselt wird nur in main.cpp (wechsle()).
enum class Zustand { BEREIT, EINSPANNEN, KAMERA, NULLEN, PRUEFUNG, AUSWERTEN, ENDE, FEHLER };

// Zustand als Text, z. B. "BEREIT"
const char* zustandName(Zustand z);

// Die Probe, die geprueft wird
struct Probe {
    std::string name = "test";                 // Name des Tests = Name der CSV-Datei
    std::string material;                      // z. B. PLA
    std::string farbe;                         // Farbe der Probe, z. B. schwarz
    double laenge = 0, breite = 0, dicke = 0;  // in mm (laenge = Probenlaenge, nur zur Information
                                               // und als Ersatz, wenn die Kamera keine Messlaenge liefert)
};

// Einstellungen fuer einen Test
struct Pruefparameter {
    double maxWeg = 0;       // Test endet bei diesem Weg (mm), 0 = keine Grenze
    double maxDehnung = 0;   // Test endet bei dieser Dehnung (%), 0 = keine Grenze
    double maxKraft = 0;     // Test endet bei dieser Kraft (N), 0 = keine Grenze
    double maxFahrweg = 0;   // Test endet, wenn der Motor seit dem Start so weit gefahren ist (mm), 0 = keine Grenze.
                             // Haelt den Schlitten vor dem Endschalter an, auch wenn die Kamera weniger Dehnung sieht
    double geschwindigkeit = einstellung::GESCHWINDIGKEIT_MM_MIN;  // mm/min
    double messfrequenz = einstellung::MESSFREQUENZ_HZ;            // Messungen pro Sekunde
    double vorkraft = einstellung::VORKRAFT_N;                     // N, ab hier zaehlt die Dehnung
    double geschwindigkeitE = 0;   // mm/min bis E_MODUL_BIS_PROZENT Dehnung, 0 = immer `geschwindigkeit`

    // Geschwindigkeit am Anfang des Tests
    double startGeschwindigkeit() const { return geschwindigkeitE > 0 ? geschwindigkeitE : geschwindigkeit; }
};

// Was schon eingegeben wurde. Erst wenn alles da ist, geht es weiter.
struct Eingabe {
    bool nameOk = false, probeOk = false, materialOk = false, maxWegOk = false;
    bool obenGenullt = false; // Probe oben eingespannt und Kraft genullt (Gewicht der Probe abgezogen)
    int taraRest = 0;         // Nullen laeuft: so viele Kraftwerte fehlen noch, 0 = laeuft nicht
    std::vector<double> taraWerte;  // Kraftwerte beim Nullen
    bool bestaetigt = false;  // Probe ist gut zu sehen
    bool marker = false;      // Kamera sieht die 4 Marker
    bool linien = false;      // Linienpaar ist auf dem Handy bestaetigt und wird verfolgt (sonst kein Weg)
    std::string ungueltig;    // zuletzt abgelehnte Einstellung (z. B. "geschwindigkeit"), "" = keine
    std::string ungueltigText;  // Hinweis dazu
};

// Die aktuellen Messwerte. Werden in jedem Durchlauf neu gelesen.
struct Messwerte {
    double kraftRoh = 0;          // Kraft von der Waegezelle (N)
    double kraftVorher = 0;       // der Kraftwert davor (N)
    double kraftNull = 0;         // Kraft beim Nullen, wird abgezogen
    double kraftEinzeln = 0;      // letzter Kraftwert ohne Filter (N, wie kraftRoh): nur fuer die Handfahrt
    bool uebersteuert = false;    // ADC der Waegezelle am Anschlag: die wahre Kraft ist ausserhalb des Messbereichs
    Uhr::time_point kraftZeit;    // wann der letzte Kraftwert kam

    bool optikDa = false;         // schon ein Wert von der Kamera da?
    double optik = 0;             // Abstand der zwei Linien auf der Probe, gemessen von der Kamera (mm)
    double optikNull = 0;         // Linienabstand beim Nullen, wird abgezogen
    Uhr::time_point optikZeit;    // wann der letzte Kamerawert kam

    // Weg der Traverse aus den Motorschritten (mm, in Zugrichtung positiv). Ersatz, wenn die Kamera kurz ausfaellt.
    double motorWeg = 0;          // jetzt
    double motorNull = 0;         // beim Nullen (gehoert zu optikNull)
    double motorBeiOptik = 0;     // beim letzten Kamerawert (gehoert zu optik)

    // Kraft seit dem Nullen
    double kraft() const { return kraftRoh - kraftNull; }

    // Kleinere bzw. groessere der letzten zwei Kraefte seit dem Nullen. Bruch, Vorkraft und negative Kraft gelten
    // erst, wenn beide Werte sie zeigen: Ein einzelner gestoerter Wert der Waegezelle soll keinen Test beenden.
    double kleinereKraft() const { return std::min(kraftRoh, kraftVorher) - kraftNull; }
    double groessereKraft() const { return std::max(kraftRoh, kraftVorher) - kraftNull; }

    // Ist der letzte Kraftwert noch frisch? Nach einem unterbrochenen Auslesen startet der HX711 neu und liefert
    // bis zu 0.5 s keinen Wert: Ein Messpunkt in dieser Zeit haette nur den alten Kraftwert.
    bool kraftAktuell() const {
        return Uhr::now() - kraftZeit < std::chrono::milliseconds(einstellung::KRAFT_GUELTIG_MS);
    }

    // Ist der letzte Kamerawert noch frisch? (sonst: Kamera verdeckt, Marker oder Linien nicht gefunden)
    bool optikAktuell() const {
        return optikDa && Uhr::now() - optikZeit < std::chrono::milliseconds(einstellung::OPTIK_GUELTIG_MS);
    }

    // Kann der Weg gerade aus dem Motor geschaetzt werden? (Kamera fehlt, aber bis dahin kam genug Weg zusammen,
    // um das Verhaeltnis Kamera/Motor zu kennen)
    bool wegVomMotor() const {
        return optikDa && !optikAktuell() && optik - optikNull > 0 &&
               motorBeiOptik - motorNull >= einstellung::ERSATZWEG_MIN_MOTOR_MM;
    }

    // Weg = wie viel weiter die zwei Linien seit dem Nullen auseinander sind (mm). Noch gar kein Kamerawert: 0.
    // Faellt die Kamera kurz aus, wird ab dem letzten Kamerawert mit dem Motorweg weitergerechnet. Der Motor faehrt
    // mehr als die Linien auseinandergehen (die ganze freie Laenge dehnt sich, dazu Spiel und Rahmen): darum mit dem
    // Verhaeltnis Kamera/Motor seit dem Nullen. Geht das nicht (zu wenig Weg), bleibt der letzte Wert stehen.
    double weg() const {
        if (!optikDa) return 0;
        const double kamera = optik - optikNull;
        if (!wegVomMotor()) return kamera;
        const double verhaeltnis = std::min(1.0, kamera / (motorBeiOptik - motorNull));
        return kamera + verhaeltnis * (motorWeg - motorBeiOptik);
    }
};

// Eine einzelne Messung waehrend des Tests
struct Messpunkt {
    double zeit = 0, weg = 0, kraft = 0, dehnung = 0, spannung = 0;
};

// Alles zum laufenden (oder letzten) Test
struct Test {
    std::vector<Messpunkt> reihe;                           // alle Messungen
    bool vorkraftErreicht = false;                          // false = noch im Vorlauf
    int ueberMaxDehnung = 0;                                // so viele Messpunkte hintereinander ueber maxDehnung
    bool bruch = false;                                     // Test endete mit Bruch
    bool schnell = false;                                   // schon auf Pruefgeschwindigkeit umgeschaltet
    double messlaenge = 0;                                  // L0 in mm (Linienabstand bei Vorkraft)
    double motorStart = 0;                                  // Weg des Motors beim Start (mm), fuer maxFahrweg
    double maxKraft = 0, maxSpannung = 0, maxDehnung = 0;   // Ergebnis
    double dehnungBeiMaxKraft = 0;                          // Dehnung bei Hoechstkraft (%)
    double bruchSpannung = 0, bruchDehnung = 0;             // letzter Punkt vor dem Bruch
    bool fmaxOhneKamera = false, bruchOhneKamera = false;   // Fmax bzw. Bruch kam, als die Kamera fehlte:
                                                            // die Dehnung dazu ist nur der letzte Wert davor
    std::string grund;                                      // warum der Test aufgehoert hat
    std::ofstream csv;                                      // offene CSV-Datei (siehe messung/csv.hpp)
    std::string csvDatei;                                   // Name der CSV-Datei
    std::string datum;                                      // Start des Tests
    Uhr::time_point start, naechsteMessung;                 // Zeiten
};

// Die Daten des Programms (gelten ueberall, angelegt in daten.cpp)
extern Zustand zustand;
extern Probe probe;
extern Pruefparameter parameter;
extern Eingabe eingabe;
extern Messwerte werte;
extern Test test;
