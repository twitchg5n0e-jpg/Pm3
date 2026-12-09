// =============================================================================
// Simulation der Hardware – zum Testen ohne Pruefstand
// =============================================================================
//
// Ersetzt src/hardware/gpio/gpio.cpp. Der Rest des Programms (main.cpp, Motor, Waegezelle,
// Endschalter) bleibt genau gleich: er schaltet und liest weiter "Pins". Nur haengt an den Pins
// statt der echten Hardware dieses Modell:
//
//   Motor (DRV8434S)    Jeder Puls an STEP ist ein Schritt. Der Treiber meldet nie FAULT, seine
//                       Register lassen sich ueber SPI schreiben und wieder lesen.
//   Probe               Zugstab Typ 5A (4 mm x 2 mm, 50 mm frei zwischen den Klemmen). Zuerst SPIEL_MM Weg ohne
//                       Kraft (Klemmen setzen sich), dann
//                       sigma = KNIE * tanh((E - H) * eps / KNIE) + H * eps:
//                       am Anfang gerade mit Steigung E (E-Modul), dann flacher, mit H > 0 wieder steigend.
//                       Bei BRUCH_DEHNUNG reisst sie, die Kraft faellt auf 0. Die Waegezelle rauscht.
//                       Das Material kommt aus der Eingabe am Handy ("set material ..."):
//                         enthaelt es "TPU": weicher Kunststoff (E 40 MPa, wuerde erst bei 800 % reissen: so weit
//                                            kommt der Schlitten nie, der Test endet an der max. Dehnung oder am Fahrweg)
//                         sonst:             PLA (E 3000 MPa, reisst bei 3 % und ca. 380 N)
//                       Steht der Motor laenger als 1 s, gilt sie als ausgespannt: Kraft 0, Schlitten
//                       zurueck am Anfang. Der naechste Test beginnt mit einer neuen Probe.
//   Waegezelle (HX711)  Liefert 10 Werte pro Sekunde mit der Kraft der Probe.
//   Endschalter         Nach ENDSCHALTER_SCHRITTE Schritten ist der Endschalter erreicht (wie am Pruefstand: Klemmen
//                       hoechstens 440 mm auseinander, mit einer 75-mm-Probe also 365 mm Weg).
//   Dehnung (Kamera)    Mit SIM_DEHNUNG=1 (start.sh setzt das bei SIM=1) wird der Linienabstand der Kamera
//                       um die Dehnung der simulierten Probe verlaengert. So kommt der Test auch ohne echte
//                       Probe zum Bruch: die Kamera muss nur zwei ruhende Linien sehen.
//
// Starten:  SIM=1 ./start.sh   (baut steuerung/build/pruefstand_sim, geht auf jedem Rechner)
// Den Weg misst auch hier die Kamera des Handys. Als Probe reichen zwei Linien auf Papier zwischen
// den vier Markern; zieht man sie von Hand auseinander, sieht das Programm eine Dehnung.
#include "hardware/gpio/gpio.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>

#include "daten.hpp"
#include "hardware/pins.hpp"

namespace {

// ===================== Einstellungen der Simulation =====================
// Die gleichen Werte stehen in tests/pruefablauf.py (automatische Pruefung), bitte gleich halten.
constexpr double FREIE_LAENGE_MM = 50;       // Probe zwischen den Klemmen
constexpr double QUERSCHNITT_MM2 = 8;        // 4 mm x 2 mm
constexpr double SPIEL_MM = 0.3;             // so viel faehrt der Schlitten, bevor die Probe Kraft aufnimmt
constexpr double RAUSCHEN_N = 0.05;          // Rauschen der Waegezelle (Standardabweichung)
constexpr long ENDSCHALTER_SCHRITTE =        // so weit kann der Schlitten fahren (365 mm), fuer jedes Material
    static_cast<long>(365.0 / pins::WEG_PRO_SCHRITT_MM);

struct Material {
    double e_mpa;          // E-Modul: Steigung am Anfang
    double knie_mpa;       // Spannung, bei der die Kurve flacher wird
    double h_mpa;          // Steigung nach dem Knie (0 = waagrecht, TPU wird wieder steifer)
    double bruchDehnung;   // bei dieser Dehnung reisst die Probe (0.03 = 3 %)
};
constexpr Material PLA{3000, 50, 0, 0.03};   // hart und sproede
constexpr Material TPU{40, 8, 5, 8.0};       // etwa Shore 95A: weich, sehr dehnbar

// Material der Probe, wie es am Handy eingegeben wurde (nur aus der Hauptschleife aufrufen)
const Material& material() {
    std::string name = probe.material;
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::toupper(c); });
    return name.find("TPU") != std::string::npos ? TPU : PLA;
}

