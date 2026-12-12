// =============================================================================
// Schrittmotor mit zwei Tastern steuern  –  Raspberry Pi 4 + AMIS-30543 (Pololu md27a)
//
//   Drei Arten (Argument beim Start):
//     ./motor_tasten                  Motor dreht abwechselnd TAKT_S Sekunden rechts, dann links (bis Ctrl+C)
//     ./motor_tasten hoch | runter    Motor dreht dauernd in eine Richtung (bis Ctrl+C oder Endschalter)
//     ./motor_tasten tasten           Up-Taster (GPIO9) gedrückt halten -> rechts (hoch),
//                                     Down-Taster (GPIO11) gedrückt halten -> links (runter)
//     ./motor_tasten schritte 10000   genau so viele Schritte rechts fahren (negativ = links), dann Ende.
//                                     Zum Bestimmen von WEG_PRO_SCHRITT_MM: Weg der Klemme messen, durch Schritte teilen.
//   Taster: zwischen GPIO und 3,3 V, interner Pull-down -> gedrückt = HIGH.
//
//   Dehnmessstreifen über HX711 (DOUT=GPIO23, SCK=GPIO24) werden die ganze
//   Zeit gelesen – im Stillstand und während der Motor fährt.
//   Beim Start wird tariert (Nullwert), danach Ausgabe alle DMS_AUSGABE_MS.
//
//   Endschalter wie in steuerung/: rechts drehen hält am oberen (GPIO20),
//   links drehen am unteren (GPIO21). Beim Beenden wird der Motor ausgeschaltet.
//
// Kompilieren:  make                  (oder g++ -O2 -std=c++17 -o motor_tasten motor_tasten.cpp)
// Starten:      make run | make tasten | make schritte N=10000      (Beenden mit Ctrl+C)
//
// Greift direkt über /dev/gpiomem auf die GPIO-Register des BCM2711 zu
// -> keine Zusatzbibliothek nötig. Nur für Raspberry Pi 4.
// =============================================================================
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

// ---------------- Pins (BCM) ----------------
constexpr int STEP = 17, DIR = 27, FAULT = 22;
constexpr int CLR = 4;                        // AMIS-30543 CLR (Pi-Pin 7): HIGH = Reset, im Betrieb LOW
constexpr int TASTER_UP = 9, TASTER_DOWN = 11;
constexpr int HX_DOUT = 23, HX_SCK = 24;      // HX711 (Dehnmessstreifen)
constexpr int END_RECHTS = 21, END_LINKS = 20; // wie pins.hpp: rechts -> unten (GPIO 21), links = Zug -> oben (GPIO 20)

// ---------------- Einstellungen ----------------
constexpr int DIR_HOCH = 0;               // fährt der Motor falsch herum? -> umdrehen (10.12.2026: 0, wie DIR_RECHTS)
constexpr double TAKT_S   = 2.0;          // Sekunden pro Richtung (rechts / links)

constexpr double PERIODE_START_US = 2000; // µs pro Schritt beim Anfahren
constexpr double PERIODE_MIN_US   = 500;  // µs pro Schritt bei Endgeschwindigkeit
constexpr double RAMPE            = 0.97; // Beschleunigungsfaktor pro Schritt
constexpr double GESCHWINDIGKEIT  = 0.20; // Anteil der Endgeschwindigkeit (0.20 = 20 %)

// Software-SPI für den AMIS-30543 (SPI-Mode 0, 8 Bit). Ohne SPI bleibt der Motor aus.
constexpr bool SPI_AKTIV = true;
// Motorstrom pro Spule in mA (245 ... 3000, nächste Stufe darunter; ohne Kühlkörper höchstens ca. 1800).
// Wird der Motor oder der Treiber zu heiss -> kleiner; fehlt Kraft / verliert Schritte -> grösser.
constexpr unsigned STROM_MA = 1000;
constexpr int SPI_SCLK = 5, SPI_SDI = 6, SPI_SDO = 13, SPI_SCS = 26;

// Dehnmessstreifen (HX711)
constexpr bool   DMS_AKTIV      = true;
// Kalibrierformel F = -256.39 * (x - x0), x = Brueckenspannung in mV (wie pins.hpp):
// N pro Count = -256.39 N/mV * (0.5 * 4.3 V / 128 * 1000 / 2^23) mV/Count
constexpr double DMS_FAKTOR     = -256.39 * 1.3458 * (0.5 * 4.3 / 128 * 1000.0 / 8388608.0);  // Counts -> N (wie pins.hpp, mit Gewichten korrigiert 12.12.2026)
constexpr int    DMS_AUSGABE_MS = 0;     // 0 = jeden Messwert ausgeben, sonst Mindestabstand in ms

