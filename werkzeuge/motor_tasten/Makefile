CXX      = g++
CXXFLAGS = -O2 -std=c++17 -Wall -Wextra -g
TARGET   = build/motor_tasten
SRC      = src/motor_tasten.cpp

all: $(TARGET)

$(TARGET): $(SRC)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -o $@ $^

run: $(TARGET)
	./$(TARGET)

tasten: $(TARGET)
	./$(TARGET) tasten

# make schritte N=10000  (negativ = links)
N ?= 10000
schritte: $(TARGET)
	./$(TARGET) schritte $(N)

clean:
	rm -f $(TARGET)

.PHONY: all run tasten schritte clean
