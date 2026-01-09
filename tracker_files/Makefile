CXX = g++
CXXFLAGS = -Wall -std=c++17
LDFLAGS = -lpthread

SRC = tracker.cpp
OUT = tracker

all: $(OUT)

$(OUT): $(SRC)
	$(CXX) $(CXXFLAGS) -o $(OUT) $(SRC) $(LDFLAGS)

clean:
	rm -f $(OUT)

.PHONY: all clean