// ============================================================================
// Minimaler GPIO-Treiber für BCM2711
// ============================================================================
class Gpio {
public:
    enum Pull { NONE = 0, UP = 1, DOWN = 2 };

    bool open() {
        int fd = ::open("/dev/gpiomem", O_RDWR | O_SYNC);
        if (fd < 0) { perror("/dev/gpiomem"); return false; }
        void* p = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        ::close(fd);
        if (p == MAP_FAILED) { perror("mmap"); return false; }
        reg_ = static_cast<volatile uint32_t*>(p);
        return true;
    }

    void output(int pin, int initial = 0) {
        write(pin, initial);
        setFunction(pin, 1);
    }

    void input(int pin, Pull pull) {
        setFunction(pin, 0);
        // GPIO_PUP_PDN_CNTRL_REG0..3 ab Offset 0xE4, 2 Bit pro Pin
        volatile uint32_t* r = reg_ + (0xE4 / 4) + pin / 16;
        int shift = (pin % 16) * 2;
        *r = (*r & ~(3u << shift)) | (uint32_t(pull) << shift);
    }

    void write(int pin, int value) {
        reg_[(value ? 0x1C : 0x28) / 4 + pin / 32] = 1u << (pin % 32);  // GPSET0 / GPCLR0
    }

    int read(int pin) const {
        return (reg_[0x34 / 4 + pin / 32] >> (pin % 32)) & 1;            // GPLEV0
    }

private:
    void setFunction(int pin, uint32_t fn) {                              // GPFSEL0..5
        volatile uint32_t* r = reg_ + pin / 10;
        int shift = (pin % 10) * 3;
        *r = (*r & ~(7u << shift)) | (fn << shift);
    }
    volatile uint32_t* reg_ = nullptr;
};

static Gpio gpio;
static volatile std::sig_atomic_t laufen = 1;
static void onSignal(int) { laufen = 0; }

// Präzises Warten in Mikrosekunden (aktives Warten -> gleichmässige Schritte)
static void warteUs(double us) {
    auto ende = std::chrono::steady_clock::now() + std::chrono::duration<double, std::micro>(us);
    while (std::chrono::steady_clock::now() < ende) {}
}

// ============================================================================
// AMIS-30543 per Software-SPI (Mode 0, 8 Bit, wie Pololu AMIS30543.h und steuerung/src/hardware/motor/motor.cpp)
// ============================================================================
static uint8_t spiByte(uint8_t aus) {
    uint8_t ein = 0;
    for (int i = 7; i >= 0; --i) {
        gpio.write(SPI_SDI, (aus >> i) & 1);      // Daten vor der steigenden Flanke anlegen
        warteUs(1);
        gpio.write(SPI_SCLK, 1);
        ein = static_cast<uint8_t>((ein << 1) | gpio.read(SPI_SDO));
        warteUs(1);
        gpio.write(SPI_SCLK, 0);
    }
    return ein;
}
static uint8_t amisLesen(uint8_t a) {
    gpio.write(SPI_SCS, 0); warteUs(1);
    spiByte(a & 0x1F);
    uint8_t wert = spiByte(0);
    gpio.write(SPI_SCS, 1); warteUs(3);
    return wert;
}
static void amisSchreiben(uint8_t a, uint8_t d) {
    gpio.write(SPI_SCS, 0); warteUs(1);
    spiByte(static_cast<uint8_t>(0x80 | (a & 0x1F)));
    spiByte(d);
    gpio.write(SPI_SCS, 1); warteUs(3);           // erst mit CS HIGH wird der Wert übernommen
}
constexpr uint8_t WR = 0x0, CR0 = 0x1, CR1 = 0x2, CR2 = 0x3, CR3 = 0x9, SR0 = 0x4, SR1 = 0x5, SR2 = 0x6;

static uint8_t stromCode(unsigned mA) {
    constexpr unsigned STUFEN[] = {245,  355,  395,  445,  485,  540,  585,  640,  715,  780,  870,  955, 1060,
                                   1150, 1260, 1405, 1520, 1695, 1850, 2070, 2240, 2440, 2700, 2845, 3000};
    uint8_t code = 0;
    for (unsigned i = 0; i < sizeof STUFEN / sizeof STUFEN[0]; ++i)
        if (mA >= STUFEN[i]) code = static_cast<uint8_t>(i + 1);
    return code;
}

