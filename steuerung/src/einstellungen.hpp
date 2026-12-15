#pragma once
// =============================================================================
// Einstellungen der Steuerung – hier kann man Werte aendern
// =============================================================================
// Pins und Werte der Hardware (Motor, Waegezelle, Endschalter) stehen in hardware/pins.hpp.
#include <cstddef>

#include "hardware/pins.hpp"

namespace einstellung {

constexpr char ZUG_RICHTUNG = 'l';                // Motor dreht beim Ziehen rechts ('r' = Up) oder links ('l' = Down).
                                                  // Die bewegliche Klemme ist unten: Ziehen = nach unten (10.12.2026)
constexpr double MESSFREQUENZ_HZ = 10;            // so oft pro Sekunde wird gemessen (= Messrate des HX711,
                                                  // schneller gibt nur doppelte Kraftwerte)
constexpr double MESSFREQUENZ_MAX_HZ = 50;        // hoechstens so oft
constexpr double MESSFREQUENZ_MIN_HZ = 1;         // mindestens so oft
constexpr double GESCHWINDIGKEIT_MM_MIN = 5;      // Zuggeschwindigkeit, wenn nichts eingegeben wird
constexpr double GESCHWINDIGKEIT_MIN_MM_MIN = 0.01;  // langsamer geht nicht (ein Schritt dauert dann schon 3.75 s)
constexpr std::size_t NAME_MAX_ZEICHEN = 100;     // laengere Namen werden gekuerzt (der Name wird ein Dateiname)
// Hoechste Geschwindigkeit ergibt sich aus pins::SCHRITT_PERIODE_MIN_US und pins::WEG_PRO_SCHRITT_MM
constexpr double GESCHWINDIGKEIT_MAX_MM_MIN = 60e6 * pins::WEG_PRO_SCHRITT_MM / pins::SCHRITT_PERIODE_MIN_US;
constexpr bool HANDFAHRT_UMGEKEHRT = false;       // true = Taster Up / Down vertauscht (Up dreht links, Down rechts).
                                                  // 12.12.2026: am Pruefstand wieder false (mit true fuhren sie falsch)
                                                  // (Wunsch 12.12.2026: beim Einspannen fuhr die Klemme falsch herum).
                                                  // Gilt nur hier, nicht im Motortest (werkzeuge/motor_tasten)
constexpr double HANDFAHRT_MM_MIN = 30;           // Geschwindigkeit beim Fahren mit den Tastern Up / Down
constexpr double HANDFAHRT_MAX_KRAFT_N = 0;       // > 0: Handfahrt haelt an, sobald |Kraft| so gross wird, und sperrt nur
                                                  // diese Richtung. 0 = aus (12.12.2026: auf Wunsch ausgeschaltet;
                                                  // es gelten nur noch Endschalter und UEBERLAST_N)
constexpr double ENDSCHALTER_RUECKZUG_MM = 1.0;    // Endschalter erreicht: so weit faehrt der Motor zurueck (Schalter frei)
constexpr double ENDSCHALTER_RUECKZUG_MM_MIN = 60; // ... mit dieser Geschwindigkeit (1 mm dauert 1 s)
constexpr int ENDSCHALTER_TASTER_SPERRE_MS = 2000; // ... und so lange nach dem Erreichen fahren die Taster Up / Down nicht
constexpr int HERUNTERFAHREN_HALTEN_MS = 3000;    // Up + Down so lange zusammen halten: der Pi faehrt herunter
                                                  // (nur vor oder nach dem Test: BEREIT, ENDE, FEHLER)
constexpr int MAX_DEHNUNG_PUNKTE = 6;             // Test stoppt bei der max. Dehnung erst, wenn so viele Messpunkte
                                                  // hintereinander darueber liegen (ein Ausreisser der Kamera stoppt nicht)
constexpr int TARA_WERTE = 10;                    // Nullen nach dem Einspannen oben: Mittel aus so vielen Kraftwerten (1 s)
constexpr double TARA_MAX_STREUUNG_N = 1.0;       // Schwanken die Werte beim Nullen mehr (ohne Ausreisser), hat sich die
                                                  // Probe bewegt: dann nicht nullen, sondern nochmals versuchen
constexpr int TARA_VERSUCHE = 3;                  // so oft wird hoechstens genullt, wenn die Kraft schwankt
constexpr double EINSPANNEN_MAX_KRAFT_N = 3;      // Nach dem Einspannen unten darf die Probe hoechstens so viel Kraft
                                                  // haben (Zug oder Druck). Sonst mit Up / Down entlasten. Frueher 0.5 N:
                                                  // beim Festziehen der Klemme entsteht leicht mehr (10.12.2026)
constexpr double VORKRAFT_N = 1.0;                // ab dieser Kraft zaehlt die Dehnung (0 = sofort)
constexpr int OPTIK_GUELTIG_MS = 500;             // ein Kamerawert ist so lange gueltig
constexpr int KRAFT_GUELTIG_MS = 250;             // ein Kraftwert ist so lange gueltig (HX711: alle 100 ms ein neuer).
                                                  // Aelter: kein Messpunkt (sonst stuende ein alter Wert in der CSV)
constexpr int WAEGEZELLE_AUSFALL_MS = 1000;       // so lange kein Kraftwert -> Fehler
constexpr double UEBERLAST_N = 1000;              // mehr Kraft -> Fehler
constexpr double E_MODUL_BIS_PROZENT = 5.0;       // bis zu dieser Dehnung wird mit der E-Modul-Geschwindigkeit gefahren
                                                  // (E-Modul-Fenster 0.5 ... 5 %, weicher Kunststoff, 15.12.2026)
constexpr double E_MODUL_WEG_FAKTOR = 3;          // Sieht die Kamera nach so viel mal dem Weg, den E_MODUL_BIS_PROZENT
                                                  // der Probenlaenge braucht, immer noch nicht so viel, wird trotzdem
                                                  // auf die Pruefgeschwindigkeit umgeschaltet (sonst faehrt der
                                                  // ganze Test mit 1 mm/min, z. B. wenn die Kamera keine Dehnung sieht)
constexpr double BRUCH_KRAFT_ANTEIL = 0.5;        // Bruch = Kraft faellt unter 50 % der Hoechstkraft ...
constexpr double BRUCH_MIN_KRAFT_N = 10;          // ... aber erst, wenn die Hoechstkraft mindestens so gross war
                                                  // (sonst waere Rauschen am Anfang schon ein "Bruch")
constexpr int KAMERA_AUSFALL_ABBRUCH_MS = 3000;   // so lange kein Linienabstand in der Pruefung -> Test abbrechen
constexpr double ERSATZWEG_MIN_MOTOR_MM = 0.05;   // Weg ohne Kamera aus dem Motor erst, wenn der Motor seit dem Nullen
                                                  // so weit gefahren ist (vorher ist das Verhaeltnis Kamera/Motor unsicher)
constexpr double VORLAUF_MAX_WEG_MM = 5;          // Vorkraft nach so viel Motorweg nicht erreicht -> Test abbrechen
                                                  // (Probe rutscht, Klemme offen, Waegezelle falsch kalibriert)
constexpr double KRAFT_NEGATIV_N = 5;             // im Vorlauf mehr Druck als das -> Fehler (Waegezelle verpolt?)
constexpr bool MARKER_NOETIG = true;              // false = Test geht auch ohne Kamera
constexpr bool LINIEN_NOETIG = true;              // false = Test geht auch ohne bestaetigtes Linienpaar
constexpr const char* ORDNER_MESSUNGEN = "daten/messungen";   // hier werden die CSV-Dateien gespeichert
constexpr unsigned short BEFEHL_PORT = 7000;      // TCP-Port fuer Befehle vom Webserver (gleich wie in webserver/cpp_verbindung.py)
constexpr int STATUS_MS = 200;                    // so oft Zustand und Messwerte ans Netz (ausser in der Pruefung)

}  // namespace einstellung
