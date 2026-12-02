// =============================================================================
// Hauptprogramm Pruefstand
// =============================================================================
//
// Das Programm ist eine Zustandsmaschine. Der Pruefstand ist immer in genau einem Zustand.
// Ein Befehl bringt ihn in den naechsten:
//
//   BEREIT ─weiter─> EINSPANNEN ─eingespannt─> KAMERA ─start─> NULLEN ──> PRUEFUNG (Vorlauf bis Vorkraft, dann Messung)
//     ^  <─zurueck──     │      <──zurueck───                                │
//     │                                                Bruch / Grenze / stopp / Endschalter
//     │                                                                      v
//     └──────────quittieren────────── ENDE <────────────────────────── AUSWERTEN
//
//   Bei einem Fehler (Ueberlast, Not-Aus, nothalt, Motorfehler, Waegezelle weg) -> FEHLER -> quittieren -> BEREIT
//
// Bedienelemente am Pruefstand (hardware/bedienung):
//   Not-Aus             gedrueckt -> FEHLER, quittieren geht erst, wenn er wieder entriegelt ist
//   Schluesselschalter  aus -> kein Start; waehrend des Tests ausgeschaltet -> Test bricht ab
//   LEDs                gruen = bereit, gelb = Test laeuft, rot = Fehler oder Not-Aus,
//                       blau = Kamera sieht die Probe (gruen + blau: der Taster Start startet den Test)
//   Taster Start        startet den Test (wie der Befehl "start"). Auf dem Handy gibt es dafuer keinen Knopf.
//   Taster Up / Down    Klemme von Hand fahren, solange gedrueckt (nur wenn kein Test laeuft und kein Fehler ansteht)
//
// Ablauf und Kennwerte wie bei Kunststoffen ueblich (angelehnt an ISO 527-1):
//   - Kraft wird bei NULLEN auf 0 gesetzt, die Dehnung erst beim Erreichen der Vorkraft
//     (so zaehlt das Spiel in den Klemmen nicht als Dehnung)
//   - Messlaenge L0 = Abstand der zwei Linien bei Vorkraft (wie bei einem Video-Extensometer).
//     Dehnung = Weg / L0. Nur ohne Kamerawert wird die eingegebene Probenlaenge genommen.
//   - E-Modul: Regressionsgerade zwischen 0.05 % und 0.25 % Dehnung. Dafuer kann langsamer gefahren
//     werden (ISO 527: 1 mm/min), danach schaltet der Motor auf die Pruefgeschwindigkeit um
//   - Zugfestigkeit (Rm) und Dehnung bei Hoechstkraft, Bruchspannung und Bruchdehnung (A),
//     Dehngrenze Rp0.2 (Parallele zur E-Modul-Geraden, 0.2 % verschoben)
//
// Die Schleife in main() macht immer wieder dasselbe:
//   1. Kraft und Ausdehnung neu lesen
//   2. schauen, ob ein Befehl gekommen ist
//   3. Befehle ausfuehren, die immer gehen (set, stopp, optik)
//   4. Fehler pruefen
//   5. im switch: das tun, was im aktuellen Zustand dran ist
//
// Befehle kommen auf zwei Wegen, beide gleich behandelt:
//   - im Terminal eintippen und Enter druecken (zum Testen ohne Handy)
//   - ueber das Netz (TCP 127.0.0.1:7000): dorthin verbindet sich webserver/server.py und leitet
//     die Knoepfe vom Handy weiter. "marker", "linien" und "optik" schickt der Webserver selbst aus dem Kamerabild.
//   set name <n> | set probe <L> <b> <d> | set material <m> | set farbe <f>
//   set maxdehnung <%> | set maxweg <mm> | set maxkraft <N> | set geschwindigkeit <mm/min> | set messfrequenz <Hz> | set vorkraft <N>
//   set egeschwindigkeit <mm/min>  (Geschwindigkeit bis zum Ende des E-Modul-Bereichs, 0 = gleich wie sonst)
//   weiter | zurueck | eingespannt | bestaetigen | marker 0|1 | linien 0|1 | optik <mm> | start | stopp
//   quittieren | nothalt
//
// Ueber das Netz gehen Zeilen mit JSON zurueck (der Webserver gibt sie unveraendert ans Handy):
//   {"zustand": "BEREIT", "kraft": 0.0, "weg": 0.0, "dehnung": 0.0}   Zustand und Messwerte (5x pro Sekunde,
//                                                       waehrend der Pruefung bei jeder Messung)
//   {"hinweis": "..."}   warum ein Befehl abgelehnt wurde ("" = Hinweis auf dem Handy loeschen)
//   {"ereignis": "..."}  sonstige Info
//   {"ergebnis": "..."}  Ergebnis am Ende des Tests (Text)
//   {"kennwerte": {...}} Kennwerte am Ende des Tests (Zahlen, siehe kennwerteSenden)
//   {"csv": "name"}      unter diesem Namen wird die CSV gespeichert (ohne .csv)
// Waehrend der Pruefung, solange die Vorkraft noch nicht erreicht ist, hat der Status "vorlauf": true.
// Das Handy entscheidet nichts selbst: es zeigt immer die Ansicht zum Zustand, den es hier bekommt.
//
// Beenden: Ctrl+C
#include <poll.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "hardware/bedienung/bedienung.hpp"
#include "hardware/motor/motor.hpp"
#include "hardware/pins.hpp"
#include "hardware/sensoren/waegezelle.hpp"
#include "netzwerk/befehlsserver.hpp"

// =============================================================================
// Einstellungen – hier kann man Werte aendern
// =============================================================================
namespace einstellung {

constexpr char ZUG_RICHTUNG = 'r';                // Motor dreht beim Ziehen rechts ('r') oder links ('l')
constexpr double MESSFREQUENZ_HZ = 10;            // so oft pro Sekunde wird gemessen (= Messrate des HX711,
                                                  // schneller gibt nur doppelte Kraftwerte)
constexpr double MESSFREQUENZ_MAX_HZ = 50;        // hoechstens so oft
constexpr double GESCHWINDIGKEIT_MM_MIN = 5;      // Zuggeschwindigkeit, wenn nichts eingegeben wird
// Hoechste Geschwindigkeit ergibt sich aus pins::SCHRITT_PERIODE_MIN_US und pins::WEG_PRO_SCHRITT_MM
constexpr double GESCHWINDIGKEIT_MAX_MM_MIN = 60e6 * pins::WEG_PRO_SCHRITT_MM / pins::SCHRITT_PERIODE_MIN_US;
constexpr double HANDFAHRT_MM_MIN = 30;           // Geschwindigkeit beim Fahren mit den Tastern Up / Down
constexpr double HANDFAHRT_MAX_KRAFT_N = 5;       // Handfahrt haelt an, sobald die Waegezelle so viel Kraft misst (Zug
                                                  // oder Druck). Weiter geht es dann nur in die entlastende Richtung
constexpr double VORKRAFT_N = 1.0;                // ab dieser Kraft zaehlt die Dehnung (0 = sofort)
constexpr int OPTIK_GUELTIG_MS = 500;             // ein Kamerawert ist so lange gueltig
constexpr int WAEGEZELLE_AUSFALL_MS = 1000;       // so lange kein Kraftwert -> Fehler
constexpr double UEBERLAST_N = 1000;              // mehr Kraft -> Fehler
constexpr double E_MODUL_VON_PROZENT = 0.05;      // E-Modul wird zwischen 0.05 % ...
constexpr double E_MODUL_BIS_PROZENT = 0.25;      // ... und 0.25 % Dehnung berechnet
constexpr double E_MODUL_WEG_FAKTOR = 3;          // Sieht die Kamera nach so viel mal dem Weg, den 0.25 % Dehnung
                                                  // der Probenlaenge braucht, immer noch keine 0.25 %, wird trotzdem
                                                  // auf die Pruefgeschwindigkeit umgeschaltet (sonst faehrt der
                                                  // ganze Test mit 1 mm/min, z. B. Linien auf Papier statt auf einer Probe)
constexpr double BRUCH_KRAFT_ANTEIL = 0.5;        // Bruch = Kraft faellt unter 50 % der Hoechstkraft ...
constexpr double BRUCH_MIN_KRAFT_N = 10;          // ... aber erst, wenn die Hoechstkraft mindestens so gross war
                                                  // (sonst waere Rauschen am Anfang schon ein "Bruch")
constexpr double RP_VERSATZ_PROZENT = 0.2;        // Dehngrenze Rp0.2: 0.2 % plastische Dehnung
constexpr int KAMERA_AUSFALL_ABBRUCH_MS = 3000;   // so lange kein Linienabstand in der Pruefung -> Test abbrechen
constexpr double VORLAUF_MAX_WEG_MM = 5;          // Vorkraft nach so viel Motorweg nicht erreicht -> Test abbrechen
                                                  // (Probe rutscht, Klemme offen, Waegezelle falsch kalibriert)
constexpr double KRAFT_NEGATIV_N = 5;             // im Vorlauf mehr Druck als das -> Fehler (Waegezelle verpolt?)
constexpr bool MARKER_NOETIG = true;              // false = Test geht auch ohne Kamera
constexpr bool LINIEN_NOETIG = true;              // false = Test geht auch ohne bestaetigtes Linienpaar
constexpr const char* ORDNER_MESSUNGEN = "daten/messungen";   // hier werden die CSV-Dateien gespeichert
constexpr unsigned short BEFEHL_PORT = 7000;      // TCP-Port fuer Befehle vom Webserver (gleich wie in webserver/cpp_verbindung.py)
constexpr int STATUS_MS = 200;                    // so oft Zustand und Messwerte ans Netz (ausser in der Pruefung)

}  // namespace einstellung

