#pragma once

// Kennwerte eines Tests aus den Messpunkten berechnen (angelehnt an ISO 527-1):
// E-Modul, Dehnung bei Hoechstkraft, Bruchspannung und Bruchdehnung, Dehngrenze Rp0.2.
// Fmax, Rm und die groesste Dehnung fuehrt main.cpp schon waehrend des Tests mit.

#include "pruefung/daten.hpp"

// Liest test.reihe und schreibt das Ergebnis in test (eModul, dehnungBeiMaxKraft, bruch..., rp02).
void kennwerteBerechnen(Test& test);
