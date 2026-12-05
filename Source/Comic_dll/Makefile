CXX ?= g++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Werror -O2
OUT := build/comic_core_tests

.PHONY: test clean
test: $(OUT)
	./$(OUT)

$(OUT): comic_core.cpp comic_core.h tests/comic_core_tests.cpp
	mkdir -p build
	$(CXX) $(CXXFLAGS) comic_core.cpp tests/comic_core_tests.cpp -o $(OUT)

clean:
	rm -rf build
