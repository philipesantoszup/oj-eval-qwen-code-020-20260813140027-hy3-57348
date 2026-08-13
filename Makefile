.PHONY: all clean

all:
	gcc -O2 -o code main.c buddy.c

clean:
	rm -f code
