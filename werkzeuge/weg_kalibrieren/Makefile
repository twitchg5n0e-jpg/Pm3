CXX      = g++
CXXFLAGS = -O2 -std=c++17 -Wall -Wextra -g -pthread -I$(STEUERUNG)
STEUERUNG = ../../steuerung/src

# Motor, Endschalter und Pins kommen aus der Steuerung (gleiche Pins, gleicher Weg pro Schritt)
GEMEINSAM = src/weg_kalibrieren.cpp $(STEUERUNG)/hardware/motor/motor.cpp \
            $(STEUERUNG)/hardware/sensoren/endschalter.cpp
HEADER    = $(STEUERUNG)/hardware/pins.hpp $(STEUERUNG)/einstellungen.hpp

# Am Pruefstand: echte GPIO
build/weg_kalibrieren: $(GEMEINSAM) $(STEUERUNG)/hardware/gpio/gpio.cpp $(HEADER)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -o $@ $(filter %.cpp,$^)

# Ohne Hardware: simulierter Motor und Endschalter (aus steuerung/simulation)
build/weg_kalibrieren_sim: $(GEMEINSAM) ../../steuerung/simulation/gpio_simulation.cpp $(STEUERUNG)/daten.cpp $(HEADER)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -o $@ $(filter %.cpp,$^)

# make run WEG=20 V=30   (Soll-Weg mm, Geschwindigkeit mm/min)
WEG ?= 15
V   ?= 20
run: build/weg_kalibrieren
	./build/weg_kalibrieren $(WEG) $(V)

sim: build/weg_kalibrieren_sim
	./build/weg_kalibrieren_sim $(WEG) $(V)

clean:
	rm -rf build

.PHONY: run sim clean
