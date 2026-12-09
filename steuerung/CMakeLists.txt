cmake_minimum_required(VERSION 3.16)
project(pruefstand CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Threads REQUIRED)

set(QUELLEN
  src/main.cpp
  src/daten.cpp
  src/eingabe/befehle.cpp
  src/ausgabe/meldungen.cpp
  src/messung/auswertung.cpp
  src/messung/csv.cpp
  src/pruefung/ablauf.cpp
  src/hardware/bedienung/bedienung.cpp
  src/hardware/motor/motor.cpp
  src/hardware/sensoren/endschalter.cpp
  src/hardware/sensoren/waegezelle.cpp
  src/netzwerk/befehlsserver.cpp
)

# pruefstand: die Steuerung mit der echten Hardware (GPIO des Raspberry Pi 4)
add_executable(pruefstand ${QUELLEN} src/hardware/gpio/gpio.cpp)
target_include_directories(pruefstand PRIVATE src)
target_link_libraries(pruefstand PRIVATE Threads::Threads)
target_compile_options(pruefstand PRIVATE -Wall -Wextra)
