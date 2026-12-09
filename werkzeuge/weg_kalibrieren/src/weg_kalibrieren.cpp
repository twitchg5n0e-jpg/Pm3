// Weg pro Motorschritt am Pruefstand nachmessen (WEG_PRO_SCHRITT_MM in steuerung/src/hardware/pins.hpp).
//
// Ablauf:
//   1. Messschieber / Massstab an der beweglichen Klemme ansetzen, Position ablesen, Enter.
//   2. Das Programm faehrt genau so viele Schritte, wie laut pins.hpp dem Soll-Weg entsprechen. Richtung: gegen
//      die Zugrichtung (Klemmen fahren zusammen), mit dem 3. Argument "zug" in Zugrichtung.
//   3. Gemessenen Weg eintippen. Das Programm rechnet den echten Weg pro Schritt aus, vergleicht ihn mit pins.hpp
//      und sagt, welche Untersetzung dazu passt.
//   4. Auf Wunsch zurueckfahren und noch einmal messen. Am Ende kommt der Mittelwert aller Messungen.
//
// Aufruf: weg_kalibrieren [Soll-Weg mm] [Geschwindigkeit mm/min] [gegen|zug]   (Standard: 15 mm, 20 mm/min, gegen)
//
// Benutzt Motor, GPIO, Endschalter und Pins direkt aus steuerung/src: gleiche Pins, gleiche Umrechnung.
// Nicht gleichzeitig mit ./start.sh laufen lassen: beide steuern dieselben Pins.

#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include "einstellungen.hpp"
#include "hardware/motor/motor.hpp"
#include "hardware/pins.hpp"
#include "hardware/sensoren/endschalter.hpp"

namespace {

volatile std::sig_atomic_t abbruch = 0;  // Ctrl+C
void onSignal(int) { abbruch = 1; }

// Ctrl+C ohne SA_RESTART: auch eine wartende Eingabe bricht dann ab, und der Motor wird sauber ausgeschaltet
void signaleEinrichten() {
    struct sigaction sa {};
    sa.sa_handler = onSignal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);
}

// Eine Zeile lesen. false = Ende der Eingabe oder Ctrl+C.
bool zeile(const std::string& frage, std::string& antwort) {
    std::cout << frage << std::flush;
    if (!std::getline(std::cin, antwort) || abbruch) return false;
    return true;
}

// Zahl lesen, Komma geht auch ("14,8"). false = keine Zahl.
bool zahl(std::string text, double& wert) {
    for (char& c : text)
        if (c == ',') c = '.';
    char* ende = nullptr;
    wert = std::strtod(text.c_str(), &ende);
    return ende != text.c_str();
}

bool endschalterIn(char richtung) { return richtung == 'r' ? endschalter::rechts() : endschalter::links(); }

// Faehrt genau `schritte` Schritte in `richtung`. Gibt die wirklich gefahrenen Schritte zurueck
// (weniger, wenn Endschalter, FAULT oder Ctrl+C dazwischenkam).
// Der Endschalter bleibt der Stopp: motor.cpp haelt in jeder Richtung am Endschalter an, hier wird es nur gemeldet.
long fahre(char richtung, long schritte, double mmProMin) {
    const double periodeUs = 60e6 * pins::WEG_PRO_SCHRITT_MM / mmProMin;
    const long start = motor::position();
    auto gefahren = [&] { return std::labs(motor::position() - start); };
    motor::start(richtung, periodeUs);
    int zaehler = 0;
    while (motor::laeuft() && gefahren() < schritte && !abbruch) {
        std::this_thread::sleep_for(std::chrono::microseconds(50));  // kuerzer als ein Schritt: haelt genau an
        if (++zaehler % 10000 == 0)                                    // etwa alle 0.5 s
            std::printf("  %ld / %ld Schritte (%.2f mm laut pins.hpp)\n", gefahren(), schritte,
                        gefahren() * pins::WEG_PRO_SCHRITT_MM);
    }
    const bool selbstGestoppt = !motor::laeuft() && gefahren() < schritte && !abbruch;
    motor::stop();
    if (selbstGestoppt && endschalterIn(richtung))
        std::printf("STOPP: Endschalter %s erreicht nach %ld Schritten (%.2f mm)\n",
                    richtung == 'r' ? "rechts" : "links", gefahren(), gefahren() * pins::WEG_PRO_SCHRITT_MM);
    else if (selbstGestoppt)
        std::puts("STOPP: Motor hat selbst angehalten (Treiber meldet FAULT?)");
    return gefahren();
}

void einstellungenZeigen(double sollMm, double v, char richtung) {
    std::printf("Weg pro Schritt laut pins.hpp: %.9f mm\n", pins::WEG_PRO_SCHRITT_MM);
    std::printf("  = %.1f mm Spindel / (%g Schritte * %g Mikroschritte * Untersetzung %.3f)\n",
                pins::SPINDEL_STEIGUNG_MM, pins::VOLLSCHRITTE_PRO_UMDREHUNG, pins::MIKROSCHRITTE,
                pins::RIEMEN_UNTERSETZUNG);
    std::printf("Soll-Weg %.2f mm = %ld Schritte, %.1f mm/min, Richtung '%c' (%s)\n\n", sollMm,
                std::lround(sollMm / pins::WEG_PRO_SCHRITT_MM), v, richtung,
                richtung == einstellung::ZUG_RICHTUNG ? "Zugrichtung" : "gegen die Zugrichtung");
}

