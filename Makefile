CC := gcc
CFLAGS := -Wall -Wextra -pedantic

SRCS := src/main.c src/yusuf.c src/ahmet.c

.PHONY: default grade clean

default: bushell

bushell: $(SRCS) src/bushell.h
	$(CC) $(CFLAGS) -o $@ $(SRCS)

grade: bushell
	python3 test/grader.py ./bushell test-cases $(if $(findstring s,$(MAKEFLAGS)),--quiet,)

clean:
	rm -f bushell *.o src/*.o