// =============================================================================
// Daten
// =============================================================================
using Uhr = std::chrono::steady_clock;

// Alle Zustaende des Pruefstands
enum class Zustand { BEREIT, EINSPANNEN, KAMERA, NULLEN, PRUEFUNG, AUSWERTEN, ENDE, FEHLER };

// Die Probe, die geprueft wird
struct Probe {
    std::string name = "test";                 // Name des Tests = Name der CSV-Datei
    std::string material;                      // z. B. PLA
    std::string farbe;                         // Farbe der Probe, z. B. schwarz
    double laenge = 0, breite = 0, dicke = 0;  // in mm (laenge = Probenlaenge, nur zur Information
                                               // und als Ersatz, wenn die Kamera keine Messlaenge liefert)
    double spannungMPa(double kraft) const { return kraft / (breite * dicke); }  // Kraft -> Spannung in MPa
};

// Einstellungen fuer einen Test
struct Pruefparameter {
    double maxWeg = 0;       // Test endet bei diesem Weg (mm), 0 = keine Grenze
    double maxDehnung = 0;   // Test endet bei dieser Dehnung (%), 0 = keine Grenze
    double maxKraft = 0;  // Test endet bei dieser Kraft (N), 0 = keine Grenze
    double geschwindigkeit = einstellung::GESCHWINDIGKEIT_MM_MIN;  // mm/min
    double messfrequenz = einstellung::MESSFREQUENZ_HZ;            // Messungen pro Sekunde
    double vorkraft = einstellung::VORKRAFT_N;                     // N, ab hier zaehlt die Dehnung
    double geschwindigkeitE = 0;   // mm/min bis E_MODUL_BIS_PROZENT Dehnung, 0 = immer `geschwindigkeit`

    // Zeit pro Motorschritt fuer eine Geschwindigkeit in mm/min
    static double schrittPeriodeUs(double mmProMin) { return 60e6 * pins::WEG_PRO_SCHRITT_MM / mmProMin; }
    // Geschwindigkeit am Anfang des Tests
    double startGeschwindigkeit() const { return geschwindigkeitE > 0 ? geschwindigkeitE : geschwindigkeit; }
};

// Was schon eingegeben wurde. Erst wenn alles da ist, geht es weiter.
struct Eingabe {
    bool nameOk = false, probeOk = false, materialOk = false, maxWegOk = false;
    bool bestaetigt = false;  // Probe ist gut zu sehen
    bool marker = false;      // Kamera sieht die 4 Marker
    bool linien = false;      // Linienpaar ist auf dem Handy bestaetigt und wird verfolgt (sonst kein Weg)
    std::string ungueltig;    // zuletzt abgelehnte Einstellung (z. B. "geschwindigkeit"), "" = keine
    std::string ungueltigText;  // Hinweis dazu
};

// Die aktuellen Messwerte. Werden in jedem Durchlauf neu gelesen.
struct Messwerte {
    double kraftRoh = 0;          // Kraft von der Waegezelle (N)
    double kraftNull = 0;         // Kraft beim Nullen, wird abgezogen
    Uhr::time_point kraftZeit;    // wann der letzte Kraftwert kam

    bool optikDa = false;         // schon ein Wert von der Kamera da?
    double optik = 0;             // Abstand der zwei Linien auf der Probe, gemessen von der Kamera (mm)
    double optikNull = 0;         // Linienabstand beim Nullen, wird abgezogen
    Uhr::time_point optikZeit;    // wann der letzte Kamerawert kam

    // Kraft seit dem Nullen
    double kraft() const { return kraftRoh - kraftNull; }

    // Ist der letzte Kamerawert noch frisch? (sonst: Kamera verdeckt, Marker oder Linien nicht gefunden)
    bool optikAktuell() const {
        return optikDa && Uhr::now() - optikZeit < std::chrono::milliseconds(einstellung::OPTIK_GUELTIG_MS);
    }

    // Weg = wie viel weiter die zwei Linien seit dem Nullen auseinander sind (mm).
    // Faellt die Kamera kurz aus, bleibt der letzte Wert stehen (statt auf 0 zu springen, was in
    // der CSV und bei der Bruch-Erkennung falsch waere). Noch gar kein Kamerawert: 0.
    double weg() const { return optikDa ? optik - optikNull : 0; }  // TODO: bei Ausfall Weg vom Motor nehmen
};

// Eine einzelne Messung waehrend des Tests
struct Messpunkt {
    double zeit = 0, weg = 0, kraft = 0, dehnung = 0, spannung = 0;
};

// Alles zum laufenden (oder letzten) Test
struct Test {
    std::vector<Messpunkt> reihe;                                      // alle Messungen
    bool vorkraftErreicht = false;                                     // false = noch im Vorlauf
    bool bruch = false;                                                // Test endete mit Bruch
    bool schnell = false;                                              // schon auf Pruefgeschwindigkeit umgeschaltet
    double messlaenge = 0;                                             // L0 in mm (Linienabstand bei Vorkraft)
    double maxKraft = 0, maxSpannung = 0, maxDehnung = 0, eModul = 0;  // Ergebnis
    double dehnungBeiMaxKraft = 0;                                     // Dehnung bei Hoechstkraft (%)
    double bruchSpannung = 0, bruchDehnung = 0;                        // letzter Punkt vor dem Bruch
    double rp02 = 0;                                                   // Dehngrenze Rp0.2 (MPa), 0 = nicht bestimmbar
    std::string grund;                                                 // warum der Test aufgehoert hat
    std::ofstream csv;                                                 // offene CSV-Datei
    std::string csvDatei;                                              // Name der CSV-Datei
    std::string datum;                                                 // Start des Tests, fuer die CSV
    Uhr::time_point start, naechsteMessung;                            // Zeiten
};

// Die Daten des Programms (gelten ueberall in dieser Datei)
static Zustand zustand = Zustand::BEREIT;
static Probe probe;
static Pruefparameter parameter;
static Eingabe eingabe;
static Messwerte werte;
static Test test;

// Wird bei Ctrl+C auf 0 gesetzt -> Schleife hoert auf
static volatile std::sig_atomic_t laufen = 1;
static void onSignal(int) { laufen = 0; }

// =============================================================================
// Ein- und Ausgabe: Terminal und Netz (Handy ueber webserver/server.py)
// =============================================================================

