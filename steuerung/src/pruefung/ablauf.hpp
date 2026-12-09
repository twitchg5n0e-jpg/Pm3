#pragma once
// Was in den einzelnen Zustaenden zu tun ist. Wann der Zustand wechselt, entscheidet main.cpp:
// die Funktionen hier pruefen, messen und steuern den Motor und sagen main.cpp, was dabei herauskam.
#include <optional>
#include <string>

#include "eingabe/befehle.hpp"
#include "hardware/sensoren/waegezelle.hpp"

namespace ablauf {

// --- in jedem Zustand ---

// Motorweg nachfuehren und neue Kraft lesen – die Kraft nur, wenn die Waegezelle schon einen neuen Wert hat (wartet nicht)
void werteLesen(Waegezelle& waage);

// Gibt es einen Fehler (Ueberlast, Waegezelle weg, Motortreiber, Not-Aus, Befehl "nothalt")? Dann die Ursache.
std::optional<std::string> fehlerPruefen(const Befehl& befehl);

// Bedienelemente am Pruefstand (hardware/bedienung), in jedem Durchlauf aufrufen:
// LEDs passend zum Zustand schalten
void ledsSetzen();
// Taster Up / Down: Klemme von Hand fahren, solange gedrueckt. Erst wenn die Probe oben eingespannt und genullt
// ist (EINSPANNEN), und nach dem Test (ENDE, zum Entlasten). Hoechstens HANDFAHRT_MAX_KRAFT_N.
void handfahrt();

// Meldet (Terminal und Handy), wenn ein Endschalter betaetigt wird: einmal pro Druck
void endschalterMelden();

// Up + Down zusammen HERUNTERFAHREN_HALTEN_MS lang gehalten: Pi herunterfahren. Nur vor oder nach dem Test
// (BEREIT, ENDE, FEHLER).
// Waehrend des Haltens blinken alle LEDs. In jedem Durchlauf der Hauptschleife aufrufen.
void herunterfahrenPruefen();

// --- EINSPANNEN ---
// Ablauf: 1. Probe oben einspannen, Befehl "oben": Kraft nullen (zieht das Gewicht der haengenden Probe ab)
//         2. mit Up / Down die untere Klemme an die Probe fahren, unten einspannen, ohne Kraft aufzubauen
//         3. Befehl "eingespannt": weiter zur Kamera, wenn die Kraft noch fast 0 ist

// Beim Wechsel BEREIT -> EINSPANNEN: neue Probe, noch nichts eingespannt
void einspannenBeginnen();

// Befehl "oben": Kraft nullen. Laeuft ueber TARA_WERTE Kraftwerte (werteLesen() zaehlt mit), meldet sich am Ende.
void obenEingespannt();

// Klemmen auf die Laenge der Probe fahren. true = am Ziel. In jedem Durchlauf aufrufen.
bool klemmenPositionieren();

// Befehl "eingespannt": Darf es weiter zur Kamera gehen? Wenn nicht, wird gemeldet, warum.
bool einspannenFertig(bool klemmenAmZiel);

// --- KAMERA ---

// Befehle "bestaetigen", "marker 0|1" und "linien 0|1" uebernehmen
void kameraBefehl(const Befehl& befehl);

// Befehl "start": Darf der Test starten? (alles eingegeben, bestaetigt, Marker im Bild, frischer Linienabstand)
bool startErlaubt();

// --- NULLEN ---

// Kraft und Dehnung auf 0 setzen, neuen Test und CSV-Datei anlegen, Motor starten
void testStarten();

// --- PRUEFUNG ---

// Warum die Pruefung aufhoert
struct Ende {
    bool fehler;         // true = Fehler (Pruefstand geht in FEHLER), false = Test normal beenden und auswerten
    std::string grund;   // z. B. "Bruch erkannt", "Max. Dehnung erreicht", "Abgebrochen"
};

// Ein Durchlauf der Pruefung: Vorlauf bis zur Vorkraft, danach messen, speichern und Grenzen pruefen.
// Ohne Wert = weiter pruefen.
std::optional<Ende> pruefschritt(const Befehl& befehl);

// --- ENDE / FEHLER ---

// Fuer den naechsten Test alles neu eingeben: Eingaben und Einstellungen zuruecksetzen
void zuruecksetzen();

}  // namespace ablauf
