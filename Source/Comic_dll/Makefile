CXX ?= g++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Werror -O2
OUT_DIR := build
CORE_TEST := $(OUT_DIR)/comic_core_tests
CONFIG_TEST := $(OUT_DIR)/comic_config_tests

.PHONY: test clean
test: $(CORE_TEST) $(CONFIG_TEST)
	./$(CORE_TEST)
	./$(CONFIG_TEST)

$(CORE_TEST): comic_core.cpp comic_core.h tests/comic_core_tests.cpp
	mkdir -p $(OUT_DIR)
	$(CXX) $(CXXFLAGS) comic_core.cpp tests/comic_core_tests.cpp -o $(CORE_TEST)

$(CONFIG_TEST): comic_config.cpp comic_config.h tests/comic_config_tests.cpp
	mkdir -p $(OUT_DIR)
	$(CXX) $(CXXFLAGS) comic_config.cpp tests/comic_config_tests.cpp -o $(CONFIG_TEST)

clean:
	rm -rf $(OUT_DIR)