static void amisEinschalten() {
    const uint8_t cr0 = static_cast<uint8_t>((0b001 << 5) | stromCode(STROM_MA));  // 1/16 Mikroschritt
    amisSchreiben(CR2, 0);
    amisSchreiben(WR, 0);
    amisSchreiben(CR0, cr0);
    amisSchreiben(CR1, 0);
    amisSchreiben(CR3, 0);
    amisSchreiben(CR2, 0x80);                     // MOTEN: Motor ein
    std::printf("AMIS-30543: CR0 = 0x%02X (soll 0x%02X), CR2 = 0x%02X (soll 0x80), Status SR0/1/2 = 0x%02X/0x%02X/0x%02X\n",
                amisLesen(CR0), cr0, amisLesen(CR2), amisLesen(SR0) & 0x7F, amisLesen(SR1) & 0x7F, amisLesen(SR2) & 0x7F);
}

// ============================================================================
// HX711 (Dehnmessstreifen) – Kanal A, Verstärkung 128
// ============================================================================
static long dmsNull = 0;
static std::chrono::steady_clock::time_point dmsNaechsteAusgabe;

static bool hxBereit() { return gpio.read(HX_DOUT) == 0; }   // DOUT low = Wert fertig

static long hxLesen() {
    long v = 0;
    for (int i = 0; i < 24; ++i) {                // SCK nie > 60 µs high lassen!
        gpio.write(HX_SCK, 1); warteUs(1);
        v = (v << 1) | gpio.read(HX_DOUT);
        gpio.write(HX_SCK, 0); warteUs(1);
    }
    gpio.write(HX_SCK, 1); warteUs(1);            // 25. Takt -> nächste Messung Kanal A, Gain 128
    gpio.write(HX_SCK, 0); warteUs(1);
    if (v & 0x800000) v -= 0x1000000;             // 24-Bit-Zweierkomplement
    return v;
}

static void dmsTarieren() {
    long summe = 0; int n = 0;
    auto ende = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (laufen && n < 10 && std::chrono::steady_clock::now() < ende) {
        if (hxBereit()) { summe += hxLesen(); ++n; }
        else usleep(1000);
    }
    if (n == 0) { std::puts("WARNUNG: HX711 antwortet nicht (DOUT bleibt high) – Verkabelung prüfen."); return; }
    dmsNull = summe / n;
    std::printf("DMS tariert: Nullwert = %ld (aus %d Messungen)\n", dmsNull, n);
}

// Wird ständig aufgerufen; liest nur, wenn der HX711 einen neuen Wert hat.
static void dmsPoll() {
    if (!DMS_AKTIV || !hxBereit()) return;
    long roh = hxLesen() - dmsNull;
    auto jetzt = std::chrono::steady_clock::now();
    if (jetzt >= dmsNaechsteAusgabe) {
        std::printf("DMS: %9ld counts  = %10.3f\n", roh, roh * DMS_FAKTOR);
        std::fflush(stdout);
        dmsNaechsteAusgabe = jetzt + std::chrono::milliseconds(DMS_AUSGABE_MS);
    }
}

// ============================================================================
// Logik
// ============================================================================
enum Richtung { KEINE, HOCH, RUNTER };   // HOCH = rechts, RUNTER = links

// Welcher Taster ist gedrückt? Beide oder keiner -> KEINE
static Richtung gewuenschteRichtung() {
    int up = gpio.read(TASTER_UP), down = gpio.read(TASTER_DOWN);
    if (up && !down) return HOCH;
    if (down && !up) return RUNTER;
    return KEINE;
}

static bool faultOk() { return gpio.read(FAULT) == 1; }   // FAULT ist low-aktiv

// Endschalter in Drehrichtung betätigt? (HOCH = rechts -> rechter Endschalter)
static bool amEndschalter(Richtung r) { return gpio.read(r == HOCH ? END_RECHTS : END_LINKS) == 0; }

static void richtungSetzen(Richtung r) {
    gpio.write(DIR, r == HOCH ? DIR_HOCH : 1 - DIR_HOCH);
    warteUs(5);                                           // DIR-Setup-Zeit
}

// Ein Schritt mit der aktuellen Periode, danach die Rampe Richtung zielPeriode
static void schritt(double& periode, double zielPeriode) {
    gpio.write(STEP, 1); warteUs(periode / 2);
    gpio.write(STEP, 0); warteUs(periode / 2);
    dmsPoll();                                            // DMS auch während der Fahrt
    if (periode > zielPeriode) { periode *= RAMPE; if (periode < zielPeriode) periode = zielPeriode; }
}

static double startPeriode(double zielPeriode) { return PERIODE_START_US > zielPeriode ? PERIODE_START_US : zielPeriode; }

