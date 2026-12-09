#pragma once

// Bedienelemente am Pruefstand: 4 LEDs, Taster Start/Up/Down, Schluesselschalter und Not-Aus-Taster.
// Pins und Verdrahtung stehen in hardware/pins.hpp.
//
//   bedienung::einrichten();
//   if (bedienung::notAus()) motor::stop();
//   bedienung::leds(true, false, false, false);   // nur Gruen
//
// WICHTIG: Der Not-Aus muss die Motorspannung zusaetzlich direkt in der Hardware trennen (zweiter Kontakt
// des Tasters). Die Abfrage hier ist nur dazu da, dass das Programm es merkt und den Test abbricht.
// Auf Software allein darf sich ein Not-Aus nie verlassen.

namespace bedienung {

// Pins einrichten, LEDs aus. Einmal beim Programmstart aufrufen.
void einrichten();

// true = Not-Aus ist gedrueckt (oder sein Kabel ist ab). In jedem Durchlauf der Hauptschleife aufrufen.
bool notAus();

// true = Schluesselschalter steht auf "ein": Tests duerfen gestartet werden.
bool freigabe();

// Taster Up / Down: 'r' = Up gedrueckt, 'l' = Down gedrueckt, 0 = keiner (oder beide gleichzeitig).
// Die Buchstaben sind die Richtungen fuer motor::start().
char handfahrt();

// true = Up und Down sind beide gedrueckt (zum Herunterfahren des Pi)
bool upUndDown();

// Taster Start: true genau einmal pro Druck (beim Druecken, nicht solange er gehalten wird).
// In jedem Durchlauf der Hauptschleife aufrufen.
bool startGedrueckt();

// LEDs schalten (true = leuchtet)
void leds(bool gruen, bool gelb, bool rot, bool blau);

}  // namespace bedienung