double spannung(const Material& m, double eps) {
    return m.knie_mpa * std::tanh((m.e_mpa - m.h_mpa) * eps / m.knie_mpa) + m.h_mpa * eps;
}
constexpr int32_t ROHWERT_OHNE_LAST = 84000; // wie bei einer echten Waegezelle nicht 0: darum wird tariert
constexpr int HX711_ABSTAND_MS = 100;        // neuer Messwert alle 100 ms (10 Werte pro Sekunde, RATE auf GND)

using Uhr = std::chrono::steady_clock;

// --- Motor und Probe: Schritte des Schlittens. Zaehlt der Motor-Thread, liest die Hauptschleife. ---
std::atomic<long> schritte{0};
std::atomic<Uhr::rep> letzterSchritt{0};   // Zeitpunkt des letzten Schritts (Uhr-Ticks)
bool stepPegel = false;     // letzter Pegel an STEP, um die steigende Flanke zu erkennen
bool gerissen = false;      // die aktuelle Probe ist gerissen

// Kraft der Probe in Newton. Wird bei jeder Messung des HX711 gefragt, also alle 100 ms.
double kraftDerProbe() {
    static std::mt19937 zufall{42};
    static std::normal_distribution<double> rauschen{0.0, RAUSCHEN_N};
    const auto stillstand = Uhr::now().time_since_epoch().count() - letzterSchritt.load();
    if (schritte.load() != 0 && stillstand > std::chrono::duration_cast<Uhr::duration>(std::chrono::seconds(1)).count()) {
        schritte = 0;        // Motor steht seit 1 s: Probe ausgespannt, Schlitten zurueck, neue Probe
        gerissen = false;
    }
    const double weg = static_cast<double>(schritte.load()) * pins::WEG_PRO_SCHRITT_MM;
    const double eps = std::max(0.0, weg - SPIEL_MM) / FREIE_LAENGE_MM;
    const Material& m = material();
    if (eps >= m.bruchDehnung) gerissen = true;
    const double kraft = gerissen ? 0 : QUERSCHNITT_MM2 * spannung(m, eps);
    return kraft + rauschen(zufall);
}

// --- HX711: gibt den Rohwert Bit fuer Bit an DOUT aus, ein Bit pro Takt an PD_SCK ---
bool sckPegel = false;
unsigned taktNr = 0;      // der wievielte Takt der laufenden Messung, 0 = keine Messung laeuft
uint32_t rohwert = 0;     // Wert der laufenden Messung (24 Bit, Zweierkomplement)
bool doutPegel = false;
Uhr::time_point letzterTakt, naechsterWert;

// Die Hauptschleife hat eine Messung abgebrochen (kein Takt mehr)? Dann wie der echte HX711 neu anfangen.
void hx711AbbruchPruefen() {
    if (taktNr != 0 && Uhr::now() - letzterTakt > std::chrono::microseconds(500)) {
        taktNr = 0;
        naechsterWert = Uhr::now() + std::chrono::milliseconds(HX711_ABSTAND_MS);
    }
}

void hx711Takt(bool hoch) {
    hx711AbbruchPruefen();
    if (hoch && !sckPegel) {   // steigende Flanke: naechstes Bit an DOUT
        if (taktNr == 0) {     // erster Takt: die Kraft als Rohwert festhalten (Newton -> Zaehlwert)
            // Wie der echte ADC: ausserhalb des Messbereichs bleibt der Wert am Anschlag (0x7FFFFF bzw. 0x800000)
            const double zaehlwert = ROHWERT_OHNE_LAST + kraftDerProbe() / pins::WAEGEZELLE_FAKTOR_N;
            const auto wert = static_cast<int32_t>(std::clamp(zaehlwert, -8388608.0, 8388607.0));
            rohwert = static_cast<uint32_t>(wert) & 0xFFFFFFu;
        }
        doutPegel = taktNr < 24 && ((rohwert >> (23 - taktNr)) & 1u);   // hoechstes Bit zuerst
        taktNr = (taktNr + 1) % pins::HX711_TAKTE;
        if (taktNr == 0) naechsterWert = Uhr::now() + std::chrono::milliseconds(HX711_ABSTAND_MS);
    }
    sckPegel = hoch;
    letzterTakt = Uhr::now();
}

// --- DRV8434S: Register ueber SPI. Ein Wort hat 16 Bit: 0, Lesen/Schreiben, 5 Bit Adresse, 1 Bit frei, 8 Bit Daten ---
uint8_t drvRegister[32] = {};
bool scsPegel = true, sclkPegel = false, sdiPegel = false, sdoPegel = false;
unsigned spiBit = 0;      // wie viele Bits des Wortes schon uebertragen sind
uint16_t spiWort = 0;     // bisher empfangene Bits

