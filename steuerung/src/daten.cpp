// Die Daten des Programms, beschrieben in daten.hpp
#include "daten.hpp"

Zustand zustand = Zustand::BEREIT;
Probe probe;
Pruefparameter parameter;
Eingabe eingabe;
Messwerte werte;
Test test;

const char* zustandName(Zustand z) {
    switch (z) {
        case Zustand::BEREIT:     return "BEREIT";
        case Zustand::EINSPANNEN: return "EINSPANNEN";
        case Zustand::KAMERA:     return "KAMERA";
        case Zustand::NULLEN:     return "NULLEN";
        case Zustand::PRUEFUNG:   return "PRUEFUNG";
        case Zustand::AUSWERTEN:  return "AUSWERTEN";
        case Zustand::ENDE:       return "ENDE";
        case Zustand::FEHLER:     return "FEHLER";
    }
    return "?";
}