// Holt eine Zeile aus dem Terminal, sonst aus dem Netz. Ist nichts da, kommt "" zurueck (wartet nicht).
static std::string befehlHolen() {
    // Laeuft das Programm ohne Terminal (stdin = /dev/null), meldet poll() immer "lesbar" und read()
    // liefert sofort 0 Bytes. Dann das Terminal nicht mehr fragen, sonst kaeme das Netz nie dran.
    static bool terminal = true;
    pollfd pfd{STDIN_FILENO, POLLIN, 0};  // Timeout 0: nur nachschauen, nicht warten
    if (terminal && poll(&pfd, 1, 0) > 0 && (pfd.revents & (POLLIN | POLLHUP))) {
        std::string zeile;
        char ch;
        ssize_t n = 0;
        while ((n = ::read(STDIN_FILENO, &ch, 1)) == 1 && ch != '\n') zeile += ch;
        // Ende von stdin (0) oder stdin nicht lesbar (-1, z. B. "nohup" macht stdin nur schreibbar)
        if (n <= 0 && zeile.empty()) terminal = false;
        else return zeile;
    }
    return befehlsserver::befehlHolen();
}

// Text als JSON-String in Anfuehrungszeichen. " und \ bekommen ein \ davor, Steuerzeichen
// (z. B. Zeilenumbruch) werden zu Leerzeichen, sonst waere die JSON-Zeile kaputt.
static std::string json(const std::string& text) {
    std::string aus = "\"";
    for (const char ch : text) {
        if (ch == '"' || ch == '\\') aus += '\\';
        aus += (static_cast<unsigned char>(ch) < 0x20) ? ' ' : ch;
    }
    return aus + "\"";
}

// Eine Meldung ans Netz, z. B. {"hinweis": "..."}
static void meldungSenden(const char* art, const std::string& text) {
    befehlsserver::senden(std::string("{\"") + art + "\": " + json(text) + "}");
}

// Zustand als Text, z. B. "BEREIT"
static const char* zustandName(Zustand z) {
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

// Zustand und Messwerte ans Netz, z. B. {"zustand": "PRUEFUNG", "kraft": 12.3, "weg": 0.45}.
// Damit schaltet das Handy die Ansicht um und zeichnet Werte und Diagramm.
static void statusSenden(double kraft, double weg) {
    char zeile[200];
    const double dehnung = test.messlaenge > 0 ? weg / test.messlaenge * 100 : 0;
    const bool vorlauf = zustand == Zustand::PRUEFUNG && !test.vorkraftErreicht;
    std::snprintf(zeile, sizeof zeile, "{\"zustand\": \"%s\", \"kraft\": %.4f, \"weg\": %.5f, \"dehnung\": %.5f%s}",
                  zustandName(zustand), kraft, weg, dehnung, vorlauf ? ", \"vorlauf\": true" : "");
    befehlsserver::senden(zeile);
}

// Meldungen ausgeben (Terminal und Netz)
static void hinweisMelden(const std::string& t) {  // warum es nicht weitergeht
    std::printf("   abgelehnt: %s\n", t.c_str());
    meldungSenden("hinweis", t);
}
static void ereignisMelden(const std::string& t) {  // sonstige Info
    std::printf("   %s\n", t.c_str());
    meldungSenden("ereignis", t);
}

// In einen neuen Zustand wechseln
static void wechsle(Zustand neu) {
    std::printf("   %s -> %s\n", zustandName(zustand), zustandName(neu));
    zustand = neu;
    statusSenden(werte.kraft(), werte.weg());  // das Handy sofort umschalten
}

// Aktuelle Werte ausgeben: Terminal hoechstens 1x pro Sekunde (sonst wird es zu viel),
// Netz alle STATUS_MS. In der Pruefung (nach dem Vorlauf) nicht: dort schickt jede Messung ihre Werte selbst,
// damit im Diagramm auf dem Handy genau die Punkte der CSV erscheinen.
static void datenstreamSenden() {
    static Uhr::time_point naechsteAusgabe, naechsterStatus;
    const auto jetzt = Uhr::now();
    if (jetzt >= naechsterStatus && (zustand != Zustand::PRUEFUNG || !test.vorkraftErreicht)) {
        naechsterStatus = jetzt + std::chrono::milliseconds(einstellung::STATUS_MS);
        statusSenden(werte.kraft(), werte.weg());
    }
    if (jetzt < naechsteAusgabe) return;
    naechsteAusgabe = jetzt + std::chrono::seconds(1);
    // Der Weg gilt nur ab dem Nullen. Vor dem Test den gemessenen Linienabstand zeigen (zum Ausrichten).
    const bool testLaeuft = zustand == Zustand::PRUEFUNG || zustand == Zustand::AUSWERTEN || zustand == Zustand::ENDE;
    char optik[48] = "Linienabstand -";
    if (testLaeuft) std::snprintf(optik, sizeof optik, "Weg = %.4f mm", werte.weg());
    else if (werte.optikAktuell()) std::snprintf(optik, sizeof optik, "Linienabstand = %.4f mm", werte.optik);
    std::printf("[%s] F = %.3f N  %s  Motor %s\n", zustandName(zustand), werte.kraft(), optik,
                motor::laeuft() ? "laeuft" : "steht");
}

// Ergebnis am Ende des Tests ausgeben
static void ergebnisMelden() {
    std::string text = test.grund;
    char teil[120];
    std::snprintf(teil, sizeof teil, " · Fmax %.1f N · Rm %.2f MPa bei %.2f %%", test.maxKraft, test.maxSpannung,
                  test.dehnungBeiMaxKraft);
    text += teil;
    if (test.bruch) std::snprintf(teil, sizeof teil, " · Bruch bei %.2f %% (%.2f MPa)", test.bruchDehnung, test.bruchSpannung);
    else std::snprintf(teil, sizeof teil, " · kein Bruch");
    text += teil;
    if (test.eModul > 0) std::snprintf(teil, sizeof teil, " · E %.0f MPa", test.eModul);
    else std::snprintf(teil, sizeof teil, " · E nicht bestimmbar");
    text += teil;
    if (test.rp02 > 0) {
        std::snprintf(teil, sizeof teil, " · Rp0.2 %.2f MPa", test.rp02);
        text += teil;
    }
    std::printf("   ERGEBNIS: %s\n", text.c_str());
    meldungSenden("ergebnis", text);

    // Dieselben Werte als Zahlen fuer die Ergebnis-Ansicht auf dem Handy (0 = nicht bestimmbar)
    char json[400];
    std::snprintf(json, sizeof json,
                  "{\"kennwerte\": {\"fmax_n\": %.3f, \"rm_mpa\": %.3f, \"dehnung_fmax_prozent\": %.4f, "
                  "\"bruch\": %s, \"bruchspannung_mpa\": %.3f, \"bruchdehnung_prozent\": %.4f, "
                  "\"e_modul_mpa\": %.1f, \"rp02_mpa\": %.3f, \"punkte\": %zu}}",
                  test.maxKraft, test.maxSpannung, test.dehnungBeiMaxKraft, test.bruch ? "true" : "false",
                  test.bruchSpannung, test.bruchDehnung, test.eModul, test.rp02, test.reihe.size());
    befehlsserver::senden(json);
}

// =============================================================================
// Funktionen fuer die Zustaende
// =============================================================================

// Neue Kraft lesen – aber nur, wenn die Waegezelle schon einen neuen Wert hat (wartet nicht).
static void werteAktualisieren(Waegezelle& waage) {
    if (!waage.bereit()) return;
    if (const auto kraft = waage.kraftLesen()) {
        werte.kraftRoh = *kraft;
        werte.kraftZeit = Uhr::now();
    }
}

// Liest eine Zahl, die groesser als 0 sein muss. Sonst false und ziel bleibt wie es war.
static bool lesePositiv(std::istringstream& in, double& ziel) {
    double wert = 0;
    if (!(in >> wert) || !(wert > 0)) return false;
    ziel = wert;
    return true;
}

// Ungueltige Einstellung: melden und merken. Weiter geht es erst, wenn sie gueltig neu gesetzt wird. Sonst liefe
// der Test still mit dem alten Wert, und das Handy zeigte den Hinweis nicht, weil es gleich die Ansicht wechselt.
static void abgelehnt(const std::string& was, const std::string& text) {
    hinweisMelden(text);
    eingabe.ungueltig = was;
    eingabe.ungueltigText = text;
}

// Befehl "set ...": Daten der Probe oder des Tests speichern
static void setBefehl(std::istringstream& in) {
    std::string was;
    in >> was;
    if (eingabe.ungueltig == was) eingabe.ungueltig.clear();  // wird neu gesetzt (ist es wieder falsch: abgelehnt())
    if (was == "name") {
        eingabe.nameOk = static_cast<bool>(in >> probe.name);
        for (char& ch : probe.name)  // Sonderzeichen ersetzen, weil der Name ein Dateiname wird
            if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '-') ch = '_';
    } else if (was == "probe") {  // nur uebernehmen, wenn alle drei Masse gueltig sind
        Probe neu = probe;
        eingabe.probeOk = lesePositiv(in, neu.laenge) && lesePositiv(in, neu.breite) && lesePositiv(in, neu.dicke);
        if (eingabe.probeOk) probe = neu;
        else hinweisMelden("Ungueltige Probe: Laenge, Breite und Dicke muessen > 0 sein");
    } else if (was == "material") {
        eingabe.materialOk = static_cast<bool>(in >> probe.material);
    } else if (was == "farbe") {
        in >> probe.farbe;
    } else if (was == "maxweg") {
        eingabe.maxWegOk = lesePositiv(in, parameter.maxWeg);
        if (!eingabe.maxWegOk) hinweisMelden("Ungueltiger max. Weg: muss > 0 sein");
    } else if (was == "maxdehnung") {  // Grenze in % Dehnung (bezogen auf die gemessene Messlaenge)
        eingabe.maxWegOk = lesePositiv(in, parameter.maxDehnung);
        if (!eingabe.maxWegOk) hinweisMelden("Ungueltige max. Dehnung: muss > 0 sein");
    } else if (was == "maxkraft") {
        double kraft = 0;
        in >> kraft;
        parameter.maxKraft = kraft > 0 ? kraft : 0;
    } else if (was == "geschwindigkeit") {  // mm/min, wird ueber pins::WEG_PRO_SCHRITT_MM in Schritte umgerechnet
        double v = 0;
        if (lesePositiv(in, v) && v <= einstellung::GESCHWINDIGKEIT_MAX_MM_MIN) parameter.geschwindigkeit = v;
        else abgelehnt(was, "Ungueltige Geschwindigkeit (hoechstens " +
                            std::to_string(static_cast<int>(einstellung::GESCHWINDIGKEIT_MAX_MM_MIN)) + " mm/min)");
    } else if (was == "egeschwindigkeit") {  // 0 = aus
        double v = -1;
        if ((in >> v) && v >= 0 && v <= einstellung::GESCHWINDIGKEIT_MAX_MM_MIN) parameter.geschwindigkeitE = v;
        else abgelehnt(was, "Ungueltige E-Modul-Geschwindigkeit (0 bis " +
                            std::to_string(static_cast<int>(einstellung::GESCHWINDIGKEIT_MAX_MM_MIN)) + " mm/min)");
    } else if (was == "vorkraft") {
        double f = -1;
        if ((in >> f) && f >= 0 && f < einstellung::UEBERLAST_N) parameter.vorkraft = f;
        else abgelehnt(was, "Ungueltige Vorkraft");
    } else if (was == "messfrequenz") {
        double f = 0;
        if (lesePositiv(in, f) && f <= einstellung::MESSFREQUENZ_MAX_HZ) parameter.messfrequenz = f;
        else abgelehnt(was, "Ungueltige Messfrequenz");
    } else {
        ereignisMelden("Unbekannte Einstellung: " + was);
    }
}

