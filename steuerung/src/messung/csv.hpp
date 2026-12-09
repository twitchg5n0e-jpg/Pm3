#pragma once
// CSV-Datei eines Tests in daten/messungen/ (liest webserver/diagramme.py):
//   Zeile 1    L;B;T;Name
//   Zeile 2    Messlaenge L0 [mm];Breite [mm];Dicke [mm];Name des Tests
//   Zeile 3+4  ;;;
//   ab Zeile 5 Nr;Zeit [ms];Weg [mm];Kraft [N]     (ein Messpunkt pro Zeile)
// Getrennt mit ";", Dezimalpunkt.
#include "daten.hpp"

namespace csv {

// Datei fuer den neuen Test anlegen. Eine alte Messung mit demselben Namen wird nie ueberschrieben:
// dann heisst die neue name_2.csv, name_3.csv, ...
void anlegen();

// Kopf schreiben (Zeilen 1-4). Genau einmal pro Test, sobald die Messlaenge L0 feststeht. Endet der Test vorher,
// schreiben speichern() und schliessen() ihn mit der Messlaenge vom Start.
void kopfSchreiben();

// Einen Messpunkt anhaengen
void punktSchreiben(const Messpunkt& p);

bool offen();        // true = es wird gerade in eine Datei geschrieben
void speichern();    // Datei am Ende des Tests schliessen und melden, wo sie liegt
void schliessen();   // Datei ohne Meldung schliessen (Abbruch wegen Fehler)

}  // namespace csv
