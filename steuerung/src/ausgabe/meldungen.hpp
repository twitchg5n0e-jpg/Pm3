#pragma once
// Meldungen der Steuerung: ins Terminal und ueber das Netz ans Handy.
//
// Ueber das Netz gehen Zeilen mit JSON (der Webserver gibt sie unveraendert ans Handy):
//   {"zustand": "BEREIT", "kraft": 0.0, "weg": 0.0, "dehnung": 0.0}   Zustand und Messwerte (5x pro Sekunde,
//                                                       waehrend der Pruefung bei jeder Messung)
//   {"hinweis": "..."}   warum ein Befehl abgelehnt wurde ("" = Hinweis auf dem Handy loeschen)
//   {"ereignis": "..."}  sonstige Info
//   {"ergebnis": "..."}  Ergebnis am Ende des Tests (Text)
//   {"kennwerte": {...}} Kennwerte am Ende des Tests (Zahlen, siehe ergebnis())
//   {"csv": "name"}      unter diesem Namen wird die CSV gespeichert (ohne .csv)
// Waehrend der Pruefung, solange die Vorkraft noch nicht erreicht ist, hat der Status "vorlauf": true.
// Das Handy entscheidet nichts selbst: es zeigt immer die Ansicht zum Zustand, den es hier bekommt.
#include <string>

namespace meldungen {

// Eine Meldung nur ans Netz, z. B. senden("csv", "PLA_01") -> {"csv": "PLA_01"}
void senden(const char* art, const std::string& text);

// Zustand und Messwerte ans Netz. Damit schaltet das Handy die Ansicht um und zeichnet Werte und Diagramm.
void status(double kraft, double weg);
void status();   // mit den aktuellen Messwerten

void hinweis(const std::string& text);    // warum es nicht weitergeht (Terminal und Netz)
void ereignis(const std::string& text);   // sonstige Info (Terminal und Netz)
void fehler(const std::string& ursache);  // Fehler, der den Pruefstand anhaelt (Terminal und Netz)

// Aktuelle Werte ausgeben: Terminal hoechstens 1x pro Sekunde, Netz alle STATUS_MS. In jedem Durchlauf aufrufen.
void datenstrom();

// Ergebnis am Ende des Tests: Text und Kennwerte (Terminal und Netz)
void ergebnis();

}  // namespace meldungen