// BEREIT: Ist alles eingegeben? Wenn nicht, sagen was fehlt.
static bool eingabePruefen() {
    if (!eingabe.nameOk) return hinweisMelden("Name des Tests fehlt"), false;
    if (!eingabe.probeOk) return hinweisMelden("Laenge, Breite und Dicke der Probe fehlen"), false;
    if (!eingabe.materialOk) return hinweisMelden("Material der Probe fehlt"), false;
    if (!eingabe.maxWegOk) return hinweisMelden("Max. Dehnung (oder max. Weg) fehlt"), false;
    if (!eingabe.ungueltig.empty()) return hinweisMelden(eingabe.ungueltigText), false;
    return true;
}

// EINSPANNEN: Klemmen auf die Laenge der Probe fahren. true = fertig.
static bool klemmenPositionieren() {
    // TODO: Motor fahren, bis der Abstand der Klemmen stimmt
    return true;
}

// KAMERA: Darf der Test starten? (bestaetigt, Marker im Bild und frischer Linienabstand)
static bool startPruefen() {
    if (!bedienung::freigabe()) return hinweisMelden("Schluesselschalter ist aus"), false;
    if (!eingabe.bestaetigt) return hinweisMelden("Zuerst bestaetigen, dass die Probe gut sichtbar ist"), false;
    if (einstellung::MARKER_NOETIG && !eingabe.marker) return hinweisMelden("Die 4 Marker sind nicht im Bild"), false;
    // Auch der letzte Abstand muss frisch sein: Kommt von der Kamera nichts mehr (Video auf dem Handy
    // steht, Webserver weg), bleibt "linien" auf 1 stehen und der Test liefe ohne Wegmessung los.
    if (einstellung::LINIEN_NOETIG && (!eingabe.linien || !werte.optikAktuell()))
        return hinweisMelden("Linienpaar nicht bestaetigt oder gerade nicht sichtbar"), false;
    return true;
}

// NULLEN: aktuelle Kraft und Ausdehnung gelten ab jetzt als 0
static void sensorenNullen() {
    werte.kraftNull = werte.kraftRoh;
    werte.optikNull = werte.optik;
}

// Messlaenge L0: aktueller Linienabstand der Kamera, ohne Kamerawert die eingegebene Probenlaenge
static double messlaengeJetzt() {
    if (werte.optikDa && werte.optik > 0) return werte.optik;
    ereignisMelden("Kein Linienabstand: Dehnung wird auf die eingegebene Probenlaenge bezogen");
    return probe.laenge;
}

// NULLEN: alte Messungen loeschen, CSV-Datei anlegen, Uhr starten
static void testStarten() {
    test = Test{};
    test.vorkraftErreicht = parameter.vorkraft <= 0;
    test.messlaenge = messlaengeJetzt();  // ohne Vorkraft gilt der Abstand beim Start

    // CSV-Datei anlegen. Eine alte Messung mit demselben Namen wird nie ueberschrieben:
    // dann heisst die neue name_2.csv, name_3.csv, ...
    std::filesystem::create_directories(einstellung::ORDNER_MESSUNGEN);
    std::string name = probe.name;
    for (int nr = 2; std::filesystem::exists(std::string(einstellung::ORDNER_MESSUNGEN) + "/" + name + ".csv"); ++nr)
        name = probe.name + "_" + std::to_string(nr);
    test.csvDatei = std::string(einstellung::ORDNER_MESSUNGEN) + "/" + name + ".csv";
    meldungSenden("csv", name);  // das Handy laedt die Datei spaeter unter diesem Namen herunter
    test.csv.open(test.csvDatei);
    if (!test.csv) ereignisMelden("CSV kann nicht geschrieben werden: " + test.csvDatei);  // Test laeuft trotzdem

    char datum[32];
    const std::time_t jetzt = std::time(nullptr);
    std::strftime(datum, sizeof datum, "%Y-%m-%d %H:%M:%S", std::localtime(&jetzt));
    test.datum = datum;
    // Waehrend des Tests nur die Messpunkte (falls das Programm abstuerzt, sind sie gesichert).
    // Am Ende schreibt protokollSchreiben() die ganze Datei schoen neu.
    test.csv << "Messung laeuft (Datei wird am Ende neu geschrieben);" << datum << std::endl;   // endl = sofort schreiben

    test.start = test.naechsteMessung = Uhr::now();
}

// PRUEFUNG: Ist es Zeit fuer die naechste Messung? (z. B. alle 50 ms bei 20 Hz)
static bool messtaktFaellig() {
    const auto jetzt = Uhr::now();
    if (jetzt < test.naechsteMessung) return false;
    const auto abstand = std::chrono::duration_cast<Uhr::duration>(
        std::chrono::duration<double>(1.0 / parameter.messfrequenz));
    test.naechsteMessung += abstand;
    // War das Programm kurz zu langsam: verpasste Messungen nicht alle nachholen
    if (test.naechsteMessung < jetzt) test.naechsteMessung = jetzt + abstand;
    return true;
}

