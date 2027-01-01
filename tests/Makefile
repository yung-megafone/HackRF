# PC tests of the voice apps: everything except the screen's drawing and the radio hardware.
PYTHON ?= python3
# Needs no library. With libasan and libubsan installed: make SANITIZE=-fsanitize=address,undefined
SANITIZE ?= -fsanitize=undefined -fsanitize-trap=all
FLAGS := -O2 -g -Wall -Wextra $(SANITIZE) -I../common

test: build/voice_cli build/wtf_cli
	$(PYTHON) -m pytest -q -p no:cacheprovider
build/codec2_dec.o: ../common/codec2_dec.c ../common/codec2_dec.h Makefile
	@mkdir -p build
	$(CC) -std=c11 $(FLAGS) -c $< -o $@
build/voice_cli: voice_cli.cpp build/codec2_dec.o $(wildcard *.hpp ../common/*.hpp ../common/*.inc) Makefile
	$(CXX) -std=c++20 -D_GLIBCXX_ASSERTIONS $(FLAGS) $< build/codec2_dec.o -o $@
build/wtf_cli: wtf_cli.cpp $(wildcard ../common/flock_*.hpp) Makefile
	@mkdir -p build
	$(CXX) -std=c++17 -D_GLIBCXX_ASSERTIONS $(FLAGS) $< -o $@
clean:
	rm -rf build
.PHONY: test clean
