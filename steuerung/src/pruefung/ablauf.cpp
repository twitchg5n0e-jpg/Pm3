// Ablauf in den einzelnen Zustaenden (Beschreibung in ablauf.hpp)
#include "pruefung/ablauf.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <sstream>
#include <vector>
#include <algorithm>

#include "ausgabe/meldungen.hpp"
#include "daten.hpp"
#include "hardware/bedienung/bedienung.hpp"
#include "hardware/gpio/gpio.hpp"
#include "hardware/motor/motor.hpp"
#include "hardware/pins.hpp"
#include "hardware/sensoren/endschalter.hpp"
#include "messung/auswertung.hpp"
#include "messung/csv.hpp"
#include "messung/filter.hpp"

namespace {

// Motorrichtung, in die ein Taster faehrt (einstellung::HANDFAHRT_UMGEKEHRT). taste: 'r' = Up, 'l' = Down, 0 = keiner
char tasteZuRichtung(char taste) {
    if (!taste || !einstellung::HANDFAHRT_UMGEKEHRT) return taste;
    return taste == 'r' ? 'l' : 'r';
}

// Name des Tasters, der den Motor in diese Richtung faehrt ('r' / 'l')
const char* tasterFuer(char richtung) { return tasteZuRichtung(richtung) == 'r' ? "Up" : "Down"; }

// Zeit pro Motorschritt (us) fuer eine Geschwindigkeit in mm/min
double schrittPeriodeUs(double mmProMin) { return 60e6 * pins::WEG_PRO_SCHRITT_MM / mmProMin; }

// Ist es Zeit fuer die naechste Messung? (z. B. alle 50 ms bei 20 Hz)
bool messtaktFaellig() {
    const auto jetzt = Uhr::now();
    if (jetzt < test.naechsteMessung) return false;
    const auto abstand = std::chrono::duration_cast<Uhr::duration>(
        std::chrono::duration<double>(1.0 / parameter.messfrequenz));
    test.naechsteMessung += abstand;
    // War das Programm kurz zu langsam: verpasste Messungen nicht alle nachholen
    if (test.naechsteMessung < jetzt) test.naechsteMessung = jetzt + abstand;
    return true;
}

// Melden, wenn die Kamera keinen Linienabstand mehr liefert und wenn er wieder da ist.
// Nur beim Wechsel melden, nicht in jedem Durchlauf. Der Test laeuft dabei weiter.
void kameraUeberwachen() {
    static bool fehlt = false;  // static: bleibt von einem Aufruf zum naechsten erhalten
    const bool fehltJetzt = !werte.optikAktuell();
    if (fehltJetzt == fehlt) return;
    fehlt = fehltJetzt;
    const std::string text = !fehlt ? ""
                             : werte.wegVomMotor() ? "Kamera: kein Linienabstand – Weg wird aus dem Motor geschaetzt"
                                                   : "Kamera: kein Linienabstand – letzter Weg wird gehalten";
    std::printf("   %s\n", fehlt ? text.c_str() : "Kamera: Linienabstand wieder da");
    meldungen::senden("hinweis", text);  // "" = Hinweis auf dem Handy wieder loeschen
}

// Liefert die Kamera zu lange keinen Linienabstand, ist der Weg unbekannt:
// dann laeuft der Test nicht blind weiter (max. Weg und Dehnung koennten nicht mehr geprueft werden).
bool kameraZuLangeWeg() {
    if (!einstellung::LINIEN_NOETIG) return false;
    return !werte.optikDa ||
           Uhr::now() - werte.optikZeit > std::chrono::milliseconds(einstellung::KAMERA_AUSFALL_ABBRUCH_MS);
}

// Vorlauf: Hier laufen die Grenzen der Messung noch nicht (es gibt noch keine Dehnung). Ohne diese Pruefung
// fuehre der Motor bis zum Endschalter, wenn die Vorkraft nie kommt (z. B. Waegezelle verpolt: die Probe reisst,
// aber es wird kein einziger Punkt gespeichert). Gibt den Grund zum Abbrechen zurueck, "" = weiter.
std::string vorlaufGrenzePruefen() {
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

// Vorlauf: Bis die Vorkraft erreicht ist, wird die Dehnung laufend neu genullt
// (das Spiel in den Klemmen ist keine Dehnung der Probe). Ist sie erreicht, beginnt die Messung.
void vorlauf() {
    werte.optikNull = werte.optik;
    werte.motorNull = werte.motorBeiOptik;
    if (werte.kleinereKraft() < parameter.vorkraft) return;
    test.vorkraftErreicht = true;
    test.messlaenge = auswertung::messlaengeJetzt();
    // Fahrweg ab hier zaehlen, wie die Dehnung: Das Spiel in den Klemmen bis zur Vorkraft ist kein Weg der Probe
    // (sonst hoert der Test um diesen Weg zu frueh auf)
    test.motorStart = werte.motorWeg;
    csv::kopfSchreiben();
    test.start = test.naechsteMessung = Uhr::now();  // Zeit 0 = Vorkraft erreicht
    char text[80];
    std::snprintf(text, sizeof text, "Vorkraft %.2f N erreicht, Messlaenge L0 = %.3f mm", parameter.vorkraft,
                  test.messlaenge);
    meldungen::ereignis(text);
}

// Nach dem E-Modul-Bereich von der langsamen E-Modul-Geschwindigkeit auf die Pruefgeschwindigkeit
void geschwindigkeitUmschalten(const Messpunkt& p) {
    if (test.schnell || parameter.geschwindigkeitE <= 0) return;
    // Weg des Motors seit der Vorkraft (faehrt bis hier konstant mit der E-Modul-Geschwindigkeit)
    const double wegMotor = p.zeit * parameter.geschwindigkeitE / 60;
    const bool kameraZuWenig =
        wegMotor >= einstellung::E_MODUL_WEG_FAKTOR * einstellung::E_MODUL_BIS_PROZENT / 100 * probe.laenge;
    if (p.dehnung < einstellung::E_MODUL_BIS_PROZENT && !kameraZuWenig) return;
    test.schnell = true;
    if (p.dehnung < einstellung::E_MODUL_BIS_PROZENT)
        meldungen::hinweis("Kamera sieht kaum Dehnung: E-Modul unsicher, weiter mit Pruefgeschwindigkeit");
    if (parameter.geschwindigkeitE == parameter.geschwindigkeit) return;
    motor::start(einstellung::ZUG_RICHTUNG, schrittPeriodeUs(parameter.geschwindigkeit));
    char text[80];
    std::snprintf(text, sizeof text, "E-Modul-Bereich fertig: weiter mit %.1f mm/min", parameter.geschwindigkeit);
    meldungen::ereignis(text);
}

// Nach der Vorkraft: Soll der Test wegen der Kraft aufhoeren (Grenze oder Bruch)? Laeuft bei jedem Wert der
// Waegezelle, nicht nur bei den Messpunkten: Sonst kaemen Kraftgrenze und Bruch bei kleiner Messfrequenz zu spaet.
// Gibt den Grund zurueck, "" = weitermachen.
std::string kraftPruefen() {
    auswertung::hoechstkraftNachfuehren();
    // Die Kraftgrenze gilt schon beim ersten Wert darueber: lieber einmal zu frueh aufhoeren als zu spaet (bei
    // einer steifen Probe steigt die Kraft zwischen zwei Werten um viele N).
    if (parameter.maxKraft > 0 && werte.kraft() >= parameter.maxKraft) return "Max. Kraft erreicht";
    if (auswertung::bruchErkannt()) return "Bruch erkannt";
    return "";
}

// Soll der Test wegen der Dehnung oder des Wegs aufhoeren? Gibt den Grund zurueck, "" = weitermachen.
std::string grenzePruefen(const Messpunkt& p) {
    // Erst nach MAX_DEHNUNG_PUNKTE Punkten hintereinander ueber der Grenze: ein einzelner Ausreisser der Kamera soll den
    // Test nicht zu frueh beenden
    if (parameter.maxDehnung > 0 && p.dehnung >= parameter.maxDehnung) {
        if (++test.ueberMaxDehnung >= einstellung::MAX_DEHNUNG_PUNKTE) return "Max. Dehnung erreicht";
    } else {
        test.ueberMaxDehnung = 0;
    }
    if (parameter.maxWeg > 0 && p.weg >= parameter.maxWeg) return "Max. Weg erreicht";
    return "";
}

// Messung nach der Vorkraft: Kraft pruefen, im Messtakt einen Punkt speichern. Gibt den Grund zum Aufhoeren
// zurueck, "" = weitermachen.
std::string messen() {
    // Kraftgrenze und Bruch bei jedem Kraftwert, auch wenn gerade kein Messpunkt dran ist
    std::string grund = kraftPruefen();
    // Ist der Kamerawert zu alt, kommt der Weg aus dem Motor (werte.weg()). Geht auch das nicht, ist der Weg
    // unbekannt: dann keinen Punkt speichern (sonst stuende in der CSV ein senkrechter Strich: Weg fest, Kraft
    // steigt). Nach KAMERA_AUSFALL_ABBRUCH_MS bricht kameraZuLangeWeg() den Test ab.
    // Genauso ohne frischen Kraftwert (HX711 startet nach einer Stoerung neu, bis 0.5 s ohne Wert): sonst stuende der
    // alte Wert mehrmals in der CSV.
    if (grund.empty() && messtaktFaellig() && werte.kraftAktuell() && (werte.optikAktuell() || werte.wegVomMotor())) {
        const Messpunkt p = auswertung::messpunktAufnehmen();
        csv::punktSchreiben(p);
        geschwindigkeitUmschalten(p);
        meldungen::status(p.kraft, p.weg);  // jeder Messpunkt ins Diagramm auf dem Handy
        grund = grenzePruefen(p);
    }
    return grund;
}

std::optional<ablauf::Ende> stopp(const std::string& grund) { return ablauf::Ende{false, grund}; }
std::optional<ablauf::Ende> fehler(const std::string& grund) { return ablauf::Ende{true, grund}; }

}  // namespace

namespace ablauf {

static int taraVersuch = 1;   // wievielter Versuch zu nullen (taraWert)

// Nullen nach "oben": jeden neuen Kraftwert zaehlen, nach TARA_WERTE Werten den Mittelwert als Null nehmen
// (Mittel ohne Ausreisser). Schwanken die Werte zu stark, hat sich die Probe noch bewegt (pendelt, wurde
// beruehrt): dann nicht nullen, sonst steckt der Fehler in jedem Messwert.
static void taraWert() {
    if (eingabe.taraRest <= 0) return;
    eingabe.taraWerte.push_back(werte.kraftRoh);
    if (--eingabe.taraRest > 0) return;
    std::vector<double> sortiert = eingabe.taraWerte;
    std::sort(sortiert.begin(), sortiert.end());
    const std::size_t viertel = sortiert.size() / 4;   // Ausreisser oben und unten nicht mitzaehlen
    const double streuung = sortiert[sortiert.size() - 1 - viertel] - sortiert[viertel];
    // Schwankt die Kraft, von selbst nochmals nullen (hoechstens TARA_VERSUCHE Mal, dann mit dem Mittel ohne
    // Ausreisser weiter: ein zweiter Knopf zum Nullen ist so nicht noetig)
    if (streuung > einstellung::TARA_MAX_STREUUNG_N && taraVersuch < einstellung::TARA_VERSUCHE) {
        ++taraVersuch;
        char text[140];
        std::snprintf(text, sizeof text, "Kraft schwankt um %.2f N: Probe ruhig haengen lassen, es wird nochmals genullt",
                      streuung);
        meldungen::ereignis(text);
        eingabe.taraWerte.clear();
        eingabe.taraRest = einstellung::TARA_WERTE;
        return;
    }
    const double gewicht = robusterMittelwert(eingabe.taraWerte);
    werte.kraftNull = gewicht;
    eingabe.obenGenullt = true;
    char text[140];
    std::snprintf(text, sizeof text, "Kraft genullt (Gewicht der Probe %.2f N abgezogen). Jetzt mit Up / Down "
                  "an die Probe fahren und unten einspannen", gewicht);
    meldungen::ereignis(text);
    meldungen::hinweis("");
}

void werteLesen(Waegezelle& waage) {
    // Weg der Traverse aus den Motorschritten, in Zugrichtung positiv
    const double richtung = einstellung::ZUG_RICHTUNG == 'r' ? 1 : -1;
    werte.motorWeg = richtung * motor::position() * pins::WEG_PRO_SCHRITT_MM;

    if (!waage.bereit()) return;
    if (const auto kraft = waage.kraftLesen()) {
        werte.kraftVorher = werte.kraftRoh;
        werte.kraftRoh = *kraft;
        werte.kraftEinzeln = waage.kraftEinzeln();
        werte.uebersteuert = waage.uebersteuert();
        werte.kraftZeit = Uhr::now();
        taraWert();
    }
}

std::optional<std::string> fehlerPruefen(const Befehl& befehl) {
    if (befehl.ist("nothalt")) return "Not-Halt";
    if (bedienung::notAus()) return "Not-Aus gedrueckt";
    // uebersteuert: Der ADC ist am Anschlag, die wahre Kraft kann viel groesser sein. Mit dem Faktor in pins.hpp liegt
    // der Anschlag unter UEBERLAST_N: ohne diese Pruefung kaeme die Ueberlast nie.
    if (werte.uebersteuert || std::fabs(werte.kraftRoh) > einstellung::UEBERLAST_N) return "Kraft zu gross (Ueberlast)";
    if (Uhr::now() - werte.kraftZeit > std::chrono::milliseconds(einstellung::WAEGEZELLE_AUSFALL_MS))
        return "Waegezelle antwortet nicht";
    if (motor::fehler()) return "Motortreiber meldet FAULT";
    return std::nullopt;
}

// Up + Down gehalten (Herunterfahren): alle LEDs blinken als Rueckmeldung
static bool herunterfahrenAnzeige = false;

void ledsSetzen() {
    if (herunterfahrenAnzeige) {
        const bool an = std::chrono::duration_cast<std::chrono::milliseconds>(Uhr::now().time_since_epoch()).count() /
                            250 % 2 == 0;
        bedienung::leds(an, an, an, an);
        return;
    }
    const bool rot = zustand == Zustand::FEHLER || bedienung::notAus();
    const bool gelb = zustand == Zustand::NULLEN || zustand == Zustand::PRUEFUNG || zustand == Zustand::AUSWERTEN;
    // Blau = Kamera sieht die Probe. In KAMERA genau dann, wenn Start den Test starten wuerde (gleiche Bedingungen
    // wie startErlaubt). Im Test, solange der Linienabstand frisch ist: geht Blau aus, fehlt der Weg.
    bool blau = false;
    if (zustand == Zustand::KAMERA)
        blau = eingabe.bestaetigt && eingabe.marker && eingabe.linien && werte.optikAktuell() && bedienung::freigabe();
    else if (zustand == Zustand::NULLEN || zustand == Zustand::PRUEFUNG)
        blau = werte.optikAktuell();
    bedienung::leds(!rot && !gelb && bedienung::freigabe(), gelb, rot, blau);
}

void herunterfahrenPruefen() {
    static bool gehalten = false, ausgeloest = false;
    static bool loslassen = false;  // nach einem Fehlschlag: erst wieder, wenn Up + Down losgelassen wurden
    static Uhr::time_point seit;
    // Nur vor dem Test (BEREIT) oder danach (ENDE, FEHLER). Nicht beim Einspannen, in der Kamera-Ansicht und im Test
    const bool erlaubt = zustand == Zustand::BEREIT || zustand == Zustand::ENDE || zustand == Zustand::FEHLER;
    if (ausgeloest) return;
    if (loslassen) {
        if (!bedienung::upUndDown()) loslassen = false;
        return;
    }
    if (!erlaubt || !bedienung::upUndDown()) {
        if (gehalten) meldungen::ereignis("Herunterfahren abgebrochen (Up + Down losgelassen)");
        gehalten = herunterfahrenAnzeige = false;
        return;
    }
    if (!gehalten) {
        gehalten = herunterfahrenAnzeige = true;
        seit = Uhr::now();
        char text[80];
        std::snprintf(text, sizeof text, "Up + Down gehalten: nach %.0f s faehrt der Pi herunter",
                      einstellung::HERUNTERFAHREN_HALTEN_MS / 1000.0);
        meldungen::ereignis(text);
        return;
    }
    if (Uhr::now() - seit < std::chrono::milliseconds(einstellung::HERUNTERFAHREN_HALTEN_MS)) return;
    ausgeloest = true;
    motor::stop();
    meldungen::ereignis("Pi wird heruntergefahren. Strom erst abschalten, wenn die gruene LED am Pi aus ist");
    if (!gpio::piHerunterfahren()) {
        meldungen::hinweis("Herunterfahren nicht erlaubt: sudo verlangt ein Passwort (siehe PLATZHALTER.md)");
        ausgeloest = gehalten = herunterfahrenAnzeige = false;
        loslassen = true;
    }
}

void endschalterMelden() {
    // Nur beim Betaetigen melden (Flanke frei -> gedrueckt), nicht solange er gedrueckt bleibt
    static bool obenVorher = false, untenVorher = false;
    // oben = GPIO 20 = links (Zugrichtung), unten = GPIO 21 = rechts (siehe pins.hpp)
    const bool oben = endschalter::links(), unten = endschalter::rechts();
    char text[80];
    if (oben && !obenVorher) {
        std::snprintf(text, sizeof text, "Endschalter oben betaetigt (GPIO %u)", pins::PIN_ENDSCHALTER_LINKS);
        meldungen::ereignis(text);
    }
    if (unten && !untenVorher) {
        std::snprintf(text, sizeof text, "Endschalter unten betaetigt (GPIO %u)", pins::PIN_ENDSCHALTER_RECHTS);
        meldungen::ereignis(text);
    }
    obenVorher = oben;
    untenVorher = unten;
}

// Von Hand soll keine Kraft aufgebaut werden: Steigt |Kraft| beim Fahren ueber HANDFAHRT_MAX_KRAFT_N, haelt der Motor an
// und nur diese Richtung bleibt gesperrt (sie wuerde die Kraft noch groesser machen); die andere entlastet.
// Am Endschalter haelt der Motor von selbst an (motor.cpp).
void handfahrt() {
    static char faehrt = 0;        // Richtung, in die gerade von Hand gefahren wird, 0 = nicht
    // Immer, ausser waehrend des Tests (Wunsch 12.12.2026). Waehrend des Nullens (ca. 1 s) auch nicht: die Probe soll
    // dabei ruhig haengen, sonst stimmt der Nullpunkt nicht.
    const bool imTest = zustand == Zustand::NULLEN || zustand == Zustand::PRUEFUNG || zustand == Zustand::AUSWERTEN;
    const bool erlaubt = !imTest && eingabe.taraRest <= 0;
    // Nach einem Endschalter: Motor faehrt selbst zurueck, die Taster sind ENDSCHALTER_TASTER_SPERRE_MS gesperrt.
    // motor::stop() hier nicht aufrufen, sonst wuerde die Rueckfahrt abgebrochen.
    // Wer waehrend der Sperre einen Taster haelt, muss ihn danach einmal loslassen: sonst fuehre er alle 2 s erneut
    // gegen den Endschalter.
    static bool loslassen = false;
    const char taste = erlaubt ? bedienung::handfahrt() : 0;
    if (motor::rueckzug() || motor::msSeitEndschalter() < einstellung::ENDSCHALTER_TASTER_SPERRE_MS) {
        if (taste && !loslassen) meldungen::hinweis("Endschalter: Taster 2 s gesperrt, der Motor faehrt zurueck");
        if (taste) loslassen = true;
        faehrt = 0;
        return;
    }
    if (loslassen) {
        if (taste) return;
        loslassen = false;
    }
    char wunsch = tasteZuRichtung(taste);  // Motorrichtung
    // Kraftgrenze: gesperrt wird nur die Richtung, in der die Kraft ueber die Grenze gestiegen ist (sie wuerde dort
    // noch groesser). In die andere Richtung darf man wegfahren und entlasten. Das Vorzeichen der Waegezelle spielt
    // dabei keine Rolle. Die Sperre faellt weg, wenn |Kraft| unter 80 % der Grenze sinkt.
    // Gefilterte Kraft: ein einzelner Ausreisser sperrt nichts.
    // War die Kraft beim Losfahren schon ueber der Grenze, wird nur gesperrt, wenn sie waehrend der Fahrt weiter
    // zunimmt (um 0.5 N): sonst waere auch die entlastende Richtung gesperrt.
    static char gesperrteRichtung = 0;
    static double betragBeimStart = 0;
    const double betrag = std::fabs(werte.kraft());
    const double grenze = einstellung::HANDFAHRT_MAX_KRAFT_N;
    if (grenze <= 0 || betrag < 0.8 * grenze) gesperrteRichtung = 0;  // grenze 0 = Begrenzung aus
    const bool waechst = betragBeimStart < grenze || betrag > betragBeimStart + 0.5;
    if (grenze > 0 && betrag >= grenze && faehrt && gesperrteRichtung != faehrt && waechst) {
        gesperrteRichtung = faehrt;  // in dieser Richtung ist die Kraft gerade ueber die Grenze gestiegen
        char text[120];
        std::snprintf(text, sizeof text, "Handfahrt angehalten: Kraft %.1f N (Grenze %.0f N), nur noch %s faehrt",
                      werte.kraft(), einstellung::HANDFAHRT_MAX_KRAFT_N, tasterFuer(faehrt == 'r' ? 'l' : 'r'));
        meldungen::hinweis(text);
    }
    if (wunsch && wunsch == gesperrteRichtung) wunsch = 0;
    if (wunsch == faehrt) return;
    if (faehrt) motor::stop();
    if (wunsch) {
        betragBeimStart = betrag;
        motor::start(wunsch, schrittPeriodeUs(einstellung::HANDFAHRT_MM_MIN));
        std::printf("   Handfahrt %s\n", taste == 'r' ? "Up" : "Down");
    }
    faehrt = wunsch;
}

void einspannenBeginnen() {
    eingabe.obenGenullt = false;
    eingabe.taraRest = 0;
}

void obenEingespannt() {
    eingabe.obenGenullt = false;
    eingabe.taraWerte.clear();
    eingabe.taraRest = einstellung::TARA_WERTE;
    taraVersuch = 1;
    meldungen::ereignis("Kraft wird genullt, Probe nicht beruehren ...");
}

bool einspannenFertig() {
    if (eingabe.taraRest > 0) return meldungen::hinweis("Kraft wird noch genullt"), false;
    if (!eingabe.obenGenullt) return meldungen::hinweis("Zuerst oben einspannen und Kraft nullen"), false;
    // Das Einspannen unten darf keine Kraft aufbauen: sonst fehlt sie in jedem Messwert bzw. der Vorlauf faengt
    // schon mit Zug an
    if (std::fabs(werte.kraft()) > einstellung::EINSPANNEN_MAX_KRAFT_N) {
        char text[140];
        std::snprintf(text, sizeof text, "Probe hat nach dem Einspannen %.2f N (hoechstens %.1f N): mit %s entlasten",
                      werte.kraft(), einstellung::EINSPANNEN_MAX_KRAFT_N,
                      // Zug (Kraft > 0) gegen die Zugrichtung entlasten, Druck in Zugrichtung
                      tasterFuer(werte.kraft() > 0 ? (einstellung::ZUG_RICHTUNG == 'r' ? 'l' : 'r')
                                                   : einstellung::ZUG_RICHTUNG));
        return meldungen::hinweis(text), false;
    }
    if (!eingabe.ungueltig.empty()) return meldungen::hinweis(eingabe.ungueltigText), false;
    eingabe.bestaetigt = eingabe.marker = eingabe.linien = false;  // in KAMERA neu bestaetigen
    return true;
}

void kameraBefehl(const Befehl& befehl) {
    std::istringstream in(befehl.rest);
    int an = 0;
    if (befehl.ist("bestaetigen")) eingabe.bestaetigt = true;
    else if (befehl.ist("marker")) { in >> an; eingabe.marker = an != 0; }
    else if (befehl.ist("linien")) { in >> an; eingabe.linien = an != 0; }
}

bool startErlaubt() {
    // Auch in KAMERA kann noch "set" kommen (z. B. eine zu hohe Geschwindigkeit): sonst liefe der Test mit dem alten Wert
    if (!befehle::eingabeVollstaendig()) return false;
    if (!bedienung::freigabe()) return meldungen::hinweis("Schluesselschalter ist aus"), false;
    // Etwas Zug aus dem Einspannen ist erlaubt (bis EINSPANNEN_MAX_KRAFT_N): Liegt er schon ueber der Vorkraft, endet
    // der Vorlauf gleich beim Start und L0 ist der Linienabstand beim Start. Mehr Kraft waere schon Teil der Messung.
    if (std::fabs(werte.kraft()) > std::max(einstellung::EINSPANNEN_MAX_KRAFT_N, parameter.vorkraft)) {
        char text[120];
        std::snprintf(text, sizeof text, "Probe hat schon %.2f N (hoechstens %.1f N): zurueck und entlasten",
                      werte.kraft(), std::max(einstellung::EINSPANNEN_MAX_KRAFT_N, parameter.vorkraft));
        return meldungen::hinweis(text), false;
    }
    if (!eingabe.bestaetigt) return meldungen::hinweis("Zuerst bestaetigen, dass die Probe gut sichtbar ist"), false;
    if (einstellung::MARKER_NOETIG && !eingabe.marker)
        return meldungen::hinweis("Die 4 Marker sind nicht im Bild"), false;
    // Auch der letzte Abstand muss frisch sein: Kommt von der Kamera nichts mehr (Video auf dem Handy
    // steht, Webserver weg), bleibt "linien" auf 1 stehen und der Test liefe ohne Wegmessung los.
    if (einstellung::LINIEN_NOETIG && (!eingabe.linien || !werte.optikAktuell()))
        return meldungen::hinweis("Linienpaar nicht bestaetigt oder gerade nicht sichtbar"), false;
    return true;
}

void testStarten() {
    // Aktueller Linienabstand gilt ab jetzt als 0. Die Kraft nicht: Sie wurde beim Einspannen oben genullt, bevor
    // die Probe unten fest war (eine Kraft aus dem Einspannen unten bliebe sonst unsichtbar).
    werte.optikNull = werte.optik;
    werte.motorNull = werte.motorBeiOptik;

    // Alte Messungen loeschen, CSV-Datei anlegen, Uhr starten
    test = Test{};
    test.vorkraftErreicht = parameter.vorkraft <= 0;
    test.messlaenge = auswertung::messlaengeJetzt();  // ohne Vorkraft gilt der Abstand beim Start
    test.motorStart = werte.motorWeg;
    csv::anlegen();
    // Ohne Vorkraft gibt es keinen Vorlauf, der den Kopf schreibt: die Messlaenge steht schon fest, Kopf jetzt
    if (test.vorkraftErreicht) csv::kopfSchreiben();

    char datum[32];
    const std::time_t jetzt = std::time(nullptr);
    std::strftime(datum, sizeof datum, "%Y-%m-%d %H:%M:%S", std::localtime(&jetzt));
    test.datum = datum;
    test.start = test.naechsteMessung = Uhr::now();

    motor::start(einstellung::ZUG_RICHTUNG, schrittPeriodeUs(parameter.startGeschwindigkeit()));
}

std::optional<Ende> pruefschritt(const Befehl& befehl) {
    kameraUeberwachen();
    if (befehl.ist("stopp")) return stopp("Abgebrochen");
    if (!bedienung::freigabe()) return stopp("Abgebrochen: Schluesselschalter aus");
    // Endschalter erreicht: der Motor faehrt gerade ein Stueck zurueck. Abwarten, nicht messen (der Rueckweg waere
    // kein Messpunkt). Danach steht der Motor, und es heisst unten "Endschalter erreicht".
    if (motor::rueckzug()) return std::nullopt;
    if (!motor::laeuft()) {  // Motor hat selbst angehalten: Treiberfehler oder Endschalter
        // Auch ein kurzer FAULT, der schon wieder weg ist (sonst hiesse es "Endschalter erreicht")
        if (motor::fehler() || motor::wegenFehlerGestoppt()) return fehler("Motortreiber meldet FAULT");
        return stopp("Endschalter erreicht");
    }
    if (kameraZuLangeWeg()) return stopp("Abgebrochen: Kamera liefert keinen Linienabstand");
    // Der Endschalter ist nur der mechanische Schutz: Der Test soll vorher aufhoeren. Die Grenze kommt vom Motor, nicht
    // von der Kamera (dehnt sich die Probe ausserhalb der Linien mehr, faehrt der Schlitten weiter als die Kamera sieht)
    if (parameter.maxFahrweg > 0 && std::fabs(werte.motorWeg - test.motorStart) >= parameter.maxFahrweg)
        return stopp("Max. Fahrweg erreicht");

    if (!test.vorkraftErreicht) {  // Vorlauf: noch keine Messpunkte
        const std::string grund = vorlaufGrenzePruefen();
        if (werte.groessereKraft() < -einstellung::KRAFT_NEGATIV_N)
            return fehler("Kraft negativ im Vorlauf – Waegezelle verpolt?");
        if (!grund.empty()) return stopp(grund);
        vorlauf();
        return std::nullopt;
    }

    const std::string grund = messen();
    if (!grund.empty()) return stopp(grund);
    return std::nullopt;
}

void zuruecksetzen() {
    eingabe = Eingabe{};
    // Auch die Einstellungen: was das Handy nicht schickt (Messfrequenz, max. Kraft, max. Weg),
    // bliebe sonst still von einem frueheren Test (oder aus dem Terminal) stehen
    parameter = Pruefparameter{};
}

}  // namespace ablauf