// PRUEFUNG: melden, wenn die Kamera keinen Linienabstand mehr liefert und wenn er wieder da ist.
// Nur beim Wechsel melden, nicht in jedem Durchlauf. Der Test laeuft dabei weiter.
static void kameraUeberwachen() {
    static bool fehlt = false;  // static: bleibt von einem Aufruf zum naechsten erhalten
    const bool fehltJetzt = !werte.optikAktuell();
    if (fehltJetzt == fehlt) return;
    fehlt = fehltJetzt;
    const std::string text = fehlt ? "Kamera: kein Linienabstand – letzter Weg wird gehalten" : "";
    std::printf("   %s\n", fehlt ? text.c_str() : "Kamera: Linienabstand wieder da");
    meldungSenden("hinweis", text);  // "" = Hinweis auf dem Handy wieder loeschen
}

// PRUEFUNG, Vorlauf: Bis die Vorkraft erreicht ist, wird die Dehnung laufend neu genullt
// (das Spiel in den Klemmen ist keine Dehnung der Probe). true = Vorkraft jetzt erreicht.
static bool vorlauf() {
    werte.optikNull = werte.optik;
    if (werte.kraft() < parameter.vorkraft) return false;
    test.vorkraftErreicht = true;
    test.messlaenge = messlaengeJetzt();
    test.start = test.naechsteMessung = Uhr::now();  // Zeit 0 = Vorkraft erreicht
    char text[80];
    std::snprintf(text, sizeof text, "Vorkraft %.2f N erreicht, Messlaenge L0 = %.3f mm", parameter.vorkraft,
                  test.messlaenge);
    ereignisMelden(text);
    return true;
}

// PRUEFUNG: Liefert die Kamera zu lange keinen Linienabstand, ist der Weg unbekannt:
// dann laeuft der Test nicht blind weiter (max. Weg und Dehnung koennten nicht mehr geprueft werden).
static bool kameraZuLangeWeg() {
    if (!einstellung::LINIEN_NOETIG) return false;
    return !werte.optikDa ||
           Uhr::now() - werte.optikZeit > std::chrono::milliseconds(einstellung::KAMERA_AUSFALL_ABBRUCH_MS);
}

// PRUEFUNG: aktuelle Werte als Messpunkt speichern (Liste und CSV)
static Messpunkt messdatenSpeichern() {
    Messpunkt p;
    p.zeit = std::chrono::duration<double>(Uhr::now() - test.start).count();
    p.weg = werte.weg();
    p.kraft = werte.kraft();
    p.dehnung = p.weg / test.messlaenge * 100;
    p.spannung = probe.spannungMPa(p.kraft);

    test.reihe.push_back(p);
    test.maxKraft = std::max(test.maxKraft, p.kraft);
    test.maxSpannung = std::max(test.maxSpannung, p.spannung);
    test.maxDehnung = std::max(test.maxDehnung, p.dehnung);
    // std::endl schreibt sofort auf die Karte (sonst bleiben einige hundert Punkte im Puffer und sind bei
    // einem Absturz, Stromausfall oder kill weg). Bei hoechstens 50 Punkten pro Sekunde kein Problem.
    if (test.csv.is_open())
        test.csv << p.zeit << ';' << p.weg << ';' << p.kraft << ';' << p.dehnung << ';' << p.spannung << std::endl;
    return p;
}

// PRUEFUNG: Nach dem E-Modul-Bereich von der langsamen E-Modul-Geschwindigkeit auf die Pruefgeschwindigkeit
static void geschwindigkeitUmschalten(const Messpunkt& p) {
    if (test.schnell || parameter.geschwindigkeitE <= 0) return;
    // Weg des Motors seit der Vorkraft (faehrt bis hier konstant mit der E-Modul-Geschwindigkeit)
    const double wegMotor = p.zeit * parameter.geschwindigkeitE / 60;
    const bool kameraZuWenig =
        wegMotor >= einstellung::E_MODUL_WEG_FAKTOR * einstellung::E_MODUL_BIS_PROZENT / 100 * probe.laenge;
    if (p.dehnung < einstellung::E_MODUL_BIS_PROZENT && !kameraZuWenig) return;
    test.schnell = true;
    if (p.dehnung < einstellung::E_MODUL_BIS_PROZENT)
        hinweisMelden("Kamera sieht kaum Dehnung: E-Modul unsicher, weiter mit Pruefgeschwindigkeit");
    if (parameter.geschwindigkeitE == parameter.geschwindigkeit) return;
    motor::start(einstellung::ZUG_RICHTUNG, Pruefparameter::schrittPeriodeUs(parameter.geschwindigkeit));
    char text[80];
    std::snprintf(text, sizeof text, "E-Modul-Bereich fertig: weiter mit %.1f mm/min", parameter.geschwindigkeit);
    ereignisMelden(text);
}

// PRUEFUNG: Soll der Test wegen der Kraft aufhoeren (Grenze oder Bruch)? Gibt den Grund zurueck, "" = weitermachen.
// Braucht keinen Kamerawert, darum auch in Luecken der Kamera.
static std::string kraftGrenzePruefen(double kraft) {
    if (parameter.maxKraft > 0 && kraft >= parameter.maxKraft) return "Max. Kraft erreicht";
    if (test.maxKraft >= einstellung::BRUCH_MIN_KRAFT_N && kraft < test.maxKraft * einstellung::BRUCH_KRAFT_ANTEIL) {
        test.bruch = true;
        return "Bruch erkannt";
    }
    return "";
}

// PRUEFUNG: Soll der Test aufhoeren? Gibt den Grund zurueck, "" = weitermachen.
static std::string grenzePruefen(const Messpunkt& p) {
    if (parameter.maxDehnung > 0 && p.dehnung >= parameter.maxDehnung) return "Max. Dehnung erreicht";
    if (parameter.maxWeg > 0 && p.weg >= parameter.maxWeg) return "Max. Weg erreicht";
    return kraftGrenzePruefen(p.kraft);
}

// PRUEFUNG, Vorlauf: Hier laufen die Grenzen oben noch nicht (es gibt noch keine Dehnung). Ohne diese Pruefung
// fuehre der Motor bis zum Endschalter, wenn die Vorkraft nie kommt (z. B. Waegezelle verpolt: die Probe reisst,
// aber es wird kein einziger Punkt gespeichert). Gibt den Grund zum Abbrechen zurueck, "" = weiter.
static std::string vorlaufGrenzePruefen() {
    if (parameter.maxKraft > 0 && werte.kraft() >= parameter.maxKraft) return "Max. Kraft erreicht (im Vorlauf)";
    // Im Vorlauf faehrt der Motor gleichmaessig mit der Startgeschwindigkeit, test.start ist der Start des Motors
    const double wegMotor =
        std::chrono::duration<double>(Uhr::now() - test.start).count() * parameter.startGeschwindigkeit() / 60;
    if (wegMotor > einstellung::VORLAUF_MAX_WEG_MM) {
        char text[120];
        std::snprintf(text, sizeof text, "Abgebrochen: Vorkraft nach %.1f mm Motorweg nicht erreicht (Probe eingespannt?)",
                      einstellung::VORLAUF_MAX_WEG_MM);
        return text;
    }
    return "";
}

// Test beenden: Motor aus, Grund merken, weiter zu AUSWERTEN
static void testStoppen(const std::string& grund) {
    motor::stop();  // immer zuerst den Motor anhalten
    test.grund = grund;
    wechsle(Zustand::AUSWERTEN);
}

// Steigung der Regressionsgeraden y ueber x. 0 = zu wenig Punkte.
static double steigung(const std::vector<double>& x, const std::vector<double>& y) {
    const double n = static_cast<double>(x.size());
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (std::size_t i = 0; i < x.size(); ++i) { sx += x[i]; sy += y[i]; sxx += x[i] * x[i]; sxy += x[i] * y[i]; }
    const double nenner = n * sxx - sx * sx;
    return (n >= 2 && nenner > 1e-18) ? (n * sxy - sx * sy) / nenner : 0;
}

