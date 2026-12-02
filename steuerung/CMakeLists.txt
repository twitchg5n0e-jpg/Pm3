cmake_minimum_required(VERSION 3.16)
project(pruefstand CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Threads REQUIRED)

add_executable(pruefstand
  src/main.cpp
  src/auswertung/kennwerte.cpp
  src/auswertung/protokoll.cpp
  src/hardware/gpio/gpio.cpp
  src/hardware/bedienung/bedienung.cpp
  src/hardware/motor/motor.cpp
  src/hardware/sensoren/endschalter.cpp
  src/hardware/sensoren/waegezelle.cpp
  src/netzwerk/befehlsserver.cpp
)

target_include_directories(pruefstand PRIVATE src)
target_link_libraries(pruefstand PRIVATE Threads::Threads)
target_compile_options(pruefstand PRIVATE -Wall -Wextra)