// Ergebnis einer Messung ausgeben
void auswerten(long schritte, double gemessenMm) {
    const double weg = gemessenMm / schritte;
    const double abweichung = (weg / pins::WEG_PRO_SCHRITT_MM - 1) * 100;
    // Welche Untersetzung passt dazu (Spindel, Schritte und Mikroschritte wie in pins.hpp)?
    const double untersetzung =
        pins::SPINDEL_STEIGUNG_MM / (pins::VOLLSCHRITTE_PRO_UMDREHUNG * pins::MIKROSCHRITTE * weg);
    std::printf("\n  %ld Schritte, gemessen %.3f mm -> %.9f mm pro Schritt (pins.hpp %+.2f %%)\n", schritte,
                gemessenMm, weg, abweichung);
    std::printf("  passt zu Untersetzung %.3f (eingetragen %.3f)\n", untersetzung, pins::RIEMEN_UNTERSETZUNG);
    if (std::fabs(abweichung) <= 1.0 + 1e-6)
        std::puts("  -> stimmt (Abweichung hoechstens 1 %, das ist Messgenauigkeit)");
    else if (std::fabs(untersetzung / pins::RIEMEN_UNTERSETZUNG - 2) < 0.05 ||
             std::fabs(untersetzung / pins::RIEMEN_UNTERSETZUNG - 0.5) < 0.03)
        std::puts("  -> genau Faktor 2 daneben: Mikroschritte (1/8 statt 1/16?) oder Motor mit 400 Schritten pruefen");
    else
        std::puts("  -> weicht ab: nochmal messen; bleibt es so, RIEMEN_UNTERSETZUNG in pins.hpp anpassen");
}

}  // namespace

int main(int argc, char** argv) {
    signaleEinrichten();
    double sollMm = 15, v = 20;
    if (argc > 1 && (!zahl(argv[1], sollMm) || sollMm <= 0)) return std::puts("Soll-Weg muss > 0 mm sein"), 1;
    if (argc > 2 && (!zahl(argv[2], v) || v <= 0)) return std::puts("Geschwindigkeit muss > 0 mm/min sein"), 1;
    const std::string richtungArg = argc > 3 ? argv[3] : "gegen";
    if (richtungArg != "gegen" && richtungArg != "zug") return std::puts("Richtung: gegen oder zug"), 1;
    if (v > einstellung::GESCHWINDIGKEIT_MAX_MM_MIN) {
        std::printf("Hoechstens %.0f mm/min, nehme diese\n", einstellung::GESCHWINDIGKEIT_MAX_MM_MIN);
        v = einstellung::GESCHWINDIGKEIT_MAX_MM_MIN;
    }

    std::puts("=== Weg pro Motorschritt nachmessen ===");
    // Messfahrt standardmaessig gegen die Zugrichtung, "zug" = in Zugrichtung
    const char zugRichtung = einstellung::ZUG_RICHTUNG;
    const char gegenRichtung = zugRichtung == 'r' ? 'l' : 'r';
    const char hin = richtungArg == "zug" ? zugRichtung : gegenRichtung;
    const char zurueck = hin == 'r' ? 'l' : 'r';
    einstellungenZeigen(sollMm, v, hin);
    const long soll = std::lround(sollMm / pins::WEG_PRO_SCHRITT_MM);
    std::vector<double> ergebnisse;  // mm pro Schritt
    std::string antwort;

    while (!abbruch) {
        std::printf("--- Messung %zu ---\n", ergebnisse.size() + 1);
        if (endschalterIn(hin)) {
            std::puts("Endschalter in Fahrrichtung ist gedrueckt: zuerst zurueckfahren (z. B. mit den Tastern).");
            break;
        }
        if (!zeile("Messmittel an der Klemme ansetzen, Position ablesen. Enter = losfahren, q = Ende: ", antwort) ||
            antwort == "q")
            break;

        const long gefahren = fahre(hin, soll, v);
        if (abbruch) break;
        std::printf("Gefahren: %ld Schritte (%.3f mm laut pins.hpp)\n", gefahren, gefahren * pins::WEG_PRO_SCHRITT_MM);
        if (gefahren < soll) std::puts("ACHTUNG: frueher angehalten. Den Weg trotzdem messen: gerechnet wird mit den "
                                       "wirklich gefahrenen Schritten.");

        if (!zeile("Gemessener Weg in mm (Enter = nicht auswerten): ", antwort)) break;
        double gemessen = 0;
        if (gefahren > 0 && zahl(antwort, gemessen) && gemessen > 0) {
            auswerten(gefahren, gemessen);
            ergebnisse.push_back(gemessen / gefahren);
        }

        if (!zeile("\nZurueckfahren? (j/n): ", antwort)) break;
        if (antwort == "j" || antwort == "J") {
            if (endschalterIn(zurueck)) std::puts("Endschalter in dieser Richtung ist gedrueckt: fahre nicht.");
            else fahre(zurueck, gefahren, v);
        }
        if (!zeile("Nochmal messen? (j/n): ", antwort) || (antwort != "j" && antwort != "J")) break;
    }

    motor::stop();
    if (!ergebnisse.empty()) {
        double summe = 0;
        for (double w : ergebnisse) summe += w;
        const double mittel = summe / ergebnisse.size();
        std::printf("\n=== %zu Messung(en): Mittel %.9f mm pro Schritt (pins.hpp %+.2f %%) ===\n", ergebnisse.size(),
                    mittel, (mittel / pins::WEG_PRO_SCHRITT_MM - 1) * 100);
        std::printf("Untersetzung dazu: %.3f\n",
                    pins::SPINDEL_STEIGUNG_MM / (pins::VOLLSCHRITTE_PRO_UMDREHUNG * pins::MIKROSCHRITTE * mittel));
    }
    std::puts(abbruch ? "\nAbgebrochen, Motor aus." : "\nEnde, Motor aus.");
    return 0;  // Motor-Treiber wird beim Programmende ausgeschaltet (motor.cpp)
}
