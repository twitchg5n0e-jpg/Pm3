// =============================================================================
// Hauptprogramm Pruefstand
// =============================================================================
//
// Das Programm ist eine Zustandsmaschine. Der Pruefstand ist immer in genau einem Zustand.
// Ein Befehl bringt ihn in den naechsten:
//
//   BEREIT ─weiter─> EINSPANNEN ─eingespannt─> KAMERA ─start─> NULLEN ──> PRUEFUNG (Vorlauf bis Vorkraft, dann Messung)
//                    (oben einspannen, "oben" = Kraft nullen, mit Up / Down unten einspannen)
//     ^  <─zurueck──     │      <──zurueck───                                │
//     │                                                Bruch / Grenze / stopp / Endschalter
//     │                                                                      v
//     └──────────quittieren────────── ENDE <────────────────────────── AUSWERTEN
//
//   Bei einem Fehler (Ueberlast, Not-Aus, nothalt, Motorfehler, Waegezelle weg) -> FEHLER -> quittieren -> BEREIT
//
// Bedienelemente am Pruefstand (hardware/bedienung, Pins in PINMAP.md):
//   Taster Start        startet den Test, genau wie der Knopf "Test starten" auf dem Handy (Befehl "start")
//   Taster Up / Down    Klemme von Hand fahren, solange gedrueckt: erst wenn die Probe oben eingespannt und genullt
//                       ist (EINSPANNEN), und nach dem Test (ENDE) zum Entlasten
//   LEDs                gruen = bereit, gelb = Test laeuft, rot = Fehler oder Not-Aus,
//                       blau = Kamera sieht die Probe (gruen + blau: Start startet den Test)
//   Not-Aus             gedrueckt -> FEHLER, quittieren geht erst, wenn er wieder entriegelt ist (falls am GPIO)
//   Schluesselschalter  aus -> kein Start; waehrend des Tests ausgeschaltet -> Test bricht ab (falls am GPIO)
//
// Die Schleife in main() macht immer wieder dasselbe:
//   1. Kraft neu lesen, Werte ausgeben
//   2. schauen, ob ein Befehl gekommen ist
//   3. Befehle ausfuehren, die immer gehen (set, stopp, optik)
//   4. Fehler pruefen
//   5. im switch: das tun, was im aktuellen Zustand dran ist
//
// Diese Datei entscheidet nur, WANN der Zustand wechselt. Was dabei zu tun ist, steht in:
//   einstellungen.hpp        Werte zum Aendern (Geschwindigkeit, Grenzen, Zeiten)
//   daten.hpp                Zustand, Probe, Einstellungen des Tests, Messwerte, laufender Test
//   eingabe/befehle          Befehle aus Terminal und Netz holen, "set ..." speichern (Liste aller Befehle dort)
//   ausgabe/meldungen        Meldungen ins Terminal und ans Handy (JSON-Zeilen, Beschreibung dort)
//   messung/auswertung       alle Rechnungen: Spannung, Dehnung, Messlaenge, Hoechstkraft, Bruch
//   messung/csv              CSV-Datei des Tests schreiben
//   pruefung/ablauf          was in den einzelnen Zustaenden geprueft, gemessen und gefahren wird
//   hardware/, netzwerk/     Motor, Waegezelle, Endschalter, Pins; TCP-Verbindung zum Webserver
//
// Beenden: Ctrl+C
#include <chrono>
#include <csignal>
#include <cstdio>
#include <exception>
#include <string>
#include <thread>

#include "ausgabe/meldungen.hpp"
#include "daten.hpp"
#include "eingabe/befehle.hpp"
#include "hardware/bedienung/bedienung.hpp"
#include "hardware/motor/motor.hpp"
#include "hardware/sensoren/waegezelle.hpp"
#include "messung/auswertung.hpp"
#include "messung/csv.hpp"
#include "netzwerk/befehlsserver.hpp"
#include "pruefung/ablauf.hpp"

// Wird bei Ctrl+C auf 0 gesetzt -> Schleife hoert auf
static volatile std::sig_atomic_t laufen = 1;
static void onSignal(int) { laufen = 0; }

