#pragma once
// Median aus den letzten drei Werten: entfernt einzelne Ausreisser, folgt aber einer echten Aenderung schon nach dem
// zweiten Wert (ein Bruch faellt also nur einen Wert spaeter auf).
//
// Gebraucht fuer die Waegezelle und den Linienabstand der Kamera. Im Test 2 (10.12.2026) lieferte der HX711 einzelne
// unsinnige Werte (-65 N, 102 N, -35 N mitten in einem Anstieg von 20 auf 38 N): Im Spannung-Dehnung-Diagramm waren
// das senkrechte Striche bis 5 MPa und unter 0. Zwei solche Werte hintereinander waren nie gleich, darum reicht der
// Median aus drei.
#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

template <typename T>
class Median3 {
public:
    // Neuen Wert aufnehmen und den Median der letzten (hoechstens) drei Werte zurueckgeben.
    // Am Anfang, solange noch keine drei Werte da sind, gilt der neuste Wert.
    T neu(T wert) {
        werte_[naechster_] = wert;
        naechster_ = (naechster_ + 1) % 3;
        if (anzahl_ < 3) ++anzahl_;
        if (anzahl_ < 3) return wert;
        return std::max(std::min(werte_[0], werte_[1]), std::min(std::max(werte_[0], werte_[1]), werte_[2]));
    }

    // Alles vergessen (z. B. neue Probe)
    void leeren() { anzahl_ = naechster_ = 0; }

private:
    std::array<T, 3> werte_{};
    std::size_t anzahl_ = 0, naechster_ = 0;
};

// Mittelwert ohne Ausreisser: die Werte sortieren, je ein Viertel oben und unten weglassen, den Rest mitteln
// (Interquartil-Mittel). Ein gestoerter Wert beim Nullen verschiebt den Nullpunkt so nicht. Leer: 0.
inline double robusterMittelwert(std::vector<double> werte) {
    if (werte.empty()) return 0;
    std::sort(werte.begin(), werte.end());
    const std::size_t weg = werte.size() / 4;
    double summe = 0;
    for (std::size_t i = weg; i < werte.size() - weg; ++i) summe += werte[i];
    return summe / static_cast<double>(werte.size() - 2 * weg);
}
