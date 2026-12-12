#include "hardware/motor/motor.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <thread>

#include "einstellungen.hpp"
#include "hardware/gpio/gpio.hpp"
#include "hardware/pins.hpp"
#include "hardware/sensoren/endschalter.hpp"

namespace {

// ============================================================================
// AMIS-30543 per Software-SPI (SPI-Mode 0, 8 Bit, MSB zuerst, wie die Pololu-Bibliothek AMIS30543.h)
// ============================================================================

// Register (Adresse in den unteren 5 Bit des Befehlsbytes)
constexpr uint8_t WR = 0x0, CR0 = 0x1, CR1 = 0x2, CR2 = 0x3, CR3 = 0x9;  // Einstellungen
constexpr uint8_t SR0 = 0x4, SR1 = 0x5, SR2 = 0x6;                       // Status (Bit 7 = Paritaet)
constexpr uint8_t MOTEN = 0x80;                                          // CR2 Bit 7: Motor ein

uint8_t spiByte(uint8_t aus) {
    uint8_t ein = 0;
    for (int i = 7; i >= 0; --i) {
        gpio::schreiben(pins::PIN_SPI_SDI, (aus >> i) & 1);  // Mode 0: Daten vor der steigenden Flanke anlegen
        gpio::warteUs(1);
        gpio::schreiben(pins::PIN_SPI_SCLK, true);           // steigende Flanke: beide Seiten lesen
        ein = static_cast<uint8_t>((ein << 1) | gpio::lesen(pins::PIN_SPI_SDO));
        gpio::warteUs(1);
        gpio::schreiben(pins::PIN_SPI_SCLK, false);
    }
    return ein;
}

uint8_t lesen(uint8_t adresse) {
    gpio::schreiben(pins::PIN_SPI_SCS, false);
    gpio::warteUs(1);
    spiByte(adresse & 0x1F);           // Bit 7 = 0: lesen
    const uint8_t wert = spiByte(0);
    gpio::schreiben(pins::PIN_SPI_SCS, true);
    gpio::warteUs(3);
    return wert;
}

void schreiben(uint8_t adresse, uint8_t wert) {
    gpio::schreiben(pins::PIN_SPI_SCS, false);
    gpio::warteUs(1);
    spiByte(static_cast<uint8_t>(0x80 | (adresse & 0x1F)));  // Bit 7 = 1: schreiben
    spiByte(wert);
    gpio::schreiben(pins::PIN_SPI_SCS, true);                 // erst mit CS HIGH wird der Wert uebernommen
    gpio::warteUs(3);
}

uint8_t status(uint8_t adresse) { return lesen(adresse) & 0x7F; }  // Paritaetsbit weg

// Strom (mA) -> Code in CR0 Bit 4..0 (Tabelle 13 im Datenblatt, wie AMIS30543::setCurrentMilliamps).
// Es wird die naechste Stufe gewaehlt, die nicht ueber dem gewuenschten Strom liegt.
uint8_t stromCode(unsigned mA) {
    constexpr unsigned STUFEN[] = {245,  355,  395,  445,  485,  540,  585,  640,  715,  780,  870,  955, 1060,
                                   1150, 1260, 1405, 1520, 1695, 1850, 2070, 2240, 2440, 2700, 2845, 3000};
    uint8_t code = 0;
    for (unsigned i = 0; i < sizeof STUFEN / sizeof STUFEN[0]; ++i)
        if (mA >= STUFEN[i]) code = static_cast<uint8_t>(i + 1);
    return code;
}

// Pins einrichten, Treiber zuruecksetzen, Strom und 1/16 Mikroschritt setzen, Motor ein. Nur einmal noetig.
void einschalten() {
    gpio::ausgang(pins::PIN_STEP, false);
    gpio::ausgang(pins::PIN_DIR, false);
    gpio::eingang(pins::PIN_FAULT, gpio::Pull::Hoch);  // ERR: auf dem Board nach IOREF hochgezogen, LOW = Fehler
    gpio::ausgang(pins::PIN_SPI_SCLK, false);
    gpio::ausgang(pins::PIN_SPI_SDI, false);
    gpio::ausgang(pins::PIN_SPI_SCS, true);
    gpio::eingang(pins::PIN_SPI_SDO);

    // CLR kurz HIGH: alle Register und Fehler zuruecksetzen. Danach LOW lassen (HIGH haelt den Chip im Reset).
    gpio::ausgang(pins::PIN_CLR, true);
    gpio::warteUs(1000);
    gpio::schreiben(pins::PIN_CLR, false);
    gpio::warteUs(1000);

    // Zuerst Motor aus, dann einstellen, zuletzt Motor ein
    const uint8_t cr0 = static_cast<uint8_t>((0b001 << 5) | stromCode(pins::MOTOR_STROM_MA));  // SM 001 = 1/16
    schreiben(CR2, 0);
    schreiben(WR, 0);     // Watchdog aus
    schreiben(CR0, cr0);
    schreiben(CR1, 0);    // Richtung nur ueber den DIR-Pin, Schritt bei steigender Flanke an NXT
    schreiben(CR3, 0);    // ESM 000: Mikroschritt aus CR0
    schreiben(CR2, MOTEN);

    const uint8_t gelesen0 = lesen(CR0), gelesen2 = lesen(CR2);
    const uint8_t sr0 = status(SR0), sr1 = status(SR1), sr2 = status(SR2);
    std::printf("AMIS-30543: CR0 = 0x%02X (soll 0x%02X), CR2 = 0x%02X (soll 0x80), Status SR0/1/2 = 0x%02X/0x%02X/0x%02X\n",
                gelesen0, cr0, gelesen2, sr0, sr1, sr2);
    if (gelesen0 != cr0 || gelesen2 != MOTEN)
        std::puts("FEHLER: AMIS-30543 antwortet nicht richtig ueber SPI (IOREF 3.3 V? DO/DI vertauscht? CLR LOW?)");
    if (sr0 & 0x0C) std::puts("WARNUNG: AMIS-30543 meldet offene Spule (OPENX/OPENY): Motorkabel pruefen");
    if (sr0 & 0x40) std::puts("WARNUNG: AMIS-30543 meldet Temperaturwarnung");
    if (sr1 & 0x78 || sr2 & 0x7C) std::puts("WARNUNG: AMIS-30543 meldet Ueberstrom oder Uebertemperatur (SR1/SR2)");
}

// ============================================================================
// Drehen: die Schritte werden in einem eigenen Thread erzeugt
// ============================================================================
std::thread       motorThread;
std::atomic<bool> sollLaufen{false};
std::atomic<bool> wegenFault{false};   // Motor hat selbst wegen ERR angehalten (gilt bis zum naechsten start())
std::atomic<long> schritte{0};         // Position: rechts +1, links -1 pro Schritt
bool              eingeschaltet = false;
std::atomic<bool> rueckzugLaeuft{false};
std::atomic<long long> endschalterMs{-1000000000LL};  // Zeitpunkt (ms, steady_clock) des letzten Endschalters

long long jetztMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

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

// Nach dem Endschalter ein Stueck zurueckfahren (Gegenrichtung), damit der Schalter wieder frei ist. Bricht ab bei
// stop(), ERR oder wenn auch in der Gegenrichtung ein Endschalter gedrueckt ist.
void zurueckfahren(bool rechts) {
    gpio::schreiben(pins::PIN_DIR, rechts ? pins::DIR_RECHTS : !pins::DIR_RECHTS);
    gpio::warteUs(5);
    double periodeUs = 60e6 * pins::WEG_PRO_SCHRITT_MM / einstellung::ENDSCHALTER_RUECKZUG_MM_MIN;
    if (periodeUs < pins::SCHRITT_PERIODE_MIN_US) periodeUs = pins::SCHRITT_PERIODE_MIN_US;
    const long n = static_cast<long>(einstellung::ENDSCHALTER_RUECKZUG_MM / pins::WEG_PRO_SCHRITT_MM + 0.5);
    long gefahren = 0;
    for (; gefahren < n && sollLaufen; ++gefahren) {
        if (!gpio::lesen(pins::PIN_FAULT)) break;
        if (rechts ? endschalter::rechts() : endschalter::links()) break;
        gpio::schreiben(pins::PIN_STEP, true);
        schritte += rechts ? 1 : -1;
        if (!warten(periodeUs / 2)) break;
        gpio::schreiben(pins::PIN_STEP, false);
        if (!warten(periodeUs / 2)) break;
    }
    gpio::schreiben(pins::PIN_STEP, false);
    std::printf("Vom Endschalter %.2f mm zurueckgefahren.\n", gefahren * pins::WEG_PRO_SCHRITT_MM);
}

void schleife(char richtung, double periodeUs) {
    const bool rechts = (richtung == 'r' || richtung == 'R');
    gpio::schreiben(pins::PIN_DIR, rechts ? pins::DIR_RECHTS : !pins::DIR_RECHTS);
    gpio::warteUs(5);                                       // DIR-Setup-Zeit

    while (sollLaufen) {
        if (!gpio::lesen(pins::PIN_FAULT)) {                // ERR ist aktiv LOW
            std::puts("FEHLER: AMIS-30543 meldet ERR – Motor gestoppt.");
            wegenFault = true;  // merken: ein kurzer ERR-Puls ist vorbei, bis main.cpp nachschaut
            break;
        }
        if (rechts ? endschalter::rechts() : endschalter::links()) {
            std::printf("Endschalter %s erreicht – Motor gestoppt, faehrt zurueck.\n", rechts ? "rechts" : "links");
            endschalterMs = jetztMs();
            rueckzugLaeuft = true;
            zurueckfahren(!rechts);
            rueckzugLaeuft = false;
            break;
        }
        gpio::schreiben(pins::PIN_STEP, true);  // steigende Flanke an NXT = der Treiber macht den Schritt
        schritte += rechts ? 1 : -1;
        if (!warten(periodeUs / 2)) break;
        gpio::schreiben(pins::PIN_STEP, false);
        if (!warten(periodeUs / 2)) break;
    }
    gpio::schreiben(pins::PIN_STEP, false);
    sollLaufen = false;
}

// Beim Programmende: Motor anhalten und ausschalten (MOTEN aus, kein Strom mehr in den Spulen).
struct Aufraeumen {
    ~Aufraeumen() {
        motor::stop();
        if (eingeschaltet) schreiben(CR2, 0);
    }
} aufraeumen;

}  // namespace

namespace motor {

void start(char richtung, double periodeUs) {
    stop();
    if (periodeUs < pins::SCHRITT_PERIODE_MIN_US) periodeUs = pins::SCHRITT_PERIODE_MIN_US;  // nie zu schnell
    if (!eingeschaltet) {
        einschalten();
        eingeschaltet = true;
    } else if (lesen(CR2) != MOTEN) {
        // Fehlten die 24 V (Not-Aus, Schluesselschalter), hat sich der AMIS-30543 zurueckgesetzt: Motor aus, alle
        // Einstellungen weg. Vor jedem Start pruefen und dann neu einschalten, sonst drehte er erst nach einem
        // Neustart des Programms wieder.
        std::puts("AMIS-30543 war ausgeschaltet (24 V weg?): wird neu eingeschaltet");
        einschalten();
    }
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

bool rueckzug() { return rueckzugLaeuft; }

long msSeitEndschalter() {
    const long long ms = jetztMs() - endschalterMs.load();
    return ms > 1000000000LL ? 1000000000L : static_cast<long>(ms);
}

}  // namespace motor
