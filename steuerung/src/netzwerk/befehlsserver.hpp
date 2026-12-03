#pragma once

// Befehle ueber das Netz: TCP auf 127.0.0.1:<port>, also nur vom Pi selbst erreichbar.
//
// Der Python-Webserver (webserver/cpp_verbindung.py) verbindet sich hierher und leitet die Knoepfe
// vom Handy weiter. Jede Zeile ist ein Befehl, genau wie im Terminal, z. B. "set probe 50 10 2".
// In die andere Richtung schickt main.cpp Zeilen mit JSON (Zustand, Messwerte, Hinweise).
//
// Nichts hier wartet: alles wird nur abgefragt, wenn es schon da ist. Darum kann main.cpp
// befehlHolen() in jedem Durchlauf seiner Schleife aufrufen.

#include <string>

namespace befehlsserver {

// Server starten. false = z. B. Port schon belegt (laeuft das Programm schon?). main.cpp beendet sich dann,
// damit nie zwei Steuerungen dieselben Pins bedienen.
bool starten(unsigned short port);

// Naechster Befehl aus dem Netz, "" = keiner da. Nimmt dabei auch neue Verbindungen an.
std::string befehlHolen();

// Eine Zeile an alle verbundenen Programme schicken ("\n" wird angehaengt).
void senden(const std::string& zeile);

}  // namespace befehlsserver
