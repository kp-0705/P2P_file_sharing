CXX = g++
CXXFLAGS = -Wall -std=c++17
LDFLAGS = -lssl -lcrypto

SRC = client.cpp download_module.cpp utils.cpp network.cpp sha_utils.cpp peer_handler.cpp upload_handler.cpp
OUT = client

all: $(OUT)

$(OUT): $(SRC)
	$(CXX) $(CXXFLAGS) -o $(OUT) $(SRC) $(LDFLAGS)

clean:
	rm -f $(OUT)

.PHONY: all clean