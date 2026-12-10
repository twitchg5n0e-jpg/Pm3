#include "hardware/sensoren/waegezelle.hpp"

#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

#include "hardware/gpio/gpio.hpp"
#include "hardware/pins.hpp"

Waegezelle::Waegezelle() : faktor_(pins::WAEGEZELLE_FAKTOR_N) {
    gpio::ausgang(pins::PIN_HX711_SCK, false);                 // SCK LOW = HX711 aktiv
    gpio::eingang(pins::PIN_HX711_DOUT, gpio::Pull::Hoch);     // nicht angeschlossen -> "nicht bereit"
}

bool Waegezelle::bereit() const {
    return !gpio::lesen(pins::PIN_HX711_DOUT);  // DOUT LOW = Wert bereit
}

std::optional<int32_t> Waegezelle::rohwertLesen() {
    const auto frist =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(pins::HX711_TIMEOUT_MS);
    while (!bereit()) {
        if (std::chrono::steady_clock::now() > frist) return std::nullopt;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // Die Takte duerfen nicht unterbrochen werden (> 60 us HIGH = Power-Down),
    // deshalb aktives Warten statt sleep.
    uint32_t wert = 0;
    for (unsigned i = 0; i < pins::HX711_TAKTE; ++i) {
        const auto flanke = std::chrono::steady_clock::now();
        gpio::schreiben(pins::PIN_HX711_SCK, true);
        gpio::warteUs(pins::HX711_TAKT_US);
        if (i < 24) wert = (wert << 1) | (gpio::lesen(pins::PIN_HX711_DOUT) ? 1u : 0u);
        gpio::schreiben(pins::PIN_HX711_SCK, false);
        // Hat Linux den Prozess hier unterbrochen, war SCK evtl. zu lange HIGH: Die Bits sind dann unbrauchbar
        // -> verwerfen. Lag die Pause aber erst nach dem LOW, steckt der HX711 noch mitten im Auslesen und naehme
        // die naechsten Takte als Rest dieses Werts (und als Wahl von Kanal/Verstaerkung). Darum ihn in jedem Fall
        // einmal abschalten (SCK > 60 us HIGH) und neu wecken: dann beginnt er sauber mit Kanal A, Verstaerkung 128.
        if (std::chrono::steady_clock::now() - flanke > std::chrono::microseconds(50)) {
            schlafen();
            aufwachen();
            return std::nullopt;
        }
        gpio::warteUs(pins::HX711_TAKT_US);
    }

    // Nach einem Neustart (schlafen/aufwachen) braucht der HX711 einige Wandlungen, bis die Werte stimmen
    // (Datenblatt: Settling Time 400 ms bei 10 Werten/s). Diese Werte gelten nicht.
    if (verwerfen_ > 0) {
        --verwerfen_;
        return std::nullopt;
    }

    // 24-Bit-Zweierkomplement auf 32 Bit erweitern.
    if (wert & 0x800000u) wert |= 0xFF000000u;
    return static_cast<int32_t>(wert);
}

std::optional<double> Waegezelle::kraftLesen() {
    const auto einzeln = rohwertLesen();
    if (!einzeln) return std::nullopt;
    // Einzelne gestoerte Werte (z. B. Linux unterbricht das Auslesen, ohne dass es auffaellt) entfernt der Median
    einzeln_ = (*einzeln - nullpunkt_) * faktor_;
    const int32_t roh = median_.neu(*einzeln);
    // Groesster bzw. kleinster Wert des ADC: Die Kraft liegt ausserhalb des Messbereichs (siehe uebersteuert())
    uebersteuert_ = roh == 0x7FFFFF || roh == -0x800000;

    verlauf_.push_back((roh - nullpunkt_) * faktor_);
    while (verlauf_.size() > pins::WAEGEZELLE_MITTELWERT) verlauf_.pop_front();

    double summe = 0;
    for (double w : verlauf_) summe += w;
    return summe / static_cast<double>(verlauf_.size());
}

std::optional<double> Waegezelle::rohwertMittel(unsigned anzahl) {
    if (anzahl == 0) return std::nullopt;
    // Einzelne verworfene Messungen (Unterbrechung durch Linux) sind normal: doppelt so viele
    // Versuche erlauben, erst dann aufgeben.
    // Mittel ohne Ausreisser (robusterMittelwert): Ein einzelner gestoerter Wert verschiebt sonst den Nullpunkt.
    std::vector<double> werte;
    for (unsigned versuch = 0; versuch < 2 * anzahl + pins::HX711_VERWERFEN_NACH_NEUSTART && werte.size() < anzahl;
         ++versuch) {
        const auto roh = rohwertLesen();
        if (roh) werte.push_back(*roh);
    }
    if (werte.size() < anzahl) return std::nullopt;
    return robusterMittelwert(werte);
}

bool Waegezelle::tarieren(unsigned anzahl) {
    const auto mittel = rohwertMittel(anzahl);
    if (!mittel) return false;
    nullpunkt_ = static_cast<int32_t>(std::lround(*mittel));
    verlauf_.clear();
    return true;
}

bool Waegezelle::kalibrieren(double kraft_n, unsigned anzahl) {
    const auto mittel = rohwertMittel(anzahl);
    if (!mittel) return false;
    const double differenz = *mittel - nullpunkt_;
    // Zu kleiner Ausschlag: Gewicht fehlt oder Waegezelle nicht angeschlossen.
    if (std::fabs(differenz) < 100.0 || kraft_n == 0.0) return false;
    faktor_ = kraft_n / differenz;
    verlauf_.clear();
    return true;
}

void Waegezelle::schlafen() {
    gpio::schreiben(pins::PIN_HX711_SCK, true);
    std::this_thread::sleep_for(std::chrono::microseconds(100));  // > 60 us -> Power-Down
}

void Waegezelle::aufwachen() {
    gpio::schreiben(pins::PIN_HX711_SCK, false);
    verlauf_.clear();
    verwerfen_ = pins::HX711_VERWERFEN_NACH_NEUSTART;
}
