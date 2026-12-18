
.PHONY: all test clean

all: test

test: test.c
	gcc -Wall -Wextra -O2 test.c -o test -pthread

clean:
	rm -f test
