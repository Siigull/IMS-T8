# IMS-T8 simulation — sim + trace viewer

CXX      = g++
CXXFLAGS = -std=c++17 -O2 -Wall

RAYLIB_DIR = third_party/raylib
RAYLIB_INC = $(RAYLIB_DIR)/include
RAYLIB_LIB = $(RAYLIB_DIR)/lib/libraylib.a
RAYLIB_LDFLAGS = -lGL -lm -lpthread -ldl -lrt -lX11

all: main viewer simlib_main

main: main.cpp sim_trace.h trace_format.h
	$(CXX) $(CXXFLAGS) -o $@ main.cpp -lz

# SIMLIB port (see simlib_main.cpp header comment). Builds the vendored
# SIMLIB/C++ static library on first use.
SIMLIB_DIR = simlib
SIMLIB_LIB = $(SIMLIB_DIR)/src/simlib.a

simlib_main: simlib_main.cpp $(SIMLIB_LIB)
	$(CXX) $(CXXFLAGS) -I$(SIMLIB_DIR)/src -o $@ simlib_main.cpp $(SIMLIB_LIB) -lm

$(SIMLIB_LIB):
	$(MAKE) -C $(SIMLIB_DIR)/src -f Makefile.Linux

viewer: viewer.cpp trace_format.h $(RAYLIB_LIB)
	$(CXX) $(CXXFLAGS) -o $@ viewer.cpp -I$(RAYLIB_INC) $(RAYLIB_LIB) $(RAYLIB_LDFLAGS) -lz

$(RAYLIB_LIB):
	@echo "raylib missing — see third_party/raylib/README.md"

run: main
	./main

clean:
	rm -f main viewer simlib_main

.PHONY: all run clean
