#pragma once

// Schrittmotor mit Treiber AMIS-30543. Dreht mit konstanter Geschwindigkeit, bis stop().
//
//   motor::start('r', 2500);   // rechts drehen, 2500 us pro Schritt (laeuft im Hintergrund weiter)
//   motor::start('l', 2500);   // links drehen
//   motor::stop();       // anhalten
//
// Der Motor haelt von selbst an, wenn der Endschalter in Drehrichtung gedrueckt ist
// (rechts drehen -> Endschalter rechts, links drehen -> Endschalter links) oder der Treiber
// ERR meldet. In die andere Richtung kann er dann wieder wegfahren.
//
// Weg pro Schritt, kuerzeste Schrittperiode, Motorstrom und Pins stehen in hardware/pins.hpp.

namespace motor {

// Motor starten: 'r' = rechts, 'l' = links, periodeUs = Mikrosekunden pro Schritt
// (mindestens pins::SCHRITT_PERIODE_MIN_US). Kehrt sofort zurueck.
// Laeuft der Motor schon, wird er zuerst gestoppt. Beim ersten Aufruf wird der Treiber eingeschaltet.
void start(char richtung, double periodeUs);

// Motor anhalten. Wartet, bis er wirklich steht.
void stop();

bool laeuft();  // true = Motor dreht gerade
bool fehler();  // true = AMIS-30543 meldet ERR (Uebertemperatur, Ueberstrom, offene Spule ...)
// true = Motor hat selbst angehalten, weil der Treiber FAULT meldete (auch wenn FAULT inzwischen wieder weg ist).
// Gilt bis zum naechsten start().
bool wegenFehlerGestoppt();

// Endschalter in Fahrrichtung erreicht: Der Motor haelt an und faehrt einstellung::ENDSCHALTER_RUECKZUG_MM zurueck,
// damit der Schalter wieder frei ist. Waehrend dieser Rueckfahrt ist rueckzug() true (laeuft() auch).
bool rueckzug();
// Millisekunden seit der Motor zuletzt einen Endschalter erreicht hat (sehr gross, wenn noch nie).
long msSeitEndschalter();

// Position des Motors in Schritten seit dem Programmstart: jeder Schritt rechts +1, links -1.
// Mal pins::WEG_PRO_SCHRITT_MM ergibt den Weg der Traverse in mm.
long position();

}  // namespace motor