// ---- Art 1: abwechselnd rechts und links ----
static void wechselnFahren() {
    std::printf("Bereit. Motor dreht je %.1f s rechts, dann links. Ctrl+C = Ende.\n", TAKT_S);

    Richtung r = HOCH;                                    // HOCH = rechts
    while (laufen) {
        dmsPoll();

        if (!faultOk()) {
            std::puts("FEHLER: AMIS-30543 meldet ERR – Motor gesperrt.");
            while (laufen && !faultOk()) { dmsPoll(); usleep(50000); }
            continue;
        }

        std::printf("Drehe %s (%.1f s) ...\n", r == HOCH ? "rechts" : "links", TAKT_S);
        richtungSetzen(r);

        const double zielPeriode = PERIODE_MIN_US / GESCHWINDIGKEIT;   // 20 % -> 2500 µs
        double periode = startPeriode(zielPeriode);
        long schritte = 0;
        auto ende = std::chrono::steady_clock::now() + std::chrono::duration<double>(TAKT_S);
        while (laufen && faultOk() && !amEndschalter(r) && std::chrono::steady_clock::now() < ende) {
            schritt(periode, zielPeriode);
            ++schritte;
        }
        std::printf("Stopp nach %ld Schritten%s.\n", schritte, amEndschalter(r) ? " (Endschalter)" : "");
        // Gar nicht gefahren (z. B. beide Endschalter gedrückt oder falsch verdrahtet): kurz warten, sonst wechselt
        // die Schleife ohne Pause hin und her und füllt das Terminal
        if (schritte == 0) usleep(500000);

        r = (r == HOCH) ? RUNTER : HOCH;                  // Richtung wechseln (auch gleich nach dem Endschalter)
    }
}

// ---- Art 1b: dauernd in eine Richtung, bis Ctrl+C oder Endschalter ----
static void dauerFahren(Richtung r) {
    std::printf("Bereit. Motor dreht dauernd %s. Ctrl+C = Ende.\n", r == HOCH ? "hoch (rechts)" : "runter (links)");
    if (!faultOk()) { std::puts("FEHLER: AMIS-30543 meldet ERR – nicht gefahren."); return; }
    if (amEndschalter(r)) { std::puts("Endschalter in Fahrrichtung ist schon gedrückt – nicht gefahren."); return; }
    richtungSetzen(r);
    const double zielPeriode = PERIODE_MIN_US / GESCHWINDIGKEIT;   // 20 % -> 2500 µs
    double periode = startPeriode(zielPeriode);
    long schritte = 0;
    while (laufen && faultOk() && !amEndschalter(r)) {
        schritt(periode, zielPeriode);
        if (++schritte % 400 == 0) dmsPoll();               // Kraft ab und zu lesen, ohne den Takt zu stören
    }
    const char* grund = !laufen ? "Ctrl+C" : !faultOk() ? "ERR vom Treiber" : "Endschalter";
    std::printf("Stopp nach %ld Schritten (%s).\n", schritte, grund);
}

// ---- Art 2: mit den Up/Down-Tastern ----
static void tastenFahren() {
    gpio.input(TASTER_UP, Gpio::DOWN);                    // Taster nach 3,3 V: gedrückt = HIGH
    gpio.input(TASTER_DOWN, Gpio::DOWN);
    warteUs(10);
    std::puts("Bereit. Up/Down gedrückt halten zum Fahren. Ctrl+C = Ende.");
    bool faultGemeldet = false;

    while (laufen) {
        dmsPoll();
        const Richtung r = gewuenschteRichtung();

        if (!faultOk()) {
            if (!faultGemeldet) std::puts("FEHLER: AMIS-30543 meldet ERR – Motor gesperrt.");
            faultGemeldet = true;
            usleep(50000);
            continue;
        }
        faultGemeldet = false;

        if (r != KEINE) {
            std::printf("Fahre %s ...\n", r == HOCH ? "hoch (rechts)" : "runter (links)");
            richtungSetzen(r);
            double periode = startPeriode(PERIODE_MIN_US);
            long schritte = 0;
            while (laufen && gewuenschteRichtung() == r && faultOk() && !amEndschalter(r)) {
                schritt(periode, PERIODE_MIN_US);
                ++schritte;
            }
            std::printf("Stopp nach %ld Schritten%s.\n", schritte, amEndschalter(r) ? " (Endschalter)" : "");
            // Am Endschalter: warten, bis der Taster losgelassen wird (sonst Meldung in jeder Runde)
            while (laufen && amEndschalter(r) && gewuenschteRichtung() == r) usleep(10000);
        }
        usleep(10000);                                    // 10 ms, schont die CPU
    }
}