static void signaleEinrichten() {
    // Ctrl+C beendet die Schleife sauber, ebenso kill und ein Abbruch der SSH-Verbindung (SIGHUP).
    // Sonst wuerde das Programm sofort beendet: Test nicht ausgewertet, Motortreiber bliebe eingeschaltet.
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    std::signal(SIGHUP, onSignal);
    // Liest niemand mehr die Ausgabe (z. B. "./start.sh | tee log" und tee ist schon beendet), soll printf nur
    // einen Fehler liefern, statt das Programm mitten im Test zu beenden.
    std::signal(SIGPIPE, SIG_IGN);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);  // Ausgaben sofort zeigen
}

// =============================================================================
// Zustandswechsel
// =============================================================================

// In einen neuen Zustand wechseln
static void wechsle(Zustand neu) {
    std::printf("   %s -> %s\n", zustandName(zustand), zustandName(neu));
    zustand = neu;
    meldungen::status();  // das Handy sofort umschalten
}

// Test beenden: Motor aus, Grund merken, weiter zu AUSWERTEN
static void testStoppen(const std::string& grund) {
    motor::stop();  // immer zuerst den Motor anhalten
    test.grund = grund;
    wechsle(Zustand::AUSWERTEN);
}

// AUSWERTEN: Ergebnis berechnen, speichern und melden, weiter zu ENDE
static void testAuswerten() {
    auswertung::kennwerteBerechnen();
    csv::speichern();
    wechsle(Zustand::ENDE);
    meldungen::ergebnis();
}

// Fehler: Motor sofort aus, CSV schliessen (Messpunkte bis hier bleiben, ohne Auswertung), in den Zustand FEHLER
static void fehlerAusloesen(const std::string& ursache) {
    motor::stop();  // immer zuerst den Motor anhalten
    if (csv::offen()) {  // Test lief
        test.grund = "Abgebrochen wegen Fehler: " + ursache;
        csv::schliessen();
    }
    meldungen::fehler(ursache);
    wechsle(Zustand::FEHLER);
}

