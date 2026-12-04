#pragma once
// Alle Rechnungen der Pruefung an einem Ort: Spannung, Dehnung, Messlaenge, Hoechstkraft, Bruch.
// Ablauf und Kennwerte wie bei Kunststoffen ueblich (angelehnt an ISO 527-1):
//   - Messlaenge L0 = Abstand der zwei Linien bei Vorkraft (wie bei einem Video-Extensometer)
//   - Dehnung = Weg / L0, Spannung = Kraft / (Breite * Dicke)
// Den E-Modul rechnet Python aus der CSV (webserver/diagramme.py).
#include "daten.hpp"

namespace auswertung {

double spannungMPa(double kraft);     // Kraft (N) -> Spannung (MPa), mit dem Querschnitt der Probe
double dehnungProzent(double weg);    // Weg (mm) -> Dehnung (%), bezogen auf die Messlaenge (ohne Messlaenge: 0)

// Messlaenge L0: aktueller Linienabstand der Kamera, ohne Kamerawert die eingegebene Probenlaenge
double messlaengeJetzt();

// Aktuelle Werte als Messpunkt in die Messreihe des Tests aufnehmen
Messpunkt messpunktAufnehmen();

// Hoechstkraft (Fmax, Rm, Dehnung bei Fmax) mit dem aktuellen Kraftwert nachfuehren
void hoechstkraftNachfuehren();

// true = die Kraft ist so weit unter die Hoechstkraft gefallen, dass die Probe gerissen ist (wird im Test vermerkt)
bool bruchErkannt();

// Am Ende des Tests: Bruchspannung und Bruchdehnung bestimmen
void kennwerteBerechnen();

}  // namespace auswertung
