#include "hardware/gpio/gpio.hpp"

#include <cstdlib>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

// Register-Offsets des BCM2711 (Datenblatt Kap. 5.2), in Bytes
constexpr unsigned GPFSEL0 = 0x00;              // Funktion: 3 Bit pro Pin, 10 Pins pro Register
constexpr unsigned GPSET0 = 0x1C;               // 1 schreiben = Pin HIGH
constexpr unsigned GPCLR0 = 0x28;               // 1 schreiben = Pin LOW
constexpr unsigned GPLEV0 = 0x34;               // aktueller Pegel
constexpr unsigned GPIO_PUP_PDN_CNTRL0 = 0xE4;  // Pull-up/-down: 2 Bit pro Pin, 16 Pins pro Register

// Zeiger auf die GPIO-Register. Wird beim ersten Aufruf geoeffnet.
volatile uint32_t* reg() {
    static volatile uint32_t* r = [] {
        const int fd = ::open("/dev/gpiomem", O_RDWR | O_SYNC);
        if (fd < 0)  // z. B. kein Raspberry Pi 4. Zum Testen ohne Hardware: SIM=1 ./start.sh
            throw std::runtime_error(std::string("/dev/gpiomem oeffnen: ") + std::strerror(errno) +
                                     " (geht nur auf dem Raspberry Pi 4; ohne Pruefstand: SIM=1 ./start.sh)");
        void* p = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        ::close(fd);
        if (p == MAP_FAILED)
            throw std::runtime_error(std::string("/dev/gpiomem mmap: ") + std::strerror(errno));
        return static_cast<volatile uint32_t*>(p);
    }();
    return r;
}

void funktionSetzen(unsigned pin, uint32_t funktion) {  // 0 = Eingang, 1 = Ausgang
    volatile uint32_t* r = reg() + GPFSEL0 / 4 + pin / 10;
    const unsigned shift = (pin % 10) * 3;
    *r = (*r & ~(7u << shift)) | (funktion << shift);
}

}  // namespace

namespace gpio {

void ausgang(unsigned pin, bool startwert) {
    schreiben(pin, startwert);  // Pegel zuerst setzen, damit kein kurzer Glitch entsteht
    funktionSetzen(pin, 1);
}

void eingang(unsigned pin, Pull pull) {
    funktionSetzen(pin, 0);
    const uint32_t wert = pull == Pull::Hoch ? 1 : pull == Pull::Runter ? 2 : 0;
    volatile uint32_t* r = reg() + GPIO_PUP_PDN_CNTRL0 / 4 + pin / 16;
    const unsigned shift = (pin % 16) * 2;
    *r = (*r & ~(3u << shift)) | (wert << shift);
}

void schreiben(unsigned pin, bool hoch) {
    reg()[(hoch ? GPSET0 : GPCLR0) / 4 + pin / 32] = 1u << (pin % 32);
}

bool lesen(unsigned pin) {
    return (reg()[GPLEV0 / 4 + pin / 32] >> (pin % 32)) & 1;
}

void warteUs(double us) {
    const auto ende =
        std::chrono::steady_clock::now() + std::chrono::duration<double, std::micro>(us);
    while (std::chrono::steady_clock::now() < ende) {
    }
}

double simulierteDehnung() { return -1; }  // echte Hardware: die Kamera misst die Dehnung

// sudo -n: nie nach einem Passwort fragen (Raspberry Pi OS: der Benutzer darf sudo ohne Passwort)
bool piHerunterfahren() { return std::system("sudo -n shutdown -h now") == 0; }

}  // namespace gpio