// =============================================================================
// Hauptprogramm
// =============================================================================
int main() {
    signaleEinrichten();

    // Zuerst den Port belegen, noch bevor die Hardware angefasst wird: Ist er schon belegt, laeuft die Steuerung
    // wohl schon. Zwei Programme an denselben Pins (Motor, HX711) wuerden sich gegenseitig stoeren.
    if (!befehlsserver::starten(einstellung::BEFEHL_PORT)) {
        std::fprintf(stderr, "Port %u belegt – laeuft die Steuerung schon? Zuerst das andere Programm beenden.\n",
                     einstellung::BEFEHL_PORT);
        return 1;
    }

    try {
        // Waegezelle einschalten und auf 0 setzen (ohne Last!)
        Waegezelle waage;
        if (!waage.tarieren()) std::puts("WARNUNG: HX711 antwortet nicht – Verkabelung pruefen.");
        werte.kraftZeit = Uhr::now();
        bedienung::einrichten();
        std::printf("Bereit. Zustand %s – Befehle eintippen + Enter, Ctrl+C = Ende\n", zustandName(zustand));

        while (laufen) {
            // --- 1. Kraft neu lesen und Werte ausgeben (in jedem Zustand) ---
            ablauf::werteLesen(waage);
            meldungen::datenstrom();
            ablauf::ledsSetzen();
            ablauf::handfahrt();
            ablauf::endschalterMelden();
            ablauf::herunterfahrenPruefen();

            // --- 2. Befehl holen (leer, wenn keiner da ist) ---
            Befehl befehl = befehle::holen();

            // Taster Start am Pruefstand = Befehl "start" (wie der Knopf auf dem Handy). Kommt im selben Durchlauf
            // ein anderer Befehl (z. B. "optik" von der Kamera), wartet der Druck bis zum naechsten Durchlauf.
            static bool startWartet = false;
            if (bedienung::startGedrueckt()) startWartet = true;
            if (startWartet && befehl.wort.empty()) {
                startWartet = false;
                std::puts("   Taster Start");
                befehl.wort = "start";
            }

            // --- 3. Befehle, die in jedem Zustand gehen (set, stopp, optik) ---
            befehle::immerGueltige(befehl);

            // --- 4. Fehler? Dann sofort in den Zustand FEHLER ---
            const auto fehler = ablauf::fehlerPruefen(befehl);
            if (fehler && zustand != Zustand::FEHLER) fehlerAusloesen(*fehler);

            // --- 5. Je nach Zustand das Richtige tun ---
            switch (zustand) {
                case Zustand::BEREIT:  // warten, bis alle Daten der Probe eingegeben sind
                    if (befehl.ist("weiter") && befehle::eingabeVollstaendig()) {
                        ablauf::einspannenBeginnen();
                        wechsle(Zustand::EINSPANNEN);
                    }
                    break;

                case Zustand::EINSPANNEN: {  // Klemmen fahren, Probe einspannen
                    const bool amZiel = ablauf::klemmenPositionieren();
                    if (befehl.ist("zurueck")) wechsle(Zustand::BEREIT);
                    else if (befehl.ist("oben")) ablauf::obenEingespannt();
                    else if (befehl.ist("eingespannt") && ablauf::einspannenFertig(amZiel)) wechsle(Zustand::KAMERA);
                    break;
                }

                case Zustand::KAMERA:  // Probe mit der Kamera ausrichten
                    if (befehl.ist("zurueck")) wechsle(Zustand::EINSPANNEN);
                    else if (befehl.ist("start") && ablauf::startErlaubt()) wechsle(Zustand::NULLEN);
                    else ablauf::kameraBefehl(befehl);  // bestaetigen, marker, linien
                    break;

                case Zustand::NULLEN:  // nur einmal: Weg auf 0 setzen, Test starten, Motor an (Kraft: beim Einspannen)
                    if (befehl.ist("stopp")) {  // kam gleich nach "start": den Test gar nicht erst beginnen
                        meldungen::ereignis("Start abgebrochen");
                        wechsle(Zustand::KAMERA);
                        break;
                    }
                    ablauf::testStarten();
                    wechsle(Zustand::PRUEFUNG);
                    break;

                case Zustand::PRUEFUNG:  // Motor zieht, regelmaessig messen
                    if (const auto ende = ablauf::pruefschritt(befehl)) {
                        if (ende->fehler) fehlerAusloesen(ende->grund);
                        else testStoppen(ende->grund);
                    }
                    break;

                case Zustand::AUSWERTEN:  // nur einmal: Ergebnis berechnen und speichern
                    testAuswerten();
                    break;

                case Zustand::ENDE:    // Ergebnis wird angezeigt
                case Zustand::FEHLER:  // Motor steht, Fehler wird angezeigt
                    if (befehl.ist("quittieren") && bedienung::notAus()) {
                        meldungen::hinweis("Not-Aus ist noch gedrueckt");
                    } else if (befehl.ist("quittieren")) {
                        ablauf::zuruecksetzen();  // fuer den naechsten Test alles neu eingeben
                        wechsle(Zustand::BEREIT);
                    }
                    break;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(1));  // kurz Pause, damit der Pi nicht voll laeuft
        }

        // --- Ctrl+C: Motor aus, laufenden Test noch speichern ---
        // (In NULLEN hat der Test noch nicht angefangen: test enthaelt noch den letzten Test, der bleibt, wie er ist.)
        std::puts("\nBeende ...");
        motor::stop();
        if (zustand == Zustand::PRUEFUNG) test.grund = "Abgebrochen";  // in AUSWERTEN steht der Grund schon
        if (zustand == Zustand::PRUEFUNG || zustand == Zustand::AUSWERTEN) testAuswerten();
        bedienung::leds(false, false, false, false);
    } catch (const std::exception& e) {
        // z. B. /dev/gpiomem fehlt
        std::fprintf(stderr, "Fehler: %s\n", e.what());
        return 1;
    }
    return 0;
}