// ---- Art 3: genau n Schritte (n < 0 = links), langsam mit GESCHWINDIGKEIT ----
static void schritteFahren(long n) {
    const Richtung r = n >= 0 ? HOCH : RUNTER;
    const long ziel = n >= 0 ? n : -n;
    if (!faultOk()) { std::puts("FEHLER: AMIS-30543 meldet ERR – nicht gefahren."); return; }
    std::printf("Fahre %ld Schritte %s ... (Ctrl+C = Abbruch)\n", ziel, r == HOCH ? "rechts" : "links");
    richtungSetzen(r);

    const double zielPeriode = PERIODE_MIN_US / GESCHWINDIGKEIT;
    double periode = startPeriode(zielPeriode);
    long schritte = 0;
    while (laufen && schritte < ziel && faultOk() && !amEndschalter(r)) {
        schritt(periode, zielPeriode);
        ++schritte;
    }
    const char* grund = schritte == ziel ? "" : !faultOk() ? " – ABGEBROCHEN: FAULT"
                      : amEndschalter(r) ? " – ABGEBROCHEN: Endschalter" : " – ABGEBROCHEN: Ctrl+C";
    std::printf("%ld von %ld Schritten gefahren%s.\n", schritte, ziel, grund);
    if (schritte > 0)
        std::printf("Weg der Klemme jetzt messen. WEG_PRO_SCHRITT_MM = gemessener Weg / %ld\n"
                    "(z. B. 6.25 mm / %ld = %.6f mm) -> in steuerung/src/hardware/pins.hpp eintragen.\n",
                    schritte, schritte, 6.25 / schritte);
}

static int benutzung() {
    std::puts("Benutzung: motor_tasten                  abwechselnd rechts/links\n"
              "           motor_tasten hoch | runter    dauernd in eine Richtung (bis Ctrl+C oder Endschalter)\n"
              "           motor_tasten tasten           mit Up/Down-Tastern\n"
              "           motor_tasten schritte <n>     genau n Schritte (negativ = links)");
    return 2;
}

int main(int argc, char** argv) {
    // Argumente zuerst prüfen, bevor der Treiber eingeschaltet wird
    enum { WECHSELN, TASTEN, SCHRITTE, DAUER } art = WECHSELN;
    Richtung dauerRichtung = HOCH;
    long n = 0;
    if (argc >= 2 && std::strcmp(argv[1], "tasten") == 0) art = TASTEN;
    else if (argc >= 2 && std::strcmp(argv[1], "hoch") == 0) art = DAUER;
    else if (argc >= 2 && std::strcmp(argv[1], "runter") == 0) { art = DAUER; dauerRichtung = RUNTER; }
    else if (argc >= 3 && std::strcmp(argv[1], "schritte") == 0) {
        char* ende = nullptr;
        n = std::strtol(argv[2], &ende, 10);
        if (*ende || n == 0) return benutzung();
        art = SCHRITTE;
    } else if (argc >= 2) return benutzung();

    if (!gpio.open()) return 1;
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    std::signal(SIGHUP, onSignal);            // SSH-Verbindung weg: auch sauber beenden (Treiber aus)

    gpio.output(STEP); gpio.output(DIR);
    gpio.output(CLR, 1); warteUs(1000);       // CLR kurz HIGH = Reset (alle Register und Fehler gelöscht)
    gpio.write(CLR, 0);                       // im Betrieb LOW
    warteUs(1000);
    gpio.input(FAULT, Gpio::UP);
    gpio.input(END_RECHTS, Gpio::UP);
    gpio.input(END_LINKS, Gpio::UP);
    warteUs(10);                              // Pull-ups kurz wirken lassen
    if (DMS_AKTIV) {
        gpio.output(HX_SCK, 0);                       // SCK low = HX711 aktiv
        gpio.input(HX_DOUT, Gpio::UP);                // nicht angeschlossen -> "nicht bereit"
    }

    if (SPI_AKTIV) {
        gpio.output(SPI_SCLK, 0); gpio.output(SPI_SDI, 0); gpio.output(SPI_SCS, 1);
        gpio.input(SPI_SDO, Gpio::NONE);
        amisEinschalten();
    }

    if (DMS_AKTIV) dmsTarieren();

    if (art == TASTEN) tastenFahren();
    else if (art == SCHRITTE) schritteFahren(n);
    else if (art == DAUER) dauerFahren(dauerRichtung);
    else wechselnFahren();

    // Motor aus (MOTEN = 0): kein Haltestrom mehr, Motor und Treiber werden sonst warm
    gpio.write(STEP, 0);
    if (SPI_AKTIV) amisSchreiben(CR2, 0);
    std::puts("\nBeendet, Treiber aus.");
    return 0;
}
