// Befehle holen, erkennen und Einstellungen speichern (Beschreibung in befehle.hpp)
#include "eingabe/befehle.hpp"

#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <sstream>

#include "ausgabe/meldungen.hpp"
#include "daten.hpp"
#include "hardware/motor/motor.hpp"
#include "messung/filter.hpp"
#include "netzwerk/befehlsserver.hpp"

namespace {

// Alle Befehle (erstes Wort einer Zeile). Ein anderes Wort wird als unbekannt gemeldet.
constexpr const char* BEFEHLE[] = {"set",   "weiter", "zurueck", "oben",       "eingespannt", "bestaetigen",
                                   "marker", "linien", "optik",  "start",      "stopp",       "quittieren",
                                   "nothalt"};

// Holt eine Zeile aus dem Terminal, sonst aus dem Netz. Ist nichts da, kommt "" zurueck (wartet nicht).
std::string zeileHolen() {
    // Laeuft das Programm ohne Terminal (stdin = /dev/null), meldet poll() immer "lesbar" und read()
    // liefert sofort 0 Bytes. Dann das Terminal nicht mehr fragen, sonst kaeme das Netz nie dran.
    static bool terminal = true;
    // Angefangene Zeile aus dem Terminal. Nur ganze Zeilen werden zu Befehlen: Wartete das Programm hier auf das
    // Enter (z. B. "stopp" mit Ctrl+D statt Enter abgeschickt), stuende die ganze Schleife, waehrend der Motor
    // weiterlaeuft – ohne Kraftgrenze, Bruch-Erkennung und Endschalter-Meldung.
    static std::string zeile;
    pollfd pfd{STDIN_FILENO, POLLIN, 0};  // Timeout 0: nur nachschauen, nicht warten
    if (terminal && poll(&pfd, 1, 0) > 0 && (pfd.revents & (POLLIN | POLLHUP))) {
        char block[256];
        const ssize_t n = ::read(STDIN_FILENO, block, sizeof block);   // liest nur, was schon da ist
        if (n <= 0) {
            // Ende von stdin (0) oder stdin nicht lesbar (-1, z. B. "nohup" macht stdin nur schreibbar).
            // Im Terminal ist 0 nur Ctrl+D: danach kann man weiter tippen.
            if (n < 0 || !isatty(STDIN_FILENO)) terminal = false;
            if (!zeile.empty()) zeile += '\n';   // ein letzter Befehl ohne Enter gilt trotzdem
        } else {
            zeile.append(block, static_cast<std::size_t>(n));
            // keine endlos lange Zeile sammeln (so lang ist kein Befehl)
            if (zeile.size() > 4096 && zeile.find('\n') == std::string::npos) zeile.clear();
        }
    }
    const auto ende = zeile.find('\n');
    if (ende != std::string::npos) {
        std::string befehl = zeile.substr(0, ende);
        zeile.erase(0, ende + 1);
        return befehl;
    }
    return befehlsserver::befehlHolen();
}

// Text in Kleinbuchstaben ("Stopp" -> "stopp")
std::string klein(std::string text) {
    for (char& ch : text) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return text;
}

// Liest das naechste Wort als Zahl. Das ganze Wort muss eine Zahl sein: "2,5" gilt als 2.5, "5abc" gilt nicht
// (mit "in >> wert" gaebe "2,5" still 2 und "abc" still 0). Sonst false und ziel bleibt wie es war.
bool leseZahl(std::istringstream& in, double& ziel) {
    std::string wort;
    if (!(in >> wort)) return false;
    std::replace(wort.begin(), wort.end(), ',', '.');
    char* ende = nullptr;
    const double wert = std::strtod(wort.c_str(), &ende);
    if (ende == wort.c_str() || *ende != '\0' || !std::isfinite(wert)) return false;
    ziel = wert;
    return true;
}

// Liest eine Zahl, die groesser als 0 sein muss. Sonst false und ziel bleibt wie es war.
bool lesePositiv(std::istringstream& in, double& ziel) {
    double wert = 0;
    if (!leseZahl(in, wert) || !(wert > 0)) return false;
    ziel = wert;
    return true;
}

// Erlaubter Bereich fuer die Hinweise, z. B. "0.01 bis 75 mm/min"
std::string bereich(double von, double bis, const char* einheit) {
    char text[64];
    std::snprintf(text, sizeof text, "%g bis %g %s", von, bis, einheit);
    return text;
}
std::string geschwindigkeitsBereich() {
    return bereich(einstellung::GESCHWINDIGKEIT_MIN_MM_MIN, einstellung::GESCHWINDIGKEIT_MAX_MM_MIN, "mm/min");
}

// Ungueltige Einstellung: melden und merken. Weiter geht es erst, wenn sie gueltig neu gesetzt wird. Sonst liefe
// der Test still mit dem alten Wert, und das Handy zeigte den Hinweis nicht, weil es gleich die Ansicht wechselt.
void abgelehnt(const std::string& was, const std::string& text) {
    meldungen::hinweis(text);
    eingabe.ungueltig = was;
    eingabe.ungueltigText = text;
}

// Befehl "set ...": Daten der Probe oder des Tests speichern
void setBefehl(std::istringstream& in) {
    std::string was;
    in >> was;
    was = klein(was);
    if (eingabe.ungueltig == was) eingabe.ungueltig.clear();  // wird neu gesetzt (ist es wieder falsch: abgelehnt())
    if (was == "name") {
        eingabe.nameOk = static_cast<bool>(in >> probe.name);
        for (char& ch : probe.name)  // Sonderzeichen ersetzen, weil der Name ein Dateiname wird
            if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '-') ch = '_';
        // Zu lange Dateinamen gehen nicht (Linux: hoechstens 255 Zeichen), der Test startete dann ohne CSV
        if (probe.name.size() > einstellung::NAME_MAX_ZEICHEN) probe.name.resize(einstellung::NAME_MAX_ZEICHEN);
    } else if (was == "probe") {  // nur uebernehmen, wenn alle drei Masse gueltig sind
        Probe neu = probe;
        eingabe.probeOk = lesePositiv(in, neu.laenge) && lesePositiv(in, neu.breite) && lesePositiv(in, neu.dicke);
        if (eingabe.probeOk) probe = neu;
        else meldungen::hinweis("Ungueltige Probe: Laenge, Breite und Dicke muessen > 0 sein");
    } else if (was == "material") {
        eingabe.materialOk = static_cast<bool>(in >> probe.material);
    } else if (was == "farbe") {
        in >> probe.farbe;
    } else if (was == "fahrweg") {  // so weit darf der Motor im Test fahren (mm), gezaehlt in Motorschritten
        if (lesePositiv(in, parameter.maxFahrweg)) eingabe.maxWegOk = true;  // reicht als Grenze des Tests
        else abgelehnt(was, "Ungueltiger Fahrweg: muss > 0 sein");
    } else if (was == "maxweg") {
        eingabe.maxWegOk = lesePositiv(in, parameter.maxWeg);
        if (!eingabe.maxWegOk) meldungen::hinweis("Ungueltiger max. Weg: muss > 0 sein");
    } else if (was == "maxdehnung") {  // Grenze in % Dehnung (Kamera, bezogen auf die Messlaenge), 0 = keine
        double dehnung = -1;
        if (leseZahl(in, dehnung) && dehnung >= 0) {
            parameter.maxDehnung = dehnung;
            if (dehnung > 0) eingabe.maxWegOk = true;
        } else {
            meldungen::hinweis("Ungueltige max. Dehnung (0 = keine Grenze)");
        }
    } else if (was == "maxkraft") {  // 0 = keine Grenze
        double kraft = -1;
        if (leseZahl(in, kraft) && kraft >= 0) parameter.maxKraft = kraft;
        else abgelehnt(was, "Ungueltige max. Kraft (0 = keine Grenze)");
    } else if (was == "geschwindigkeit") {  // mm/min, wird ueber pins::WEG_PRO_SCHRITT_MM in Schritte umgerechnet
        double v = 0;
        if (lesePositiv(in, v) && v >= einstellung::GESCHWINDIGKEIT_MIN_MM_MIN &&
            v <= einstellung::GESCHWINDIGKEIT_MAX_MM_MIN)
            parameter.geschwindigkeit = v;
        else abgelehnt(was, "Ungueltige Geschwindigkeit (" + geschwindigkeitsBereich() + ")");
    } else if (was == "egeschwindigkeit") {  // 0 = aus
        double v = -1;
        if (leseZahl(in, v) && (v == 0 || (v >= einstellung::GESCHWINDIGKEIT_MIN_MM_MIN &&
                                           v <= einstellung::GESCHWINDIGKEIT_MAX_MM_MIN)))
            parameter.geschwindigkeitE = v;
        else abgelehnt(was, "Ungueltige E-Modul-Geschwindigkeit (0 = aus, sonst " + geschwindigkeitsBereich() + ")");
    } else if (was == "vorkraft") {
        double f = -1;
        if (leseZahl(in, f) && f >= 0 && f < einstellung::UEBERLAST_N) parameter.vorkraft = f;
        else abgelehnt(was, "Ungueltige Vorkraft");
    } else if (was == "messfrequenz") {
        double f = 0;
        if (lesePositiv(in, f) && f >= einstellung::MESSFREQUENZ_MIN_HZ && f <= einstellung::MESSFREQUENZ_MAX_HZ)
            parameter.messfrequenz = f;
        else abgelehnt(was, "Ungueltige Messfrequenz (" +
                            bereich(einstellung::MESSFREQUENZ_MIN_HZ, einstellung::MESSFREQUENZ_MAX_HZ, "Hz") + ")");
    } else {
        meldungen::ereignis("Unbekannte Einstellung: " + was.substr(0, 40));
    }
}

