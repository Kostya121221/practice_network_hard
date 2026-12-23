CXX = g++
CXXFLAGS = -std=c++14 -O2 -Wall -Wextra -pedantic
CPPFLAGS = -Icodec -Inet -Icore
THREADS = -pthread

NETWORK = $(wildcard codec/*.cpp net/*.cpp)
HEADERS = $(wildcard codec/*.h net/*.h)
SERVER = $(wildcard server/*.cpp core/*.cpp)
CLIENT = $(wildcard client/*.cpp)

.PHONY: all test clean

all: build/taskserver build/taskctl

build:
	mkdir -p build

build/taskserver: $(SERVER) $(NETWORK) $(HEADERS) $(wildcard server/*.h core/*.h) | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(THREADS) $(SERVER) $(NETWORK) -o $@

build/taskctl: $(CLIENT) $(NETWORK) $(HEADERS) $(wildcard client/*.h) | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(THREADS) $(CLIENT) $(NETWORK) -o $@

build/test_codec: tests/test_codec.cpp codec/protocol.cpp codec/protocol.h | build
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) tests/test_codec.cpp codec/protocol.cpp -o $@

test: all build/test_codec
	./build/test_codec
	python3 tests/test_network.py

clean:
	rm -f build/taskserver build/taskctl build/test_codec
