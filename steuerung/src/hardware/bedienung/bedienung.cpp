#include "hardware/bedienung/bedienung.hpp"

#include <chrono>

#include "hardware/gpio/gpio.hpp"
#include "hardware/pins.hpp"

namespace {

using Uhr = std::chrono::steady_clock;

// Ein Eingang, entprellt: Der Wert wechselt erst, wenn der Pin ENTPRELL_MS lang durchgehend den neuen Pegel
// hat. Sonst wuerde ein prellender Kontakt oder eine Stoerung vom Motor einen Test abbrechen.
struct Eingang {
    Eingang(unsigned p, gpio::Pull z) : pin(p), pull(z) {}

    unsigned pin;
    gpio::Pull pull;            // interner Widerstand: legt den Pegel fest, wenn der Kontakt offen ist
    bool wert = false;          // entprellter Pegel (true = HIGH)
    Uhr::time_point andersSeit; // seit wann der Pin einen anderen Pegel hat als `wert`
    bool anders = false;

    void einrichten() {
        gpio::eingang(pin, pull);
        gpio::warteUs(10);  // Widerstand kurz wirken lassen
        wert = gpio::lesen(pin);
    }

    bool lesen() {
        const bool jetzt = gpio::lesen(pin);
        if (jetzt == wert) {
            anders = false;
        } else if (!anders) {
            anders = true;
            andersSeit = Uhr::now();
        } else if (Uhr::now() - andersSeit >= std::chrono::milliseconds(pins::ENTPRELL_MS)) {
            wert = jetzt;
            anders = false;
        }
        return wert;
    }
};

Eingang notAusEingang{pins::PIN_NOTAUS, gpio::Pull::Hoch};
Eingang schluesselEingang{pins::PIN_SCHLUESSEL, gpio::Pull::Hoch};
Eingang tasterUp{pins::PIN_TASTER_UP, gpio::Pull::Runter};
Eingang tasterDown{pins::PIN_TASTER_DOWN, gpio::Pull::Runter};
Eingang tasterStart{pins::PIN_TASTER_START, gpio::Pull::Runter};
bool startWar = false;  // Pegel des Start-Tasters beim letzten Aufruf

}  // namespace

namespace bedienung {

void einrichten() {
    gpio::ausgang(pins::PIN_LED_GRUEN, false);
    gpio::ausgang(pins::PIN_LED_GELB, false);
    gpio::ausgang(pins::PIN_LED_ROT, false);
    gpio::ausgang(pins::PIN_LED_BLAU, false);
    notAusEingang.einrichten();
    schluesselEingang.einrichten();
    tasterUp.einrichten();
    tasterDown.einrichten();
    tasterStart.einrichten();
    startWar = tasterStart.wert;  // beim Programmstart schon gedrueckt: zaehlt nicht als Druck
}

// Oeffner nach GND: normal geschlossen = LOW. Gedrueckt oder Kabel ab = HIGH (Pull-up) = Not-Aus.
bool notAus() {
    if (!pins::NOTAUS_VORHANDEN) return false;
    return notAusEingang.lesen();
}

// Schliesser nach GND: Schluessel auf "ein" = LOW. Aus oder Kabel ab = HIGH (Pull-up) = gesperrt.
bool freigabe() {
    if (!pins::SCHLUESSEL_VORHANDEN) return true;
    return !schluesselEingang.lesen();
}

// Taster nach 3.3 V: gedrueckt = HIGH. Beide gleichzeitig = nicht fahren.
char handfahrt() {
    const bool up = tasterUp.lesen(), down = tasterDown.lesen();
    if (up == down) return 0;
    return up ? 'r' : 'l';
}

bool upUndDown() {
    const bool up = tasterUp.lesen(), down = tasterDown.lesen();
    return up && down;
}

bool startGedrueckt() {
    const bool jetzt = tasterStart.lesen();
    const bool gedrueckt = jetzt && !startWar;
    startWar = jetzt;
    return gedrueckt;
}

void leds(bool gruen, bool gelb, bool rot, bool blau) {
    gpio::schreiben(pins::PIN_LED_GRUEN, gruen);
    gpio::schreiben(pins::PIN_LED_GELB, gelb);
    gpio::schreiben(pins::PIN_LED_ROT, rot);
    gpio::schreiben(pins::PIN_LED_BLAU, blau);
}

}  // namespace bedienung