// Befehl "optik <mm>": Linienabstand von der Kamera, kommt bei jedem Kamerabild
void optikBefehl(std::istringstream& in) {
    double mm = 0;
    // Median der letzten drei Kamerawerte: Ein einzelnes Bild mit verrutschter Linie (im Test 2 am 10.12.2026 bis 0.9 mm
    // daneben) liess die Dehnung zurueckspringen und das Diagramm hin und her laufen.
    static Median3<double> median;
    if (in >> mm) {
        werte.optik = median.neu(mm);
        werte.optikZeit = Uhr::now();
        werte.optikDa = true;
        werte.motorBeiOptik = werte.motorWeg;
    }
}

}  // namespace

namespace befehle {

// Erstes Wort der Zeile als Befehl. Gross/klein egal, "stop" = "stopp": Sonst liefe nach "Stopp" oder "stop" im
// Terminal der Test einfach weiter, ohne jede Meldung.
Befehl holen() {
    std::istringstream in(zeileHolen());
    Befehl befehl;
    in >> befehl.wort;
    befehl.wort = klein(befehl.wort);
    if (befehl.wort == "stop") befehl.wort = "stopp";
    if (!befehl.wort.empty() &&
        std::find_if(std::begin(BEFEHLE), std::end(BEFEHLE), [&](const char* b) { return befehl.wort == b; }) ==
            std::end(BEFEHLE))
        meldungen::hinweis("Unbekannter Befehl: " + befehl.wort.substr(0, 40));
    std::getline(in, befehl.rest);
    return befehl;
}

void immerGueltige(const Befehl& befehl) {
    std::istringstream in(befehl.rest);
    if (befehl.ist("set")) {
        if (zustand == Zustand::NULLEN || zustand == Zustand::PRUEFUNG)  // Test laeuft schon
            meldungen::ereignis("Waehrend der Pruefung nicht moeglich");
        else setBefehl(in);
    }
    if (befehl.ist("stopp")) motor::stop();
    if (befehl.ist("optik")) optikBefehl(in);
}

bool eingabeVollstaendig() {
    if (!eingabe.nameOk) return meldungen::hinweis("Name des Tests fehlt"), false;
    if (!eingabe.probeOk) return meldungen::hinweis("Laenge, Breite und Dicke der Probe fehlen"), false;
    if (!eingabe.materialOk) return meldungen::hinweis("Material der Probe fehlt"), false;
    if (!eingabe.maxWegOk) return meldungen::hinweis("Grenze des Tests fehlt: Fahrweg, max. Dehnung oder max. Weg"), false;
    if (!eingabe.ungueltig.empty()) return meldungen::hinweis(eingabe.ungueltigText), false;
    return true;
}

}  // namespace befehle
