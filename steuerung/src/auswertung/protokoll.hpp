#pragma once

// CSV-Protokoll eines Tests schreiben (Aufbau der Datei: siehe protokoll.cpp).

#include "pruefung/daten.hpp"

namespace protokoll {

// Ganze Datei test.csvDatei (neu) schreiben. mitKennwerte = false bei Abbruch wegen Fehler (keine Auswertung).
// false = die Datei kann nicht geschrieben werden.
bool schreiben(Test& test, const Probe& probe, const Pruefparameter& parameter, bool mitKennwerte);

}  // namespace protokoll
