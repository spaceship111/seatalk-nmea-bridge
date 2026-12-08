CXX ?= g++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Werror -Iinclude -Ilib/proto
SRC = lib/proto/seatalk_proto.cpp lib/proto/nmea_proto.cpp test/host_test.cpp
OUT = build/host_test

.PHONY: test clean
test: $(OUT)
	./$(OUT)

$(OUT): $(SRC) lib/proto/seatalk_proto.h lib/proto/nmea_proto.h lib/proto/line_level.h include/config.h
	mkdir -p build
	$(CXX) $(CXXFLAGS) -o $(OUT) $(SRC)

clean:
	rm -rf build
