#pragma once

// Waegezelle ueber den 24-Bit-ADC HX711 (bit-banging an zwei GPIOs).
// Ablauf laut Datenblatt: DOUT geht LOW, wenn ein Messwert bereit ist. Dann 24 Takte an PD_SCK,
// bei jeder Flanke ein Bit lesen (MSB zuerst, Zweierkomplement), danach 1–3 Zusatztakte fuer
// Kanal/Verstaerkung der naechsten Messung. PD_SCK > 60 us HIGH -> HX711 geht in Power-Down.

#include <cstdint>
#include <deque>
#include <optional>

#include "messung/filter.hpp"

class Waegezelle {
public:
    Waegezelle();

    // true = HX711 hat einen neuen Messwert bereit (DOUT = LOW).
    bool bereit() const;

    // Einen Rohwert lesen. Wartet hoechstens pins::HX711_TIMEOUT_MS, sonst std::nullopt.
    // Auch std::nullopt, wenn das Auslesen unterbrochen wurde und der Wert unzuverlaessig ist.
    std::optional<int32_t> rohwertLesen();

    // Rohwert lesen, Ausreisser entfernen (Median der letzten fuenf Rohwerte), Nullpunkt abziehen, mitteln und in
    // Newton umrechnen.
    std::optional<double> kraftLesen();

    // Mittelwert ohne Ausreisser aus `anzahl` gueltigen Rohwerten (ohne Nullpunkt/Faktor). std::nullopt bei Fehler.
    std::optional<double> rohwertMittel(unsigned anzahl);

    // Aktuellen Rohwert als Nullpunkt (Tara) uebernehmen, Mittel aus `anzahl` Messungen.
    // Ohne Last aufrufen.
    bool tarieren(unsigned anzahl = 10);

    // Faktor aus einer bekannten Last bestimmen: erst ohne Last tarieren(), dann Gewicht
    // anhaengen und kalibrieren(kraft_n) aufrufen (z. B. 1 kg -> 9.81 N).
    // false = keine Messung oder zu kleiner Ausschlag; der alte Faktor bleibt dann erhalten.
    bool kalibrieren(double kraft_n, unsigned anzahl = 10);

    // Umrechnungsfaktor in N pro Rohwert-Einheit (Startwert aus pins.hpp, Kalibrierung ueberschreibt).
    void faktorSetzen(double n_pro_einheit) { faktor_ = n_pro_einheit; }
    double faktor() const { return faktor_; }
    int32_t nullpunkt() const { return nullpunkt_; }

    // HX711 ab- bzw. wieder einschalten (spart Strom, setzt auf Kanal A / 128 zurueck).
    void schlafen();
    void aufwachen();

    // true = der Rohwert (Median, siehe kraftLesen()) ist der groesste oder kleinste Wert des ADC: Die wahre Kraft liegt
    // ausserhalb des Messbereichs und kann viel groesser sein, als der umgerechnete Wert zeigt (Ueberlast). Ein
    // einzelner gestoerter Wert am Anschlag loest so keine Ueberlast aus.
    bool uebersteuert() const { return uebersteuert_; }

    // Letzter Wert ohne Filter (N, seit dem Nullpunkt): reagiert sofort, kann aber ein Ausreisser sein. Nur fuer die
    // Kraftgrenze der Handfahrt (lieber einmal zu frueh anhalten als 0.2 s zu spaet).
    double kraftEinzeln() const { return einzeln_; }

private:
    bool uebersteuert_ = false;
    double einzeln_ = 0;          // letzter Wert ohne Filter (N)
    int32_t nullpunkt_ = 0;       // Rohwert ohne Last (Tara)
    double faktor_;               // N pro Rohwert-Einheit
    std::deque<double> verlauf_;  // letzte Messwerte fuer den gleitenden Mittelwert
    Median<int32_t, 5> median_;  // letzte fuenf Rohwerte (bleibt beim Neustart des HX711 erhalten)
    unsigned verwerfen_ = 0;      // so viele Werte nach einem Neustart des HX711 noch verwerfen
};
