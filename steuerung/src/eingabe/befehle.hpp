#pragma once
// Befehle an die Steuerung. Sie kommen auf zwei Wegen, beide gleich behandelt:
//   - im Terminal eintippen und Enter druecken (zum Testen ohne Handy)
//   - ueber das Netz (TCP 127.0.0.1:7000): dorthin verbindet sich webserver/server.py und leitet
//     die Knoepfe vom Handy weiter. "marker", "linien" und "optik" schickt der Webserver selbst aus dem Kamerabild.
//
// Alle Befehle (eine Zeile pro Befehl, erstes Wort = Befehl, der Rest = Werte):
//   set name <n> | set probe <L> <b> <d> | set material <m> | set farbe <f>
//   set maxdehnung <%> (0 = keine) | set maxweg <mm> | set maxkraft <N> | set fahrweg <mm> (Motor, vor dem Endschalter) | set geschwindigkeit <mm/min> | set messfrequenz <Hz> | set vorkraft <N>
//   set egeschwindigkeit <mm/min>  (Geschwindigkeit bis zum Ende des E-Modul-Bereichs, 0 = gleich wie sonst)
//   weiter | zurueck | oben | eingespannt | bestaetigen | marker 0|1 | linien 0|1 | optik <mm> | start | stopp
//   (oben = Probe oben eingespannt, Kraft nullen; eingespannt = auch unten eingespannt, weiter zur Kamera)
//   quittieren | nothalt
//   (Gross/klein egal, "stop" = "stopp". Zahlen auch mit Komma: "2,5" = 2.5)
#include <string>

// Ein Befehl: das erste Wort der Zeile (klein geschrieben) und der Rest dahinter
struct Befehl {
    std::string wort;   // z. B. "set", "" = gerade kein Befehl da
    std::string rest;   // z. B. "probe 50 10 2"
    bool ist(const char* name) const { return wort == name; }
};

namespace befehle {

// Naechster Befehl aus dem Terminal, sonst aus dem Netz. Wartet nicht: ist nichts da, ist der Befehl leer.
// Ein unbekanntes Wort wird gemeldet.
Befehl holen();

// Befehle ausfuehren, die in jedem Zustand gehen: set (Einstellung speichern), stopp (Motor aus),
// optik (Linienabstand von der Kamera)
void immerGueltige(const Befehl& befehl);

// Ist alles eingegeben, was ein Test braucht? Wenn nicht, wird gemeldet, was fehlt.
bool eingabeVollstaendig();

}  // namespace befehle
