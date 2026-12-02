#include "auswertung/kennwerte.hpp"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace {

// Steigung der Regressionsgeraden y ueber x. 0 = zu wenig Punkte.
double steigung(const std::vector<double>& x, const std::vector<double>& y) {
    const double n = static_cast<double>(x.size());
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (std::size_t i = 0; i < x.size(); ++i) { sx += x[i]; sy += y[i]; sxx += x[i] * x[i]; sxy += x[i] * y[i]; }
    const double nenner = n * sxx - sx * sx;
    return (n >= 2 && nenner > 1e-18) ? (n * sxy - sx * sy) / nenner : 0;
}

}  // namespace

// Kennwerte berechnen.
// E-Modul im Bereich 0.05 ... 0.25 % Dehnung. Die Dehnung aus der Kamera rauscht viel staerker als die Kraft.
// Eine Regression Spannung ueber Dehnung wird damit zu flach, und schon die Auswahl der Punkte nach der
// verrauschten Dehnung verfaelscht das Ergebnis. Darum:
//   1. Punkte nach der geglaetteten Dehnung (Mittel ueber 5 Punkte) auswaehlen
//   2. Spannung und Dehnung je ueber der Zeit (die nicht rauscht) als Gerade anpassen
//   3. E = (Spannung pro Sekunde) / (Dehnung pro Sekunde)
// Das setzt voraus, dass der Motor im Bereich gleichmaessig faehrt (ist so, auch mit E-Modul-Geschwindigkeit).
void kennwerteBerechnen(Test& test) {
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
