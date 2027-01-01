#
#		The SPC700's tests : Tom Harte's single step tests (the first ~350 of each of
#		the 256 files, at a fixed version), run on the PC. "make" fetches them the first time.
#
HARTE_VERSION = 67d15f492b2740964abd4efd1229e0ec9c342228
CFLAGS = -O2 -Wall -Werror -DRUNTIME -I../include -I../../../shared/systems/common/include

all: build/harness build/harte/ff.txt
	build/harness build/harte

build/harness: harness.c $(wildcard ../include/*.h) ../src/spc700.c
	mkdir -p build
	$(CC) $(CFLAGS) harness.c  -o build/harness

build/harte/ff.txt:
	mkdir -p build/harte ; echo $(HARTE_VERSION) >build/harte/VERSION
	python3 fetch.py build/harte $(HARTE_VERSION)

verbose: build/harness
	build/harness build/harte -v

.PHONY: all verbose
