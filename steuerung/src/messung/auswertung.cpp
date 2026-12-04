// Rechnungen der Pruefung (Beschreibung in auswertung.hpp)
#include "messung/auswertung.hpp"

#include <algorithm>
#include <chrono>

#include "ausgabe/meldungen.hpp"

namespace auswertung {

double spannungMPa(double kraft) { return kraft / (probe.breite * probe.dicke); }

double dehnungProzent(double weg) { return test.messlaenge > 0 ? weg / test.messlaenge * 100 : 0; }

double messlaengeJetzt() {
    if (werte.optikDa && werte.optik > 0) return werte.optik;
    meldungen::ereignis("Kein Linienabstand: Dehnung wird auf die eingegebene Probenlaenge bezogen");
    return probe.laenge;
}

Messpunkt messpunktAufnehmen() {
    Messpunkt p;
    p.zeit = std::chrono::duration<double>(Uhr::now() - test.start).count();
    p.weg = werte.weg();
    p.kraft = werte.kraft();
    p.dehnung = dehnungProzent(p.weg);
    p.spannung = spannungMPa(p.kraft);

    test.reihe.push_back(p);
    test.maxDehnung = std::max(test.maxDehnung, p.dehnung);   // Hoechstkraft: hoechstkraftNachfuehren()
    return p;
}

// Laeuft bei jedem Wert der Waegezelle, nicht nur bei den Messpunkten: Sonst fehlte Fmax, wenn die Kamera gerade
// keinen Abstand liefert.
void hoechstkraftNachfuehren() {
    const double kraft = werte.kraft();
    // Ein Wert zaehlt fuer Fmax nur, wenn der Wert davor mindestens halb so gross war (BRUCH_KRAFT_ANTEIL): So setzt
    // ein einzelner Ausreisser nach oben Fmax hoechstens auf das Doppelte des Werts davor, und die normalen Werte
    // danach sehen nicht wie ein Bruch aus.
    if (kraft > test.maxKraft && kraft * einstellung::BRUCH_KRAFT_ANTEIL <= werte.kraftVorher - werte.kraftNull) {
        test.maxKraft = kraft;
        test.maxSpannung = spannungMPa(kraft);
        test.dehnungBeiMaxKraft = dehnungProzent(werte.weg());
        test.fmaxOhneKamera = !werte.optikAktuell();
    }
}

// Ein Bruch gilt erst, wenn ihn beide letzten Werte zeigen: Ein einzelner gestoerter Wert (z. B. 0 N) wuerde
// sonst jeden Test beenden.
bool bruchErkannt() {
    if (test.maxKraft < einstellung::BRUCH_MIN_KRAFT_N ||
        werte.groessereKraft() >= test.maxKraft * einstellung::BRUCH_KRAFT_ANTEIL)
        return false;
    test.bruch = true;
    test.bruchOhneKamera = !werte.optikAktuell();   // der letzte Messpunkt ist dann von vor der Luecke
    return true;
}

// Fmax, Rm und die Dehnung bei Fmax sind schon bekannt (hoechstkraftNachfuehren() bei jedem Kraftwert)
void kennwerteBerechnen() {
    if (!test.bruch) return;
    // Bruch: letzter Punkt, der noch ueber der Bruchschwelle lag (der Punkt danach ist schon der Abfall)
    for (auto p = test.reihe.rbegin(); p != test.reihe.rend(); ++p)
        if (p->kraft >= test.maxKraft * einstellung::BRUCH_KRAFT_ANTEIL) {
            test.bruchSpannung = p->spannung;
            test.bruchDehnung = p->dehnung;
            break;
        }
}

}  // namespace auswertung
