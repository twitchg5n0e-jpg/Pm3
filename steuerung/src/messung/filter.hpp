#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#include <vector>

// Median aus den letzten N Werten (N ungerade): entfernt einzelne Ausreisser (bis zu N/2 hintereinander), folgt aber
// einer echten Aenderung schon nach N/2 + 1 Werten (ein Bruch faellt also nur N/2 Werte spaeter auf).
//
// Gebraucht fuer die Waegezelle (N = 5) und den Linienabstand der Kamera (N = 3). Im Test 2 (10.12.2026) lieferte der
// HX711 einzelne unsinnige Werte (-65 N, 102 N, -35 N mitten in einem Anstieg von 20 auf 38 N), zum Teil zwei
// hintereinander: Im Spannung-Dehnung-Diagramm waren das senkrechte Striche bis 5 MPa und unter 0. Der Median aus
// fuenf entfernt auch zwei hintereinander (in der Simulation getestet). Preis: Steigt die Kraft, liegt der Median zwei
// Werte (0.2 s) zurueck. Den E-Modul (Steigung) aendert das nicht, die Dehnung bei Fmax ist um 0.2 s Weg zu gross
// (bei 10 mm/min und 85 mm Probe 0.04 %).
template <typename T, std::size_t N>
class Median {
    static_assert(N % 2 == 1, "N muss ungerade sein");

public:
    // Neuen Wert aufnehmen und den Median der letzten (hoechstens) N Werte zurueckgeben.
    // Am Anfang, solange noch keine N Werte da sind, der Median der vorhandenen (bei gerader Anzahl der kleinere).
    T neu(T wert) {
        werte_[naechster_] = wert;
        naechster_ = (naechster_ + 1) % N;
        if (anzahl_ < N) ++anzahl_;
        std::array<T, N> sortiert = werte_;
        for (std::size_t i = 1; i < anzahl_; ++i)   // Einfuegen sortieren (hoechstens 5 Werte)
            for (std::size_t j = i; j > 0 && sortiert[j] < sortiert[j - 1]; --j) std::swap(sortiert[j], sortiert[j - 1]);
        return sortiert[(anzahl_ - 1) / 2];
    }

    // Alles vergessen (z. B. neue Probe)
    void leeren() { anzahl_ = naechster_ = 0; }

private:
    std::array<T, N> werte_{};
    std::size_t anzahl_ = 0, naechster_ = 0;
};

template <typename T>
using Median3 = Median<T, 3>;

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
