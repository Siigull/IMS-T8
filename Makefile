# IMS-T8 simulation — simlib_main

CXX      = g++
CXXFLAGS = -std=c++17 -O2 -Wall

SIMLIB_DIR = simlib
SIMLIB_LIB = $(SIMLIB_DIR)/src/simlib.a

all: simlib_main

simlib_main: simlib_main.cpp $(SIMLIB_LIB)
	$(CXX) $(CXXFLAGS) -I$(SIMLIB_DIR)/src -o $@ simlib_main.cpp $(SIMLIB_LIB) -lm

$(SIMLIB_LIB):
	$(MAKE) -C $(SIMLIB_DIR)/src -f Makefile.Linux

run: simlib_main
	./simlib_main

clean:
	rm -f simlib_main
	$(MAKE) -C $(SIMLIB_DIR)/src -f Makefile.Linux clean

.PHONY: all run clean
