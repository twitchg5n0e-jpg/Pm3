#pragma once

// Zwei mechanische Endschalter, einer an jedem Ende.
// Verdrahtung: GPIO -> Schalter -> GND, interner Pull-up aktiv. Offen = HIGH, betaetigt = LOW.
// Pins: pins::PIN_ENDSCHALTER_RECHTS und pins::PIN_ENDSCHALTER_LINKS.
//
//   if (endschalter::rechts()) motor::stop();

namespace endschalter {

bool rechts();  // true = Endschalter rechts gedrueckt (Ende beim Rechtsdrehen erreicht)
bool links();   // true = Endschalter links gedrueckt (Ende beim Linksdrehen erreicht)

}  // namespace endschalter