// AUSWERTEN: Kennwerte berechnen.
// E-Modul im Bereich 0.05 ... 0.25 % Dehnung. Die Dehnung aus der Kamera rauscht viel staerker als die Kraft.
// Eine Regression Spannung ueber Dehnung wird damit zu flach, und schon die Auswahl der Punkte nach der
// verrauschten Dehnung verfaelscht das Ergebnis. Darum:
//   1. Punkte nach der geglaetteten Dehnung (Mittel ueber 5 Punkte) auswaehlen
//   2. Spannung und Dehnung je ueber der Zeit (die nicht rauscht) als Gerade anpassen
//   3. E = (Spannung pro Sekunde) / (Dehnung pro Sekunde)
// Das setzt voraus, dass der Motor im Bereich gleichmaessig faehrt (ist so, auch mit E-Modul-Geschwindigkeit).
static void kennwerteBerechnen() {
    const auto& r = test.reihe;
    // Geglaettete Dehnung (%): Mittel ueber den Punkt und je 2 Nachbarn
    std::vector<double> glatt(r.size());
    for (std::size_t i = 0; i < r.size(); ++i) {
        const std::size_t von = i >= 2 ? i - 2 : 0, bis = std::min(r.size(), i + 3);
        for (std::size_t j = von; j < bis; ++j) glatt[i] += r[j].dehnung;
        glatt[i] /= static_cast<double>(bis - von);
    }

    // Zeitfenster: vom ersten Punkt, dessen geglaettete Dehnung E_MODUL_VON erreicht, bis zum letzten mit hoechstens
    // E_MODUL_BIS. Alle Punkte dazwischen zaehlen, auch wenn einer wegen des Rauschens ausserhalb liegt. Wuerde man
    // jeden Punkt einzeln nach der verrauschten Dehnung auswaehlen, fielen genau die Ausreisser weg: die Dehnung pro
    // Sekunde wird zu klein und E zu gross (mit 15 um Kamerarauschen: +34 % statt +10 %).
    std::size_t von = 0;
    while (von < r.size() && glatt[von] < einstellung::E_MODUL_VON_PROZENT) ++von;
    std::size_t bis = von;  // eins nach dem letzten Punkt im Fenster
    for (std::size_t i = von; i < r.size() && glatt[i] <= 2 * einstellung::E_MODUL_BIS_PROZENT; ++i)
        if (glatt[i] <= einstellung::E_MODUL_BIS_PROZENT) bis = i + 1;

    std::vector<double> zeit, spannung, dehnung;
    for (std::size_t i = von; i < bis; ++i) {
        zeit.push_back(r[i].zeit);
        spannung.push_back(r[i].spannung);
        dehnung.push_back(r[i].dehnung / 100);
    }
    const double spannungProS = steigung(zeit, spannung), dehnungProS = steigung(zeit, dehnung);
    test.eModul = (zeit.size() >= 5 && dehnungProS > 0) ? spannungProS / dehnungProS : 0;  // 0 = zu wenig Punkte

    // Dehnung bei Hoechstkraft (Rm = maxSpannung ist schon bekannt)
    for (const Messpunkt& p : test.reihe)
        if (p.kraft >= test.maxKraft) { test.dehnungBeiMaxKraft = p.dehnung; break; }

    // Bruch: letzter Punkt, der noch ueber der Bruchschwelle lag (der Punkt danach ist schon der Abfall)
    if (test.bruch) {
        for (auto p = test.reihe.rbegin(); p != test.reihe.rend(); ++p)
            if (p->kraft >= test.maxKraft * einstellung::BRUCH_KRAFT_ANTEIL) {
                test.bruchSpannung = p->spannung;
                test.bruchDehnung = p->dehnung;
                break;
            }
    }

    // Rp0.2: wo die Kurve die um 0.2 % verschobene E-Modul-Gerade schneidet (linear interpoliert).
    // Mit der geglaetteten Dehnung, sonst schneidet schon ein Ausreisser der Kamera die Gerade zu frueh.
    if (test.eModul > 0) {
        double vorher = 0;  // Abstand Kurve - Gerade beim vorherigen Punkt
        for (std::size_t i = 0; i < r.size(); ++i) {
            const double abstand = r[i].spannung - test.eModul * (glatt[i] - einstellung::RP_VERSATZ_PROZENT) / 100;
            if (i > 0 && glatt[i] > einstellung::RP_VERSATZ_PROZENT && vorher > 0 && abstand <= 0) {
                const double t = vorher / (vorher - abstand);
                test.rp02 = r[i - 1].spannung + t * (r[i].spannung - r[i - 1].spannung);
                break;
            }
            vorher = abstand;
        }
    }
}

// =============================================================================
// CSV-Protokoll. Aufbau (Trennzeichen ";", Dezimalpunkt, UTF-8 mit BOM, damit Excel die Umlaute erkennt):
//
//   Zugpruefung - Pruefprotokoll
//   (leer)
//   PROBE / EINSTELLUNGEN / ERGEBNIS   je ein Block "Name;Wert;Einheit"
//   (leer)
//   MESSDATEN;<Anzahl> Punkte
//   Zeit;Weg;Kraft;Dehnung;Spannung    Spaltennamen
//   s;mm;N;%;MPa                       Einheiten
//   0.000;0.0000;1.277;0.0000;0.0255   ein Messpunkt pro Zeile, beliebig viele
//
// Eine neue Angabe: einfach eine Zeile in den passenden Block. Eine neue Messgroesse: in MESS_SPALTEN.
// =============================================================================
namespace protokoll {

struct Zeile {
    std::string name, wert, einheit;
};

// Zahl mit fester Anzahl Nachkommastellen, immer mit Punkt
std::string zahl(double wert, int stellen) {
    char text[48];
    std::snprintf(text, sizeof text, "%.*f", stellen, wert);
    return text;
}
std::string grenze(double wert, int stellen) { return wert > 0 ? zahl(wert, stellen) : "keine"; }
std::string oderNichtBestimmbar(double wert, int stellen) { return wert > 0 ? zahl(wert, stellen) : "nicht bestimmbar"; }

// Spalten der Messdaten: Name, Einheit, wie der Wert aus dem Messpunkt kommt, Nachkommastellen
struct Spalte {
    const char* name;
    const char* einheit;
    double Messpunkt::*feld;
    int stellen;
};
constexpr Spalte MESS_SPALTEN[] = {
    {"Zeit", "s", &Messpunkt::zeit, 3},
    {"Weg", "mm", &Messpunkt::weg, 4},
    {"Kraft", "N", &Messpunkt::kraft, 3},
    {"Dehnung", "%", &Messpunkt::dehnung, 4},
    {"Spannung", "MPa", &Messpunkt::spannung, 4},
};

void block(std::ostream& aus, const char* titel, const std::vector<Zeile>& zeilen) {
    aus << titel << "\n";
    for (const auto& z : zeilen) aus << z.name << ';' << z.wert << (z.einheit.empty() ? "" : ";" + z.einheit) << '\n';
    aus << '\n';
}

// Ganze Datei (neu) schreiben. mitKennwerte = false bei Abbruch wegen Fehler (keine Auswertung).
void schreiben(bool mitKennwerte) {
    if (test.csv.is_open()) test.csv.close();
    std::ofstream aus(test.csvDatei, std::ios::trunc);
    if (!aus) return ereignisMelden("CSV kann nicht geschrieben werden: " + test.csvDatei);

    aus << "\xEF\xBB\xBF";   // UTF-8-BOM: Excel zeigt sonst "Ã¼" statt "ü"
    aus << "Zugprüfung – Prüfprotokoll\n\n";
    block(aus, "PROBE", {
        {"Prüfung", probe.name, ""},
        {"Datum", test.datum, ""},
        {"Material", probe.material, ""},
        {"Farbe", probe.farbe, ""},
        {"Probenlänge", zahl(probe.laenge, 2), "mm"},
        {"Breite", zahl(probe.breite, 2), "mm"},
        {"Dicke", zahl(probe.dicke, 2), "mm"},
        {"Querschnitt", zahl(probe.breite * probe.dicke, 3), "mm²"},
    });
    block(aus, "EINSTELLUNGEN", {
        {"Prüfgeschwindigkeit", zahl(parameter.geschwindigkeit, 2), "mm/min"},
        {"E-Modul-Geschwindigkeit", parameter.geschwindigkeitE > 0 ? zahl(parameter.geschwindigkeitE, 2) : "aus", "mm/min"},
        {"Vorkraft", zahl(parameter.vorkraft, 2), "N"},
        {"Messfrequenz", zahl(parameter.messfrequenz, 1), "Hz"},
        {"Grenze Dehnung", grenze(parameter.maxDehnung, 2), "%"},
        {"Grenze Weg", grenze(parameter.maxWeg, 2), "mm"},
        {"Grenze Kraft", grenze(parameter.maxKraft, 1), "N"},
        {"E-Modul-Bereich", zahl(einstellung::E_MODUL_VON_PROZENT, 2) + " - " + zahl(einstellung::E_MODUL_BIS_PROZENT, 2), "%"},
        {"Weg pro Motorschritt", zahl(pins::WEG_PRO_SCHRITT_MM, 6), "mm"},
    });
    std::vector<Zeile> ergebnis = {
        {"Ende", test.grund, ""},
        {"Messlänge L0", zahl(test.messlaenge, 3), "mm"},
        {"Höchstkraft Fmax", zahl(test.maxKraft, 2), "N"},
        {"Zugfestigkeit Rm", zahl(test.maxSpannung, 3), "MPa"},
        {"Dehnung bei Fmax", zahl(test.dehnungBeiMaxKraft, 3), "%"},
        {"Grösste Dehnung", zahl(test.maxDehnung, 3), "%"},
    };
    if (mitKennwerte) {
        ergebnis.push_back({"Bruch", test.bruch ? "ja" : "nein", ""});
        if (test.bruch) {
            ergebnis.push_back({"Bruchspannung", zahl(test.bruchSpannung, 3), "MPa"});
            ergebnis.push_back({"Bruchdehnung", zahl(test.bruchDehnung, 3), "%"});
        }
        ergebnis.push_back({"E-Modul", oderNichtBestimmbar(test.eModul, 0), "MPa"});
        ergebnis.push_back({"Dehngrenze Rp0.2", oderNichtBestimmbar(test.rp02, 3), "MPa"});
    }
    block(aus, "ERGEBNIS", ergebnis);

    aus << "MESSDATEN;" << test.reihe.size() << " Punkte;Dehnung ab Vorkraft, Kraft ab Testbeginn genullt\n";
    for (const auto& sp : MESS_SPALTEN) aus << sp.name << (&sp == std::end(MESS_SPALTEN) - 1 ? "\n" : ";");
    for (const auto& sp : MESS_SPALTEN) aus << sp.einheit << (&sp == std::end(MESS_SPALTEN) - 1 ? "\n" : ";");
    for (const auto& p : test.reihe)
        for (const auto& sp : MESS_SPALTEN) aus << zahl(p.*sp.feld, sp.stellen) << (&sp == std::end(MESS_SPALTEN) - 1 ? "\n" : ";");
    ereignisMelden("CSV gespeichert: " + test.csvDatei);
}

}  // namespace protokoll

