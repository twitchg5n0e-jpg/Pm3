#include "hardware/motor/motor.hpp"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <thread>

#include "hardware/gpio/gpio.hpp"
#include "hardware/pins.hpp"
#include "hardware/sensoren/endschalter.hpp"

namespace {

// ============================================================================
// DRV8434S per Software-SPI einschalten (SPI-Mode 1, 16 Bit)
// ============================================================================
uint16_t spiTransfer(uint16_t wort) {
    gpio::schreiben(pins::PIN_SPI_SCS, false);
    gpio::warteUs(1);                             // SCS-Setup-Zeit
    uint16_t rx = 0;
    for (int i = 15; i >= 0; --i) {
        gpio::schreiben(pins::PIN_SPI_SCLK, true);
        gpio::schreiben(pins::PIN_SPI_SDI, (wort >> i) & 1);
        gpio::warteUs(1);
        rx = static_cast<uint16_t>((rx << 1) | gpio::lesen(pins::PIN_SPI_SDO));
        gpio::schreiben(pins::PIN_SPI_SCLK, false);
        gpio::warteUs(1);
    }
    gpio::schreiben(pins::PIN_SPI_SCS, true);
    gpio::warteUs(2);                             // SCS-High-Zeit vor dem naechsten Wort
    return rx;
}
uint8_t drvRead(uint8_t a)             { return spiTransfer(static_cast<uint16_t>((1u << 14) | ((a & 0x1Fu) << 9))) & 0xFF; }
void    drvWrite(uint8_t a, uint8_t d) { spiTransfer(static_cast<uint16_t>(((a & 0x1Fu) << 9) | d)); }

// Pins einrichten, Treiber aufwecken, Strom setzen, Endstufe ein. Nur einmal noetig.
void einschalten() {
    gpio::ausgang(pins::PIN_STEP, false);
    gpio::ausgang(pins::PIN_DIR, false);
    gpio::eingang(pins::PIN_FAULT, gpio::Pull::Hoch);
    gpio::ausgang(pins::PIN_SPI_SCLK, false);
    gpio::ausgang(pins::PIN_SPI_SDI, false);
    gpio::ausgang(pins::PIN_SPI_SCS, true);
    gpio::eingang(pins::PIN_SPI_SDO);

    gpio::ausgang(pins::PIN_SLP, false); gpio::warteUs(1000);  // kurz schlafen = Register-Reset
    gpio::schreiben(pins::PIN_SLP, true);                     // aufwecken
    gpio::warteUs(5000);                                      // Aufwachzeit (> 1.2 ms)

    drvWrite(0x06, drvRead(0x06) | 0x80);   // CTRL4: CLR_FLT (Fehler loeschen)
    // CTRL1: TRQ_DAC (Bit 7..4), 0000 = 100 %, jede Stufe -6.25 %, 1111 = 6.25 %
    int stufe = static_cast<int>((100.0 - pins::STROM_PROZENT) / 6.25 + 0.5);
    if (stufe < 0) stufe = 0;
    if (stufe > 15) stufe = 15;
    drvWrite(0x03, static_cast<uint8_t>((drvRead(0x03) & 0x0F) | (stufe << 4)));
    drvWrite(0x04, drvRead(0x04) | 0x80);   // CTRL2: EN_OUT (Endstufe ein)

    const uint8_t ctrl1 = drvRead(0x03), ctrl2 = drvRead(0x04);
    std::printf("DRV8434S: Strom = %.2f %% (CTRL1 = 0x%02X), CTRL2 = 0x%02X (Bit 7 muss 1 sein)\n",
                100.0 - 6.25 * (ctrl1 >> 4), ctrl1, ctrl2);
}

// ============================================================================
// Drehen: die Schritte werden in einem eigenen Thread erzeugt
// ============================================================================
std::thread       motorThread;
std::atomic<bool> sollLaufen{false};
std::atomic<bool> wegenFault{false};   // Motor hat selbst wegen FAULT angehalten (gilt bis zum naechsten start())
std::atomic<long> schritte{0};         // Position: rechts +1, links -1 pro Schritt
bool              eingeschaltet = false;

// Wartet us Mikrosekunden (aktiv, fuer gleichmaessige Schritte). Lange Pausen (sehr kleine Geschwindigkeit)
// in Stuecken, und dazwischen schauen, ob stop() gerufen wurde: sonst wartete stop() eine halbe Schrittperiode.
// false = stop() wurde gerufen.
bool warten(double us) {
    constexpr double STUECK_US = 1000;
    for (; us > STUECK_US; us -= STUECK_US) {
        if (!sollLaufen) return false;
        gpio::warteUs(STUECK_US);
    }
    gpio::warteUs(us);
    return true;
}

void schleife(char richtung, double periodeUs) {
    const bool rechts = (richtung == 'r' || richtung == 'R');
    gpio::schreiben(pins::PIN_DIR, rechts ? pins::DIR_RECHTS : !pins::DIR_RECHTS);
    gpio::warteUs(5);                                       // DIR-Setup-Zeit

    while (sollLaufen) {
        if (!gpio::lesen(pins::PIN_FAULT)) {                // FAULT ist aktiv LOW
            std::puts("FEHLER: DRV8434S meldet FAULT – Motor gestoppt.");
            wegenFault = true;  // merken: ein kurzer FAULT-Puls ist vorbei, bis main.cpp nachschaut
            break;
        }
        if (rechts ? endschalter::rechts() : endschalter::links()) {
            std::printf("Endschalter %s erreicht – Motor gestoppt.\n", rechts ? "rechts" : "links");
            break;
        }
        gpio::schreiben(pins::PIN_STEP, true);  // steigende Flanke = der Treiber macht den Schritt
        schritte += rechts ? 1 : -1;
        if (!warten(periodeUs / 2)) break;
        gpio::schreiben(pins::PIN_STEP, false);
        if (!warten(periodeUs / 2)) break;
    }
    gpio::schreiben(pins::PIN_STEP, false);
    sollLaufen = false;
}

// Beim Programmende: Motor anhalten, Endstufe aus, Treiber schlafen legen.
struct Aufraeumen {
    ~Aufraeumen() {
        motor::stop();
        if (eingeschaltet) {
            drvWrite(0x04, drvRead(0x04) & 0x7F);  // EN_OUT aus
            gpio::schreiben(pins::PIN_SLP, false);
        }
    }
} aufraeumen;

}  // namespace

namespace motor {

void start(char richtung, double periodeUs) {
    stop();
    if (periodeUs < pins::SCHRITT_PERIODE_MIN_US) periodeUs = pins::SCHRITT_PERIODE_MIN_US;  // nie zu schnell
    if (!eingeschaltet) { einschalten(); eingeschaltet = true; }
    wegenFault = false;
    sollLaufen = true;
    motorThread = std::thread(schleife, richtung, periodeUs);
}

void stop() {
    sollLaufen = false;
    if (motorThread.joinable()) motorThread.join();
}

bool laeuft() { return sollLaufen; }

bool fehler() { return eingeschaltet && !gpio::lesen(pins::PIN_FAULT); }

bool wegenFehlerGestoppt() { return wegenFault; }

long position() { return schritte; }

}  // namespace motor
