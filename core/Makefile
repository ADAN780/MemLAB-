# Build the MemLab C++ core: run "make" to create ./memlab
CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -O2

memlab: main.cpp
	$(CXX) $(CXXFLAGS) -o memlab main.cpp

clean:
	rm -f memlab

.PHONY: clean