// AUSWERTEN: ganze CSV mit Ergebnis schreiben
static void datenExportieren() {
    if (test.csvDatei.empty()) return;
    protokoll::schreiben(true);
}

// Gibt es einen Fehler? Gibt die Ursache zurueck, "" = alles gut.
static std::string fehlerPruefen() {
    if (bedienung::notAus()) return "Not-Aus gedrueckt";
    if (std::fabs(werte.kraftRoh) > einstellung::UEBERLAST_N) return "Kraft zu gross (Ueberlast)";
    if (Uhr::now() - werte.kraftZeit > std::chrono::milliseconds(einstellung::WAEGEZELLE_AUSFALL_MS))
        return "Waegezelle antwortet nicht";
    if (motor::fehler()) return "Motortreiber meldet FAULT";
    return "";
}

// Fehler: Motor sofort aus, CSV schliessen, in den Zustand FEHLER
static void fehlerAusloesen(const std::string& ursache) {
    motor::stop();  // immer zuerst den Motor anhalten
    if (test.csv.is_open()) {   // Test lief: Messpunkte bis hier speichern, ohne Auswertung
        test.grund = "Abgebrochen wegen Fehler: " + ursache;
        protokoll::schreiben(false);
    }
    std::printf("   FEHLER: %s\n", ursache.c_str());
    meldungSenden("ergebnis", "Fehler: " + ursache);
    wechsle(Zustand::FEHLER);
}

// Taster Up / Down: Klemme von Hand fahren, solange der Taster gedrueckt ist. Nicht waehrend eines Tests und
// nicht im Fehler. Am Endschalter haelt der Motor von selbst an (motor.cpp).
// Von Hand soll keine Kraft aufgebaut werden: Misst die Waegezelle mehr als HANDFAHRT_MAX_KRAFT_N, haelt der Motor an.
// Up zieht (Kraft wird groesser), Down entlastet bzw. drueckt (Kraft wird kleiner): gesperrt ist nur die Richtung,
// die die Kraft noch groesser machen wuerde. Gemessen wird ab dem Tarieren beim Programmstart (kraftRoh).
static void handfahrtBedienen() {
    static char faehrt = 0;        // Richtung, in die gerade von Hand gefahren wird, 0 = nicht
    static bool gesperrt = false;  // Kraftgrenze hat die Fahrt angehalten (nur einmal melden)
    const bool erlaubt = zustand == Zustand::BEREIT || zustand == Zustand::EINSPANNEN || zustand == Zustand::KAMERA ||
                         zustand == Zustand::ENDE;
    char wunsch = erlaubt ? bedienung::handfahrt() : 0;
    const bool zuVielKraft = (wunsch == 'r' && werte.kraftRoh >= einstellung::HANDFAHRT_MAX_KRAFT_N) ||
                             (wunsch == 'l' && werte.kraftRoh <= -einstellung::HANDFAHRT_MAX_KRAFT_N);
    if (zuVielKraft && !gesperrt) {
        char text[100];
        std::snprintf(text, sizeof text, "Handfahrt angehalten: Kraft %.1f N (Grenze %.0f N)", werte.kraftRoh,
                      einstellung::HANDFAHRT_MAX_KRAFT_N);
        hinweisMelden(text);
    }
    gesperrt = zuVielKraft;
    if (zuVielKraft) wunsch = 0;
    if (wunsch == faehrt) return;
    if (faehrt) motor::stop();
    if (wunsch) {
        motor::start(wunsch, Pruefparameter::schrittPeriodeUs(einstellung::HANDFAHRT_MM_MIN));
        std::printf("   Handfahrt %s\n", wunsch == 'r' ? "Up" : "Down");
    }
    faehrt = wunsch;
}

// LEDs passend zum Zustand schalten
static void ledsSetzen() {
    const bool rot = zustand == Zustand::FEHLER || bedienung::notAus();
    const bool gelb = zustand == Zustand::NULLEN || zustand == Zustand::PRUEFUNG || zustand == Zustand::AUSWERTEN;
    // Blau = Kamera sieht die Probe. In KAMERA genau dann, wenn der Taster Start den Test starten wuerde (gleiche
    // Bedingungen wie startPruefen). Im Test, solange der Linienabstand frisch ist: geht Blau aus, fehlt der Weg.
    bool blau = false;
    if (zustand == Zustand::KAMERA)
        blau = eingabe.bestaetigt && eingabe.marker && eingabe.linien && werte.optikAktuell() && bedienung::freigabe();
    else if (zustand == Zustand::NULLEN || zustand == Zustand::PRUEFUNG)
        blau = werte.optikAktuell();
    bedienung::leds(!rot && !gelb && bedienung::freigabe(), gelb, rot, blau);
}