void spiTakt(bool hoch) {
    if (scsPegel || hoch == sclkPegel) { sclkPegel = hoch; return; }   // nicht angewaehlt oder keine Flanke
    sclkPegel = hoch;
    const unsigned adresse = (spiWort >> (spiBit > 7 ? spiBit - 7 : 0)) & 0x1Fu;   // gueltig ab dem 7. Bit
    if (hoch) {   // steigende Flanke: der Treiber legt sein naechstes Bit an SDO (8 Bit Status, 8 Bit Daten)
        const uint16_t antwort = static_cast<uint16_t>(0xC000u | drvRegister[adresse]);
        sdoPegel = spiBit < 16 && ((antwort >> (15 - spiBit)) & 1u);
    } else if (spiBit < 16) {   // fallende Flanke: der Treiber liest das Bit an SDI
        spiWort = static_cast<uint16_t>((spiWort << 1) | (sdiPegel ? 1u : 0u));
        if (++spiBit == 16 && !(spiWort & 0x4000u))   // Wort fertig und Bit 14 = 0: schreiben
            drvRegister[(spiWort >> 9) & 0x1Fu] = static_cast<uint8_t>(spiWort & 0xFFu);
    }
}

}  // namespace

namespace gpio {

void ausgang(unsigned pin, bool startwert) {
    static bool gemeldet = false;
    if (!gemeldet) {
        gemeldet = true;
        std::puts("SIMULATION: Motor, Waegezelle und Endschalter sind simuliert (keine echte Hardware).");
    }
    schreiben(pin, startwert);
}

void eingang(unsigned, Pull) {}

void schreiben(unsigned pin, bool hoch) {
    switch (pin) {
        case pins::PIN_STEP:   // steigende Flanke = ein Schritt
            if (hoch && !stepPegel) {
                ++schritte;
                letzterSchritt = Uhr::now().time_since_epoch().count();
            }
            stepPegel = hoch;
            break;
        case pins::PIN_HX711_SCK: hx711Takt(hoch); break;
        case pins::PIN_SPI_SCS:
            if (!hoch && scsPegel) { spiBit = 0; spiWort = 0; }   // fallende Flanke: neues Wort beginnt
            scsPegel = hoch;
            break;
        case pins::PIN_SPI_SCLK: spiTakt(hoch); break;
        case pins::PIN_SPI_SDI: sdiPegel = hoch; break;
        default: break;   // DIR, SLP und alle anderen Pins: nichts zu tun
    }
}

bool lesen(unsigned pin) {
    switch (pin) {
        case pins::PIN_HX711_DOUT:   // zwischen zwei Messungen: LOW = neuer Wert bereit
            hx711AbbruchPruefen();
            return taktNr == 0 ? Uhr::now() < naechsterWert : doutPegel;
        case pins::PIN_SPI_SDO: return sdoPegel;
        case pins::PIN_ENDSCHALTER_RECHTS:  // gedrueckt = LOW: nach ENDSCHALTER_SCHRITTE rechts
            return schritte.load() < ENDSCHALTER_SCHRITTE;
        case pins::PIN_ENDSCHALTER_LINKS:   // gleich weit in die andere Richtung
            return schritte.load() > -ENDSCHALTER_SCHRITTE;
        case pins::PIN_TASTER_UP:
        case pins::PIN_TASTER_DOWN: {  // nie gedrueckt, ausser zum Testen: SIM_UP_DOWN_AB_S=2 -> beide ab 2 s gedrueckt
            static const char* ab = std::getenv("SIM_UP_DOWN_AB_S");
            static const auto start = Uhr::now();
            return ab && Uhr::now() - start >= std::chrono::duration<double>(std::atof(ab));
        }
        case pins::PIN_TASTER_START: return false;   // Taster nach 3.3 V: nie gedrueckt (Start kommt per Befehl)
        default: return true;   // FAULT ist aktiv LOW: HIGH = kein Fehler
    }
}

double simulierteDehnung() {
    static const bool an = std::getenv("SIM_DEHNUNG") && std::strcmp(std::getenv("SIM_DEHNUNG"), "1") == 0;
    if (!an) return -1;
    const double weg = static_cast<double>(schritte.load()) * pins::WEG_PRO_SCHRITT_MM;
    return std::min(std::max(0.0, weg - SPIEL_MM) / FREIE_LAENGE_MM, material().bruchDehnung);
}

bool piHerunterfahren() {
    std::puts("SIMULATION: Hier wuerde der Pi jetzt herunterfahren (sudo shutdown -h now).");
    return true;
}

void warteUs(double us) {
    const auto ende = Uhr::now() + std::chrono::duration<double, std::micro>(us);
    while (Uhr::now() < ende) {
    }
}

}  // namespace gpio