// =============================================================================
// Hauptprogramm
// =============================================================================
int main() {
    // Ctrl+C beendet die Schleife sauber, ebenso kill und ein Abbruch der SSH-Verbindung (SIGHUP).
    // Sonst wuerde das Programm sofort beendet: Test nicht ausgewertet, Motortreiber bliebe eingeschaltet.
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    std::signal(SIGHUP, onSignal);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);  // Ausgaben sofort zeigen

    try {
        // Waegezelle einschalten und auf 0 setzen (ohne Last!)
        Waegezelle waage;
        if (!waage.tarieren()) std::puts("WARNUNG: HX711 antwortet nicht – Verkabelung pruefen.");
        werte.kraftZeit = Uhr::now();
        bedienung::einrichten();
        if (!befehlsserver::starten(einstellung::BEFEHL_PORT))
            std::printf("WARNUNG: Port %u belegt – keine Befehle vom Handy, nur Terminal.\n", einstellung::BEFEHL_PORT);
        std::printf("Bereit. Zustand %s – Befehle eintippen + Enter, Ctrl+C = Ende\n", zustandName(zustand));

        while (laufen) {
            // --- 1. Kraft und Ausdehnung neu lesen (in jedem Zustand) ---
            werteAktualisieren(waage);
            datenstreamSenden();
            ledsSetzen();
            handfahrtBedienen();

            // --- 2. Befehl holen. Erstes Wort = Befehl, der Rest = Werte (z. B. "set probe 50 10 2") ---
            std::istringstream in(befehlHolen());
            std::string befehl;
            in >> befehl;

            // Taster Start am Pruefstand = Befehl "start". Kommt im selben Durchlauf ein anderer Befehl
            // (z. B. "optik" von der Kamera), wartet der Druck bis zum naechsten Durchlauf.
            static bool startWartet = false;
            if (bedienung::startGedrueckt()) startWartet = true;
            if (startWartet && befehl.empty()) {
                startWartet = false;
                std::puts("   Taster Start");
                befehl = "start";
            }

            // --- 3. Befehle, die in jedem Zustand gehen ---
            if (befehl == "set") {
                if (zustand == Zustand::NULLEN || zustand == Zustand::PRUEFUNG)  // Test laeuft schon
                    ereignisMelden("Waehrend der Pruefung nicht moeglich");
                else setBefehl(in);
            }
            if (befehl == "stopp") motor::stop();
            if (befehl == "optik") {  // Linienabstand von der Kamera (mm), kommt bei jedem Kamerabild
                double mm = 0;
                if (in >> mm) { werte.optik = mm; werte.optikZeit = Uhr::now(); werte.optikDa = true; }
            }

            // --- 4. Fehler? Dann sofort in den Zustand FEHLER ---
            const std::string ursache = befehl == "nothalt" ? "Not-Halt" : fehlerPruefen();
            if (!ursache.empty() && zustand != Zustand::FEHLER) fehlerAusloesen(ursache);

            // --- 5. Je nach Zustand das Richtige tun ---
            switch (zustand) {
                case Zustand::BEREIT:  // warten, bis alle Daten der Probe eingegeben sind
                    if (befehl == "weiter" && eingabePruefen()) wechsle(Zustand::EINSPANNEN);
                    break;

                case Zustand::EINSPANNEN: {  // Klemmen fahren, Probe einspannen
                    const bool amZiel = klemmenPositionieren();
                    if (befehl == "zurueck") wechsle(Zustand::BEREIT);
                    else if (befehl == "eingespannt" && !amZiel) hinweisMelden("Klemmen fahren noch");
                    else if (befehl == "eingespannt" && !eingabe.ungueltig.empty()) hinweisMelden(eingabe.ungueltigText);
                    else if (befehl == "eingespannt") {
                        eingabe.bestaetigt = eingabe.marker = eingabe.linien = false;  // in KAMERA neu bestaetigen
                        wechsle(Zustand::KAMERA);
                    }
                    break;
                }

                case Zustand::KAMERA:  // Probe mit der Kamera ausrichten
                    if (befehl == "zurueck") wechsle(Zustand::EINSPANNEN);
                    else if (befehl == "bestaetigen") eingabe.bestaetigt = true;
                    else if (befehl == "marker") { int an = 0; in >> an; eingabe.marker = an != 0; }
                    else if (befehl == "linien") { int an = 0; in >> an; eingabe.linien = an != 0; }
                    else if (befehl == "start" && startPruefen()) wechsle(Zustand::NULLEN);
                    break;

                case Zustand::NULLEN:  // nur einmal: Kraft auf 0 setzen, Test starten, Motor an
                    sensorenNullen();
                    testStarten();
                    motor::start(einstellung::ZUG_RICHTUNG, Pruefparameter::schrittPeriodeUs(parameter.startGeschwindigkeit()));
                    wechsle(Zustand::PRUEFUNG);
                    break;

                case Zustand::PRUEFUNG:  // Motor zieht, regelmaessig messen
                    kameraUeberwachen();
                    if (befehl == "stopp") testStoppen("Abgebrochen");
                    else if (!bedienung::freigabe()) testStoppen("Abgebrochen: Schluesselschalter aus");
                    else if (!motor::laeuft()) {  // Motor hat selbst angehalten: Treiberfehler oder Endschalter
                        if (motor::fehler()) fehlerAusloesen("Motortreiber meldet FAULT");
                        else testStoppen("Endschalter erreicht");
                    }
                    else if (kameraZuLangeWeg()) testStoppen("Abgebrochen: Kamera liefert keinen Linienabstand");
                    else if (!test.vorkraftErreicht) {  // noch keine Messpunkte
                        const std::string grund = vorlaufGrenzePruefen();
                        if (werte.kraft() < -einstellung::KRAFT_NEGATIV_N)
                            fehlerAusloesen("Kraft negativ im Vorlauf – Waegezelle verpolt?");
                        else if (!grund.empty()) testStoppen(grund);
                        else vorlauf();
                    }
                    else if (messtaktFaellig()) {
                        if (!werte.optikAktuell()) {
                            // Kamerawert zu alt: der Weg ist gerade unbekannt. Keinen Punkt speichern (sonst stuende
                            // in der CSV ein senkrechter Strich: Weg fest, Kraft steigt), aber Kraftgrenze und Bruch
                            // pruefen. Nach KAMERA_AUSFALL_ABBRUCH_MS bricht kameraZuLangeWeg() den Test ab.
                            const std::string grund = kraftGrenzePruefen(werte.kraft());
                            if (!grund.empty()) testStoppen(grund);
                        } else {
                            const Messpunkt p = messdatenSpeichern();
                            geschwindigkeitUmschalten(p);
                            statusSenden(p.kraft, p.weg);  // jeder Messpunkt ins Diagramm auf dem Handy
                            const std::string grund = grenzePruefen(p);
                            if (!grund.empty()) testStoppen(grund);
                        }
                    }
                    break;

                case Zustand::AUSWERTEN:  // nur einmal: Ergebnis berechnen und speichern
                    kennwerteBerechnen();
                    datenExportieren();
                    wechsle(Zustand::ENDE);
                    ergebnisMelden();
                    break;

                case Zustand::ENDE:    // Ergebnis wird angezeigt
                case Zustand::FEHLER:  // Motor steht, Fehler wird angezeigt
                    if (befehl == "quittieren" && bedienung::notAus()) {
                        hinweisMelden("Not-Aus ist noch gedrueckt");
                    } else if (befehl == "quittieren") {
                        eingabe = Eingabe{};  // fuer den naechsten Test alles neu eingeben
                        // Auch die Einstellungen: was das Handy nicht schickt (Messfrequenz, max. Kraft, max. Weg),
                        // bliebe sonst still von einem frueheren Test (oder aus dem Terminal) stehen
                        parameter = Pruefparameter{};
                        wechsle(Zustand::BEREIT);
                    }
                    break;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(1));  // kurz Pause, damit der Pi nicht voll laeuft
        }

        // --- Ctrl+C: Motor aus, laufenden Test noch speichern ---
        std::puts("\nBeende ...");
        motor::stop();
        if (zustand == Zustand::NULLEN || zustand == Zustand::PRUEFUNG) {
            test.grund = "Abgebrochen";
            kennwerteBerechnen();
            datenExportieren();
            wechsle(Zustand::ENDE);
            ergebnisMelden();
        }
        bedienung::leds(false, false, false, false);
    } catch (const std::exception& e) {
        // z. B. /dev/gpiomem fehlt
        std::fprintf(stderr, "Fehler: %s\n", e.what());
        return 1;
    }
    return 0;
}
